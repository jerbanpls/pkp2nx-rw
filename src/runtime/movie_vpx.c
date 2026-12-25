/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The worker thread of the movie decoder, which runs libvpx, and what libvpx
   needs from its surroundings: memory, frame buffers and threads. */

#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>
#include <unistd.h>

#include "movie_priv.h"
#include "o2n/arena.h"
#include "o2n/yuv.h"
#include "vpx/vp8dx.h"
#include "vpx_glue.h"
#include "vpx_util/vpx_thread.h"

#define THREAD_PRIO    0x2C /* the worker's, and libvpx's threads' */
#define THREAD_CORES   0x7
#define ARENA_LEAST    (256u << 10) /* smaller blocks are newlib's */
#define REPORT_PACKETS 300u

/* libvpx keeps whole blocks of pixels on the stack. The thread that calls it goes
   deeper than those it makes; both stacks are newlib's, so no larger than this. */
enum { WORKER_STACK_KIB = 1024, HELPER_STACK_KIB = 512 };

/* libvpx for each decoder, by its place. */
static O2nVpxCodec g_codec[MV_MAX_DEC];

/* --- memory ---------------------------------------------------------------- */

void *o2n_vpx_block(size_t n) {
    void *const block = o2n_gpu_arena_alloc(64u, n);
    return block ? block : malloc(n);
}

void o2n_vpx_free(void *p) {
    void (*const give)(void *) = o2n_gpu_arena_owns(p) ? o2n_gpu_arena_free : free;
    give(p);
}

/* What libvpx's vpx_mem.c calls for malloc: its large blocks would not fit in
   newlib's small heap, and its many small ones would litter the arena. */
void *o2n_vpx_malloc(size_t n) {
    return n >= ARENA_LEAST ? o2n_vpx_block(n) : malloc(n);
}

/* newlib has none. libvpx's VP8 asks it for the number of cores, and nothing
   else; a game has three. */
long sysconf(int name) {
    const bool cores = name == _SC_NPROCESSORS_CONF || name == _SC_NPROCESSORS_ONLN;
    return cores ? 3 : -1;
}

/* --- blocks for VP9's frames ------------------------------------------------ */

typedef struct O2nVpxBlock Block;

/* The block for a frame of `least` bytes: best one that has such memory, then
   one that has none, then one whose memory is too small. NULL: all are lent. */
static Block *block_pick(O2nVpxCodec *c, size_t least) {
    Block *empty = NULL, *small = NULL;
    for (Block *b = c->block; b < c->block + O2N_VPX_BLOCKS; b++) {
        if (!b->mem)
            empty = empty ? empty : b;
        else if (!b->lent && b->size >= least)
            return b;
        else if (!b->lent)
            small = small ? small : b;
    }
    return empty ? empty : small;
}

/* The block has nothing any more; it may be empty already. */
static void block_drop(O2nVpxCodec *c, Block *b) {
    if (b->mem) o2n_gpu_arena_free(b->mem);
    c->bytes -= b->size;
    *b = (Block){.size = 0};
}

/* Memory of `least` bytes, zeroed, as libvpx asks. */
static void block_fill(O2nVpxCodec *c, Block *b, size_t least) {
    block_drop(c, b);
    uint8_t *const mem = (uint8_t *)o2n_gpu_arena_alloc(64u, least);
    if (!mem) return;
    memset(mem, 0, least);
    *b = (Block){.mem = mem, .size = least};
    c->bytes += least;
}

/* libvpx's callbacks; priv is the codec, and what a frame carries is its block.
   -1 makes the decode fail and does no harm. */
static int frame_lend(void *priv, size_t least, vpx_codec_frame_buffer_t *frame) {
    O2nVpxCodec *const c = (O2nVpxCodec *)priv;
    o2n_spin_lock(&c->lk);
    Block *const b = block_pick(c, least);
    if (b && b->size < least) block_fill(c, b, least);
    const bool lent = b && b->mem;
    if (lent) {
        b->lent = true;
        *frame = (vpx_codec_frame_buffer_t){.data = b->mem, .size = b->size, .priv = b};
    }
    const size_t bytes = c->bytes;
    o2n_spin_unlock(&c->lk);
    if (lent) return 0;
    O2N_ERR("%s: decoder %u: no frame buffer of %lu bytes for libvpx (it has %lu MiB in them)",
            c->who, c->number, (unsigned long)least, (unsigned long)(bytes >> 20));
    return -1;
}

/* Takes back what libvpx has: this block, or all of them; and frees them too. */
static void blocks_back(O2nVpxCodec *c, const Block *only, bool drop) {
    o2n_spin_lock(&c->lk);
    for (Block *b = c->block; b < c->block + O2N_VPX_BLOCKS; b++) {
        if (only && b != only) continue;
        b->lent = false;
        if (drop) block_drop(c, b);
    }
    o2n_spin_unlock(&c->lk);
}

static int frame_back(void *priv, vpx_codec_frame_buffer_t *frame) {
    if (frame && frame->priv) blocks_back((O2nVpxCodec *)priv, (const Block *)frame->priv, false);
    return 0;
}

void o2n_vpx_free_blocks(O2nVpxCodec *c) {
    blocks_back(c, NULL, true);
}

uint32_t o2n_vpx_blocks(const O2nVpxCodec *c) {
    uint32_t have = 0;
    for (const Block *b = c->block; b < c->block + O2N_VPX_BLOCKS; b++) have += b->mem != NULL;
    return have;
}

/* --- threads --------------------------------------------------------------- */

/* Makes and starts a thread that may run on all of the game's cores. */
static Result thread_run(Thread *t, ThreadFunc entry, void *arg, size_t stack_kib, int core) {
    Result rc = threadCreate(t, entry, arg, NULL, stack_kib << 10, THREAD_PRIO, core);
    if (R_FAILED(rc)) return rc;
    svcSetThreadCoreMask(t->handle, -3, THREAD_CORES);
    rc = threadStart(t);
    if (R_FAILED(rc)) threadClose(t);
    return rc;
}

/* libvpx's interface for threads that do one job after another
   (vpx_util/vpx_thread.h), on libnx's. status_ says what a thread does: OK, it
   waits for a job; WORKING, it does one; NOT_OK, there is no thread, or it is
   to end. It changes under the lock, and each change is told to both sides.
   The caller starts jobs and the end, the thread reports a job done. */
struct VPxWorkerImpl {
    VPxWorker *of; /* libvpx's side of it */
    Mutex lock;
    CondVar changed;
    Thread thread;
};

/* With the lock held. */
static void vt_set(VPxWorkerImpl *im, VPxWorkerStatus status) {
    im->of->status_ = status;
    condvarWakeAll(&im->changed);
}

/* The caller's side: lets a running job end, then gives the thread its next
   order: WORKING, do the job; NOT_OK, end; OK, nothing. */
static void vt_order(VPxWorkerImpl *im, VPxWorkerStatus order) {
    mutexLock(&im->lock);
    while (im->of->status_ == VPX_WORKER_STATUS_WORKING) condvarWait(&im->changed, &im->lock);
    if (order != VPX_WORKER_STATUS_OK) vt_set(im, order);
    mutexUnlock(&im->lock);
}

static void vt_execute(VPxWorker *w) {
    if (w->hook && !w->hook(w->data1, w->data2)) w->had_error = 1;
}

/* The thread's side, with the lock held: sleeps until there is an order. False:
   it is to end. */
static bool vt_next(VPxWorkerImpl *im) {
    while (im->of->status_ == VPX_WORKER_STATUS_OK) condvarWait(&im->changed, &im->lock);
    return im->of->status_ == VPX_WORKER_STATUS_WORKING;
}

static void vt_main(void *arg) {
    VPxWorkerImpl *const im = (VPxWorkerImpl *)arg;
    mutexLock(&im->lock);
    while (vt_next(im)) {
        mutexUnlock(&im->lock); /* a job may take long */
        vt_execute(im->of);
        mutexLock(&im->lock);
        vt_set(im, VPX_WORKER_STATUS_OK);
    }
    mutexUnlock(&im->lock);
}

static void vt_init(VPxWorker *w) {
    *w = (VPxWorker){.status_ = VPX_WORKER_STATUS_NOT_OK};
}

static void vt_launch(VPxWorker *w) {
    if (w->impl_) vt_order(w->impl_, VPX_WORKER_STATUS_WORKING);
}

/* False: a job since the last reset failed. */
static int vt_sync(VPxWorker *w) {
    if (w->impl_) vt_order(w->impl_, VPX_WORKER_STATUS_OK);
    return w->had_error == 0;
}

/* The thread for a worker that has none. They start on the three cores in turn. */
static bool vt_make(VPxWorker *w) {
    static uint32_t turn;
    VPxWorkerImpl *const im = calloc(1, sizeof(*im));
    if (!im) return false;
    im->of = w;
    mutexInit(&im->lock);
    condvarInit(&im->changed);
    w->status_ = VPX_WORKER_STATUS_OK; /* before the thread looks */
    const Result rc = thread_run(&im->thread, vt_main, im, HELPER_STACK_KIB, (int)(turn++ % 3u));
    if (R_SUCCEEDED(rc)) {
        w->impl_ = im;
        return true;
    }
    w->status_ = VPX_WORKER_STATUS_NOT_OK;
    free(im);
    O2N_ERR("movie: libvpx thread: 0x%x", rc);
    return false;
}

/* Before the first job, or before other jobs. */
static int vt_reset(VPxWorker *w) {
    w->had_error = 0;
    if (w->status_ == VPX_WORKER_STATUS_NOT_OK) return vt_make(w);
    return w->status_ == VPX_WORKER_STATUS_OK || vt_sync(w);
}

/* What was wrong before can still be asked with sync. */
static void vt_end(VPxWorker *w) {
    VPxWorkerImpl *const im = w->impl_;
    if (!im) return; /* it has no thread, and NOT_OK says so */
    vt_order(im, VPX_WORKER_STATUS_NOT_OK);
    threadWaitForExit(&im->thread);
    threadClose(&im->thread);
    free(im);
    w->impl_ = NULL;
}

const VPxWorkerInterface *vpx_get_worker_interface(void) {
    static const VPxWorkerInterface ours = {.init = vt_init, .reset = vt_reset, .sync = vt_sync,
                                            .launch = vt_launch, .execute = vt_execute,
                                            .end = vt_end};
    return &ours;
}

/* --- decoding -------------------------------------------------------------- */

bool o2n_vpx_open(O2nVpxCodec *c, const O2nVpxStream *s) {
    const vpx_codec_dec_cfg_t cfg = {
        .threads = O2N_VPX_THREADS, .w = (unsigned)s->w, .h = (unsigned)s->h};
    c->who = s->who;
    c->number = s->number;
    c->vp9 = s->vp9;
    vpx_codec_err_t err =
        vpx_codec_dec_init(&c->vpx, s->vp9 ? vpx_codec_vp9_dx() : vpx_codec_vp8_dx(), &cfg, 0);
    c->open = err == VPX_CODEC_OK;
    if (!c->open)
        O2N_ERR("%s: decoder %u: libvpx cannot make a %s decoder: %s", c->who, c->number,
                s->vp9 ? "VP9" : "VP8", vpx_codec_err_to_string(err));
    if (!c->open || !s->vp9) return c->open; /* VP8 has none of what follows */
    err = vpx_codec_set_frame_buffer_functions(&c->vpx, frame_lend, frame_back, c);
    if (err != VPX_CODEC_OK)
        O2N_ERR("%s: decoder %u: libvpx frame buffer callbacks: %s; its own allocation is used",
                c->who, c->number, vpx_codec_err_to_string(err));
    vpx_codec_control(&c->vpx, VP9D_SET_ROW_MT, 1);
    vpx_codec_control(&c->vpx, VP9D_SET_LOOP_FILTER_OPT, 1);
    return true;
}

void o2n_vpx_close(O2nVpxCodec *c) {
    if (c->open) vpx_codec_destroy(&c->vpx);
    c->open = false;
    blocks_back(c, NULL, false); /* what it had is for the next stream */
}

bool o2n_vpx_decode(O2nVpxCodec *c, const uint8_t *packet, size_t size, uint32_t *told,
                    const vpx_image_t **last) {
    *last = NULL;
    if (vpx_codec_decode(&c->vpx, packet, (unsigned)size, NULL, 0) != VPX_CODEC_OK) {
        if (vpx_first(told, VPX_TOLD_DECODE)) {
            const char *const more = vpx_codec_error_detail(&c->vpx);
            O2N_ERR("%s: decoder %u: %s decode error (first case, %lu bytes): %s %s", c->who,
                    c->number, c->vp9 ? "VP9" : "VP8", (unsigned long)size,
                    vpx_codec_error(&c->vpx), more ? more : "");
        }
        return false;
    }
    vpx_codec_iter_t at = NULL;
    for (const vpx_image_t *im; (im = vpx_codec_get_frame(&c->vpx, &at)) != NULL;) *last = im;
    return true;
}

/* A stream that does not name its colours has those usual for its size. */
VpxColours o2n_vpx_colours(const vpx_image_t *im, int h) {
    return (VpxColours){.bt709 = im->cs == VPX_CS_UNKNOWN ? h >= 720 : im->cs == VPX_CS_BT_709,
                        .full = im->range == VPX_CR_FULL_RANGE};
}

void o2n_vpx_to_nv12(const vpx_image_t *im, uint8_t *to, int w, int h) {
    uint8_t *const *const from = im->planes;
    const int *const stride = im->stride;
    o2n_i420_to_nv12(from[VPX_PLANE_Y], stride[VPX_PLANE_Y], from[VPX_PLANE_U], stride[VPX_PLANE_U],
                     from[VPX_PLANE_V], stride[VPX_PLANE_V], (int)im->d_w, (int)im->d_h, to, w, h);
}

/* --- the decoders of movie::Decoder ---------------------------------------- */

static const char *codec_name(const O2nMovieDec *d) {
    return d->codec == MV_CODEC_VP9 ? "VP9" : "VP8";
}

/* newlib's heap in use, for the log. */
static unsigned long heap_kib(void) {
    return (unsigned long)(mallinfo().uordblks >> 10);
}

static bool codec_open(const O2nMovieDec *d, O2nVpxCodec *c, MvSize s) {
    const unsigned long heap = heap_kib();
    const O2nVpxStream stream = {.who = "movie", .number = mv_index(d),
                                 .vp9 = d->codec == MV_CODEC_VP9, .w = s.w, .h = s.h};
    if (!o2n_vpx_open(c, &stream)) return false;
    MV_INFO(d, "libvpx %s, %s decoder, %d threads; newlib heap in use %lu -> %lu KiB",
            vpx_codec_version_str(), codec_name(d), O2N_VPX_THREADS, heap, heap_kib());
    return true;
}

/* Puts a picture into output buffer `out`, as NV12 of size s. */
static bool picture_store(O2nMovieDec *d, const vpx_image_t *img, int32_t out, MvSize s) {
    if (img->fmt != VPX_IMG_FMT_I420) {
        if (mv_first(d, VPX_TOLD_LAYOUT))
            MV_ERR(d, "%s pictures of libvpx format 0x%x cannot be converted (only 8-bit 4:2:0 "
                   "can); dropped", codec_name(d), (unsigned)img->fmt);
        return false;
    }
    if (((int)img->d_w != s.w || (int)img->d_h != s.h) && mv_first(d, VPX_TOLD_SIZE))
        MV_ERR(d, "%s picture %u x %u does not match the output %d x %d (first case): cropped / "
               "padded", codec_name(d), img->d_w, img->d_h, s.w, s.h);
    d->colours = o2n_vpx_colours(img, s.h);
    VpxRoom *const room = &d->pic[out];
    if (!o2n_movie_room(room, o2n_nv12_bytes(s.w, s.h).all)) {
        if (mv_first(d, VPX_TOLD_NO_MEMORY))
            MV_ERR(d, "no memory for a %d x %d picture (slot %d)", s.w, s.h, out);
        return false;
    }
    const uint64_t begin = vpx_now();
    o2n_vpx_to_nv12(img, room->at, s.w, s.h);
    d->decoded.to_nv12 += vpx_now() - begin;
    return true;
}

static void report(const O2nMovieDec *d, const O2nVpxCodec *c) {
    const VpxTally *const t = &d->decoded;
    const VpxMs dec = vpx_mean(t->ns, t->packets), nv12 = vpx_mean(t->to_nv12, t->packets);
    MV_INFO(d, "%lu packets: libvpx " VPX_MS " ms a packet (longest %lu ms), to NV12 " VPX_MS
            " ms; %u frame buffers, %lu MiB",
            (unsigned long)t->packets, dec.ms, dec.part, (unsigned long)(t->longest / 1000000u),
            nv12.ms, nv12.part, o2n_vpx_blocks(c), (unsigned long)(c->bytes >> 20));
}

/* Decodes the job's packet into its output buffer. False: no picture. */
static bool decode(O2nMovieDec *d, O2nVpxCodec *c, const O2nMvJob *job, MvSize s) {
    const O2nMvPacket *const p = &job->packet;
    const vpx_image_t *img;
    if (p->size <= 0 || (!c->open && !codec_open(d, c, s))) return false;
    const uint64_t begin = vpx_now();
    if (!o2n_vpx_decode(c, d->in[p->in] + p->off, (size_t)p->size, &d->told, &img)) return false;
    vpx_tally(&d->decoded, vpx_now() - begin);
    if (!img || !picture_store(d, img, job->out, s)) return false;
    if (d->decoded.packets % REPORT_PACKETS == 0u) report(d, c);
    return true;
}

/* --- the worker ------------------------------------------------------------ */

/* Does the next packet of d, if it has one and an output buffer for it. */
static bool pump_one(O2nMovieDec *d, O2nVpxCodec *c) {
    O2nMvJob job;
    O2nMvCore *const core = mv_enter(d);
    const bool ready = d->key && !vpx_asked(&d->ask) && d->in[0] && o2n_mv_take(core, &job);
    const MvSize size = mv_size(d);
    mv_leave(d);
    if (!ready) return false;

    const bool got = decode(d, c, &job, size);
    const O2nMvNews news = o2n_mv_done(mv_enter(d), &job, got);
    mv_leave(d);
    o2n_movie_tell(d, news, vpx_now());
    return true;
}

/* Frees what is in a room; how many bytes. */
static size_t room_empty(VpxRoom *r) {
    const size_t bytes = r->cap;
    if (r->at) o2n_gpu_arena_free(r->at);
    *r = (VpxRoom){.at = NULL};
    return bytes;
}

/* The client is gone: all of its slot's memory goes back. */
static void free_slot(O2nMovieDec *d, O2nVpxCodec *c) {
    o2n_vpx_close(c);
    const uint32_t frames = o2n_vpx_blocks(c);
    const size_t frame_bytes = c->bytes;
    o2n_vpx_free_blocks(c);

    size_t out_bytes = 0;
    for (uint32_t i = 0; i < O2N_MV_NOUT; i++) out_bytes += room_empty(&d->pic[i]);
    /* Gone before they are freed: a packet may still be queued in one, and
       pump_one leaves a decoder without input buffers alone. */
    uint8_t *in[O2N_MV_NIN];
    mv_enter(d);
    memcpy(in, d->in, sizeof(in));
    memset(d->in, 0, sizeof(d->in));
    mv_leave(d);
    for (uint32_t i = 0; i < O2N_MV_NIN; i++) {
        if (in[i]) o2n_gpu_arena_free(in[i]);
    }
    room_empty(&d->rgba);
    O2N_INFO("movie: decoder %u: freed %lu MiB of output slots and %lu MiB in %u frame buffers",
             mv_index(d), (unsigned long)(out_bytes >> 20), (unsigned long)(frame_bytes >> 20),
             frames);
    o2n_gpu_arena_trim();
}

static void do_request(O2nMovieDec *d, O2nVpxCodec *c, uint32_t want) {
    if (want == MV_REQ_FREE) {
        free_slot(d, c);
        return;
    }
    const bool closes = want == MV_REQ_CLOSE;
    O2nMvCore *const core = mv_enter(d);
    (closes ? o2n_mv_close : o2n_mv_flush)(core, vpx_now());
    mv_leave(d);
    if (closes) o2n_vpx_close(c);
}

/* What decoder slot k has for the worker: a request goes first. False: nothing. */
static bool serve(uint32_t k) {
    O2nMovieDec *const d = &g_o2n_movie.dec[k];
    const uint32_t want = vpx_asked(&d->ask);
    if (!want) return pump_one(d, &g_codec[k]);
    do_request(d, &g_codec[k], want);
    vpx_ask_done(&d->ask);
    return true;
}

static bool serve_all(void) {
    uint32_t served = 0;
    for (uint32_t k = 0; k < MV_MAX_DEC; k++) served += serve(k);
    return served != 0u;
}

/* --- the workers' threads, this one's and nn::codec's (vdec_vpx.c) ---------- */

static void worker_main(void *arg) {
    const O2nVpxThread *const t = (const O2nVpxThread *)arg;
    VpxBell *const work = &t->worker->work;
    while (true) {
        /* Before the look around: work added during it ends the sleep at once. */
        const uint32_t heard = vpx_heard(work);
        if (!t->round()) vpx_sleep(work, heard);
    }
}

/* The first byte where the fast picture conversions differ from the plain ones,
   counted from 1. 0: none does, or there is no memory to try. */
static size_t conversion_fault(void) {
    uint8_t *const bytes = (uint8_t *)malloc(O2N_YUV_SELFTEST_BYTES);
    const size_t fault = bytes ? o2n_yuv_selftest(bytes) : 0;
    free(bytes);
    return fault;
}

bool o2n_vpx_thread_start(O2nVpxThread *t) {
    /* A wrong fast conversion only costs colours: say so, and play. */
    const size_t wrong = conversion_fault();
    if (wrong)
        O2N_ERR("%s: picture conversion self-test: the fast path differs at byte %lu", t->who,
                (unsigned long)(wrong - 1u));
    const Result rc = thread_run(&t->thread, worker_main, t, WORKER_STACK_KIB, -2);
    if (R_SUCCEEDED(rc)) {
        __atomic_store_n(&t->worker->up, true, __ATOMIC_RELEASE);
        O2N_INFO("%s: %sdecoder worker up (priority 0x%x, cores 0x%x, %d libvpx threads); "
                 "picture conversion self-test %s", t->who, t->kind, THREAD_PRIO, THREAD_CORES,
                 O2N_VPX_THREADS, wrong ? "FAILED" : "ok");
        return true;
    }
    O2N_ERR("%s: no thread for the decoder worker (0x%x): %smovies cannot play", t->who, rc,
            t->kind);
    return false;
}

/* Without the worker each new decoder is refused. */
bool o2n_movie_start(void) {
    static O2nVpxThread thread = {
        .who = "movie", .kind = "", .round = serve_all, .worker = &g_o2n_movie.worker};
    return o2n_vpx_thread_start(&thread);
}
