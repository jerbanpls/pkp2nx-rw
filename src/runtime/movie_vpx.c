/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The worker thread of the movie decoder, which runs libvpx, and what libvpx
   needs from its surroundings: memory, frame buffers and threads. */

#include <errno.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>
#include <unistd.h>

#include "movie_priv.h"
#include "o2n/arena.h"
#include "o2n/yuv.h"
#include "vpx/vp8dx.h"
#include "vpx/vpx_decoder.h"
#include "vpx_glue.h"
#include "vpx_util/vpx_thread.h"

#define THREAD_PRIO    0x2C /* the worker's, and libvpx's threads' */
#define THREAD_CORES   0x7
#define WORKER_STACK   (1u << 20)
#define VPX_STACK      (512u << 10)
#define ARENA_LEAST    (256u << 10) /* smaller blocks are newlib's */
#define REPORT_PACKETS 300u

/* For each decoder slot, libvpx's decoder if _on. */
static bool g_vpx_on[MV_MAX_DEC];
static vpx_codec_ctx_t g_vpx[MV_MAX_DEC];
static O2nVpxFbSet g_fb[MV_MAX_DEC];
static O2nSpin g_fb_lk = O2N_SPIN_INIT;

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

/* newlib has none; libvpx's VP8 asks for the number of cores. */
long sysconf(int name) {
    switch (name) {
    case _SC_NPROCESSORS_CONF:
    case _SC_NPROCESSORS_ONLN:
        return 3;
    default:
        errno = EINVAL;
        return -1;
    }
}

/* The entry a buffer of min bytes goes to: best one that has such memory, then
   one that has none, then one whose memory is too small. NULL: all are used. */
static O2nVpxFb *fb_pick(O2nVpxFbSet *set, size_t min) {
    O2nVpxFb *empty = NULL, *small = NULL;
    for (O2nVpxFb *e = set->fb; e < set->fb + O2N_VPX_FB_MAX; e++) {
        if (!e->p)
            empty = empty ? empty : e;
        else if (!e->used && e->size >= min)
            return e;
        else if (!e->used)
            small = small ? small : e;
    }
    return empty ? empty : small;
}

/* Memory of min bytes for an entry that has none or too little. */
static void fb_grow(O2nVpxFbSet *set, O2nVpxFb *e, size_t min) {
    if (e->p) {
        o2n_gpu_arena_free(e->p);
        set->bytes -= e->size;
    }
    e->p = (uint8_t *)o2n_gpu_arena_alloc(64u, min);
    e->size = e->p ? min : 0;
    set->bytes += e->size;
    if (e->p)
        memset(e->p, 0, e->size); /* libvpx asks for zeroed memory */
}

int o2n_vpx_get_fb(void *priv, size_t min, vpx_codec_frame_buffer_t *fb) {
    O2nVpxFbSet *const set = (O2nVpxFbSet *)priv;
    o2n_spin_lock(&g_fb_lk);
    O2nVpxFb *const e = fb_pick(set, min);
    if (e && (!e->p || e->size < min))
        fb_grow(set, e, min);
    const bool ok = e && e->p;
    if (ok) {
        e->used = true;
        *fb = (vpx_codec_frame_buffer_t){.data = e->p, .size = e->size, .priv = e};
    }
    const unsigned long total = (unsigned long)set->bytes;
    o2n_spin_unlock(&g_fb_lk);
    if (!ok)
        O2N_ERR("%s: decoder %u: no frame buffer of %lu bytes (%lu MiB in frame buffers)",
                set->who ? set->who : "vpx", set->k, (unsigned long)min, total >> 20);
    return ok ? 0 : -1;
}

int o2n_vpx_release_fb(void *priv, vpx_codec_frame_buffer_t *fb) {
    (void)priv;
    if (fb && fb->priv) {
        o2n_spin_lock(&g_fb_lk);
        ((O2nVpxFb *)fb->priv)->used = false;
        o2n_spin_unlock(&g_fb_lk);
    }
    return 0;
}

/* After libvpx's decoder is gone, which had some of them. */
void o2n_vpx_fb_unuse(O2nVpxFbSet *set) {
    o2n_spin_lock(&g_fb_lk);
    for (O2nVpxFb *e = set->fb; e < set->fb + O2N_VPX_FB_MAX; e++) e->used = false;
    o2n_spin_unlock(&g_fb_lk);
}

void o2n_vpx_fb_free_all(O2nVpxFbSet *set) {
    o2n_spin_lock(&g_fb_lk);
    for (O2nVpxFb *e = set->fb; e < set->fb + O2N_VPX_FB_MAX; e++) {
        if (e->p) o2n_gpu_arena_free(e->p);
        *e = (O2nVpxFb){.p = NULL};
    }
    set->bytes = 0;
    o2n_spin_unlock(&g_fb_lk);
}

uint32_t o2n_vpx_fb_count(const O2nVpxFbSet *set) {
    uint32_t have = 0;
    for (const O2nVpxFb *e = set->fb; e < set->fb + O2N_VPX_FB_MAX; e++) have += e->p != NULL;
    return have;
}

/* --- threads --------------------------------------------------------------- */

/* Makes and starts a thread that may run on all of the game's cores. */
static Result thread_run(Thread *t, ThreadFunc entry, void *arg, size_t stack, int core) {
    Result rc = threadCreate(t, entry, arg, NULL, stack, THREAD_PRIO, core);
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
    Mutex lock;
    CondVar changed;
    Thread thread;
};

/* With the lock held. */
static void vt_set(VPxWorker *w, VPxWorkerStatus status) {
    w->status_ = status;
    condvarWakeAll(&w->impl_->changed);
}

/* The caller's side: lets a running job end, then gives the thread its next
   order: WORKING, do the job; NOT_OK, end; OK, nothing. */
static void vt_order(VPxWorker *w, VPxWorkerStatus order) {
    VPxWorkerImpl *const im = w->impl_;
    mutexLock(&im->lock);
    while (w->status_ == VPX_WORKER_STATUS_WORKING) condvarWait(&im->changed, &im->lock);
    if (order != VPX_WORKER_STATUS_OK) vt_set(w, order);
    mutexUnlock(&im->lock);
}

static void vt_execute(VPxWorker *w) {
    if (w->hook && !w->hook(w->data1, w->data2)) w->had_error = 1;
}

static void vt_main(void *arg) {
    VPxWorker *const w = (VPxWorker *)arg;
    VPxWorkerImpl *const im = w->impl_;
    mutexLock(&im->lock);
    while (w->status_ != VPX_WORKER_STATUS_NOT_OK) {
        if (w->status_ == VPX_WORKER_STATUS_OK) {
            condvarWait(&im->changed, &im->lock);
            continue;
        }
        mutexUnlock(&im->lock); /* a job may take long */
        vt_execute(w);
        mutexLock(&im->lock);
        vt_set(w, VPX_WORKER_STATUS_OK);
    }
    mutexUnlock(&im->lock);
}

static void vt_init(VPxWorker *w) {
    *w = (VPxWorker){.status_ = VPX_WORKER_STATUS_NOT_OK};
}

static void vt_launch(VPxWorker *w) {
    if (w->impl_) vt_order(w, VPX_WORKER_STATUS_WORKING);
}

/* False: a job since the last reset failed. */
static int vt_sync(VPxWorker *w) {
    if (w->impl_) vt_order(w, VPX_WORKER_STATUS_OK);
    return w->had_error == 0;
}

/* Before the first job, which makes the thread, or before other jobs. The
   threads start on the three cores in turn. */
static int vt_reset(VPxWorker *w) {
    static uint32_t turn;
    w->had_error = 0;
    if (w->status_ != VPX_WORKER_STATUS_NOT_OK)
        return w->status_ == VPX_WORKER_STATUS_OK || vt_sync(w);
    w->impl_ = calloc(1, sizeof(*w->impl_));
    if (!w->impl_) return 0;
    mutexInit(&w->impl_->lock);
    condvarInit(&w->impl_->changed);
    w->status_ = VPX_WORKER_STATUS_OK; /* before the thread looks */
    const Result rc =
        thread_run(&w->impl_->thread, vt_main, w, VPX_STACK, (int)(turn++ % 3u));
    if (R_FAILED(rc)) {
        free(w->impl_);
        w->impl_ = NULL;
        w->status_ = VPX_WORKER_STATUS_NOT_OK;
        O2N_ERR("movie: libvpx thread: 0x%x", rc);
    }
    return R_SUCCEEDED(rc);
}

static void vt_end(VPxWorker *w) {
    if (!w->impl_) return; /* it has no thread, and NOT_OK says so */
    vt_order(w, VPX_WORKER_STATUS_NOT_OK);
    threadWaitForExit(&w->impl_->thread);
    threadClose(&w->impl_->thread);
    free(w->impl_);
    w->impl_ = NULL;
}

const VPxWorkerInterface *vpx_get_worker_interface(void) {
    static const VPxWorkerInterface ours = {.init = vt_init, .reset = vt_reset, .sync = vt_sync,
                                            .launch = vt_launch, .execute = vt_execute,
                                            .end = vt_end};
    return &ours;
}

/* --- decoding -------------------------------------------------------------- */

static bool is_vp9(const O2nMovieDec *d) {
    return d->type == MV_TYPE_VP9;
}

static const char *codec_name(const O2nMovieDec *d) {
    return is_vp9(d) ? "VP9" : "VP8";
}

/* newlib's heap in use, for the log. */
static unsigned long heap_kib(void) {
    return (unsigned long)(mallinfo().uordblks >> 10);
}

static void codec_close(uint32_t k) {
    const bool open = g_vpx_on[k];
    g_vpx_on[k] = false;
    if (open)
        vpx_codec_destroy(&g_vpx[k]);
    o2n_vpx_fb_unuse(&g_fb[k]); /* kept for the next stream */
}

bool o2n_vpx_open(vpx_codec_ctx_t *vpx, O2nVpxFbSet *set, bool vp9, int w, int h) {
    const vpx_codec_dec_cfg_t cfg = {
        .threads = O2N_VPX_THREADS, .w = (unsigned)w, .h = (unsigned)h};
    vpx_codec_err_t err =
        vpx_codec_dec_init(vpx, vp9 ? vpx_codec_vp9_dx() : vpx_codec_vp8_dx(), &cfg, 0);
    if (err != VPX_CODEC_OK) {
        O2N_ERR("%s: decoder %u: libvpx cannot make a %s decoder: %s", set->who, set->k,
                vp9 ? "VP9" : "VP8", vpx_codec_err_to_string(err));
        return false;
    }
    if (!vp9) return true; /* VP8 has none of what follows */
    err = vpx_codec_set_frame_buffer_functions(vpx, o2n_vpx_get_fb, o2n_vpx_release_fb, set);
    if (err != VPX_CODEC_OK)
        O2N_ERR("%s: decoder %u: libvpx frame buffer callbacks: %s; its own allocation is used",
                set->who, set->k, vpx_codec_err_to_string(err));
    vpx_codec_control(vpx, VP9D_SET_ROW_MT, 1);
    vpx_codec_control(vpx, VP9D_SET_LOOP_FILTER_OPT, 1);
    return true;
}

static bool codec_open(O2nMovieDec *d, uint32_t k, MvSize s) {
    const unsigned long heap = heap_kib();
    g_fb[k].who = "movie";
    g_fb[k].k = k;
    g_vpx_on[k] = o2n_vpx_open(&g_vpx[k], &g_fb[k], is_vp9(d), s.w, s.h);
    if (g_vpx_on[k])
        MV_INFO(d, "libvpx %s, %s decoder, %d threads; newlib heap in use %lu -> %lu KiB",
                vpx_codec_version_str(), codec_name(d), O2N_VPX_THREADS, heap, heap_kib());
    return g_vpx_on[k];
}

/* Decodes a packet. The last picture it gave, NULL if there is none. */
static const vpx_image_t *codec_decode(O2nMovieDec *d, vpx_codec_ctx_t *vpx, const uint8_t *data,
                                       int32_t len) {
    const uint64_t begin = o2n_movie_now();
    if (vpx_codec_decode(vpx, data, (unsigned)len, NULL, 0) != VPX_CODEC_OK) {
        if (mv_first(d, MV_TOLD_DECODE)) {
            const char *const more = vpx_codec_error_detail(vpx);
            MV_ERR(d, "%s decode error (first case, %d bytes): %s %s", codec_name(d), len,
                   vpx_codec_error(vpx), more ? more : "");
        }
        return NULL;
    }
    const vpx_image_t *last = NULL;
    vpx_codec_iter_t at = NULL;
    for (const vpx_image_t *img; (img = vpx_codec_get_frame(vpx, &at)) != NULL;) last = img;
    const uint64_t took = o2n_movie_now() - begin;
    d->dec_n++;
    d->dec_ns += took;
    d->dec_max = took > d->dec_max ? took : d->dec_max;
    return last;
}

/* Puts a picture into output buffer slot, as NV12 of size s: cropped, or black
   at the right and below. */
static bool picture_store(O2nMovieDec *d, const vpx_image_t *img, int32_t slot, MvSize s) {
    if (img->fmt != VPX_IMG_FMT_I420) {
        if (mv_first(d, MV_TOLD_LAYOUT))
            MV_ERR(d, "%s pictures of libvpx format 0x%x cannot be converted (only 8-bit 4:2:0 "
                   "can); dropped", codec_name(d), (unsigned)img->fmt);
        return false;
    }
    const MvSize has = {(int)img->d_w, (int)img->d_h};
    if ((has.w != s.w || has.h != s.h) && mv_first(d, MV_TOLD_SIZE))
        MV_ERR(d, "%s picture %u x %u does not match the output %d x %d (first case): cropped / "
               "padded", codec_name(d), img->d_w, img->d_h, s.w, s.h);
    /* A stream that does not name its colours has those usual for its size. */
    d->bt709 = img->cs == VPX_CS_UNKNOWN ? s.h >= 720 : img->cs == VPX_CS_BT_709;
    d->full = img->range == VPX_CR_FULL_RANGE;
    if (!o2n_movie_room(&d->frm[slot], &d->frm_cap[slot], o2n_nv12_size(s.w, s.h))) {
        if (mv_first(d, MV_TOLD_NO_FRAME))
            MV_ERR(d, "no memory for a %d x %d picture (slot %d)", s.w, s.h, slot);
        return false;
    }
    const uint64_t begin = o2n_movie_now();
    o2n_i420_to_nv12(img->planes[VPX_PLANE_Y], img->stride[VPX_PLANE_Y], img->planes[VPX_PLANE_U],
                     img->stride[VPX_PLANE_U], img->planes[VPX_PLANE_V], img->stride[VPX_PLANE_V],
                     has.w, has.h, d->frm[slot], s.w, s.h);
    d->cvt_ns += o2n_movie_now() - begin;
    return true;
}

static void report(const O2nMovieDec *d, const O2nVpxFbSet *set) {
    const MvMs dec = mv_mean(d->dec_ns, d->dec_n), nv12 = mv_mean(d->cvt_ns, d->dec_n);
    MV_INFO(d, "%lu packets: libvpx " MV_MS " ms a packet (longest %lu ms), to NV12 " MV_MS
            " ms; %u frame buffers, %lu MiB",
            (unsigned long)d->dec_n, dec.ms, dec.part, (unsigned long)(d->dec_max / 1000000u),
            nv12.ms, nv12.part, o2n_vpx_fb_count(set), (unsigned long)(set->bytes >> 20));
}

/* A packet from its input buffer to output buffer slot. False: no picture. */
static bool decode(O2nMovieDec *d, uint32_t k, const O2nMvPacket *pk, int32_t slot, MvSize s) {
    if (pk->size <= 0 || (!g_vpx_on[k] && !codec_open(d, k, s))) return false;
    const vpx_image_t *const img = codec_decode(d, &g_vpx[k], d->in[pk->in] + pk->off, pk->size);
    if (!img || !picture_store(d, img, slot, s)) return false;
    if (d->dec_n % REPORT_PACKETS == 0u) report(d, &g_fb[k]);
    return true;
}

/* --- the worker ------------------------------------------------------------ */

/* Does the next packet of d, if it has one and an output buffer for it. */
static bool pump_one(O2nMovieDec *d, uint32_t k) {
    O2nMvPacket pk;
    int32_t slot = 0;
    o2n_spin_lock(&d->lk);
    const bool ready = d->key && __atomic_load_n(&d->req, __ATOMIC_ACQUIRE) == MV_REQ_NONE &&
                       d->in[0] && o2n_mv_take(&d->c, &pk, &slot);
    const MvSize size = mv_size(d);
    o2n_spin_unlock(&d->lk);
    if (!ready) return false;

    const bool got = decode(d, k, &pk, slot, size);
    o2n_spin_lock(&d->lk);
    const uint32_t events = o2n_mv_done(&d->c, &pk, slot, got); /* a bit for each to raise */
    o2n_spin_unlock(&d->lk);
    const uint64_t now = o2n_movie_now();
    for (int32_t ev = O2N_MV_EV_INPUT; ev <= O2N_MV_EV_OUTPUT; ev++)
        if (events >> ev & 1u) o2n_movie_post(d, ev, now);
    return true;
}

/* The client is gone: all of its slot's memory goes back. */
static void free_slot(O2nMovieDec *d, uint32_t k) {
    O2nVpxFbSet *set = &g_fb[k];
    codec_close(k);
    const uint32_t frames = o2n_vpx_fb_count(set);
    const size_t frame_bytes = set->bytes;
    o2n_vpx_fb_free_all(set);

    size_t out_bytes = 0;
    for (uint32_t i = 0; i < O2N_MV_NOUT; i++) {
        if (!d->frm[i])
            continue;
        o2n_gpu_arena_free(d->frm[i]);
        out_bytes += d->frm_cap[i];
        d->frm_cap[i] = 0;
        d->frm[i] = NULL;
    }
    /* Gone before they are freed: a packet may still be queued in one, and
       pump_one leaves a decoder without input buffers alone. */
    uint8_t *in[O2N_MV_NIN];
    o2n_spin_lock(&d->lk);
    memcpy(in, d->in, sizeof(in));
    memset(d->in, 0, sizeof(d->in));
    o2n_spin_unlock(&d->lk);
    for (uint32_t i = 0; i < O2N_MV_NIN; i++) {
        if (in[i]) o2n_gpu_arena_free(in[i]);
    }
    if (d->rgba) {
        o2n_gpu_arena_free(d->rgba);
        d->rgba_cap = 0;
        d->rgba = NULL;
    }
    O2N_INFO("movie: decoder %u: freed %lu MiB of output slots and %lu MiB in %u frame buffers",
             k, (unsigned long)(out_bytes >> 20), (unsigned long)(frame_bytes >> 20), frames);
    o2n_gpu_arena_trim();
}

static void do_request(O2nMovieDec *d, uint32_t k, uint32_t req) {
    const bool closes = req == MV_REQ_CLOSE;
    if (closes || req == MV_REQ_FLUSH) {
        o2n_spin_lock(&d->lk);
        o2n_mv_reset(&d->c, o2n_movie_now(), closes);
        o2n_spin_unlock(&d->lk);
    }
    if (closes)
        codec_close(k);
    if (req == MV_REQ_FREE)
        free_slot(d, k);
}

/* What decoder slot k has for the worker: a request goes first. False: nothing. */
static bool serve(uint32_t k) {
    O2nMovieDec *const d = &g_o2n_movie.dec[k];
    const uint32_t asked = __atomic_load_n(&d->req, __ATOMIC_ACQUIRE);
    if (asked == MV_REQ_NONE) return pump_one(d, k);
    do_request(d, k, asked);
    __atomic_store_n(&d->req, MV_REQ_NONE, __ATOMIC_RELEASE);
    svcSignalToAddress(&d->req, SignalType_Signal, 0, -1);
    return true;
}

static void worker_main(void *arg) {
    uint32_t *const work = &((O2nMovieState *)arg)->work;
    while (true) {
        /* Before the look around: work added during it ends the wait at once. */
        const uint32_t seen = __atomic_load_n(work, __ATOMIC_ACQUIRE);
        uint32_t served = 0;
        for (uint32_t k = 0; k < MV_MAX_DEC; k++) served += serve(k);
        if (served == 0u)
            svcWaitForAddress(work, ArbitrationType_WaitIfEqual, (s32)seen, -1);
    }
}

/* --- starting a worker, this one or nn::codec's (vdec_vpx.c) ---------------- */

bool o2n_vpx_worker_start(O2nVpxWorker *w) {
    /* A wrong fast conversion only costs colours: say so, and play. */
    void *const scratch = malloc(O2N_YUV_SELFTEST_BYTES);
    const size_t wrong = scratch ? o2n_yuv_selftest(scratch) : 0; /* the byte's number + 1 */
    free(scratch);
    if (wrong)
        O2N_ERR("%s: picture conversion self-test: the fast path differs at byte %lu", w->who,
                (unsigned long)(wrong - 1u));
    const Result rc = thread_run(&w->thread, w->run, w->arg, WORKER_STACK, -2);
    if (R_SUCCEEDED(rc)) {
        __atomic_store_n(w->up, true, __ATOMIC_RELEASE);
        O2N_INFO("%s: %sdecoder worker up (priority 0x%x, cores 0x%x, %d libvpx threads); "
                 "picture conversion self-test %s", w->who, w->kind, THREAD_PRIO, THREAD_CORES,
                 O2N_VPX_THREADS, wrong ? "FAILED" : "ok");
        return true;
    }
    O2N_ERR("%s: no thread for the decoder worker (0x%x): %smovies cannot play", w->who, rc,
            w->kind);
    return false;
}

/* Without the worker each new decoder is refused. */
bool o2n_movie_start(void) {
    static O2nVpxWorker worker = {.who = "movie", .kind = "", .run = worker_main,
                                  .arg = &g_o2n_movie, .up = &g_o2n_movie.worker_up};
    return o2n_vpx_worker_start(&worker);
}
