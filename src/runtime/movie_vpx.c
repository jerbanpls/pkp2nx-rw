/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include <errno.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>
#include <unistd.h>

#include "movie_priv.h"
#include "o2n/arena.h"
#include "o2n/log.h"
#include "o2n/yuv.h"
#include "vpx/vp8dx.h"
#include "vpx/vpx_decoder.h"
#include "vpx_glue.h"
#include "vpx_util/vpx_thread.h"

#define VPX_STACK      (512u << 10) /* of each of libvpx's threads */
#define WORKER_STACK   (1u << 20)
#define WORKER_PRIO    0x2C
#define WORKER_CORES   0x7
#define BIG_VPX_ALLOC  (256u << 10)
#define REPORT_PACKETS 300u

struct VPxWorkerImpl {
    Thread t;
    Mutex m;
    CondVar c;
};

/* The worker thread, and for each decoder slot libvpx's decoder if _on. */
static Thread g_worker;
static bool g_vpx_on[MV_MAX_DEC];
static vpx_codec_ctx_t g_vpx[MV_MAX_DEC];
static O2nVpxFbSet g_fb[MV_MAX_DEC];
static O2nSpin g_fb_lk = O2N_SPIN_INIT;
static uint32_t g_vt_next;

void *o2n_vpx_malloc(size_t n) {
    if (n >= BIG_VPX_ALLOC) {
        void *p = o2n_gpu_arena_alloc(64u, n);
        if (p) return p;
    }
    return malloc(n);
}

void o2n_vpx_free(void *p) {
    if (o2n_gpu_arena_owns(p)) o2n_gpu_arena_free(p);
    else free(p);
}

long sysconf(int name) {
    if (name == _SC_NPROCESSORS_ONLN || name == _SC_NPROCESSORS_CONF)
        return 3;
    errno = EINVAL;
    return -1;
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

void o2n_vpx_fb_unuse(O2nVpxFbSet *s) {
    o2n_spin_lock(&g_fb_lk);
    for (int i = 0; i < O2N_VPX_FB_MAX; i++) s->fb[i].used = false;
    o2n_spin_unlock(&g_fb_lk);
}

void o2n_vpx_fb_free_all(O2nVpxFbSet *s) {
    o2n_spin_lock(&g_fb_lk);
    for (int i = 0; i < O2N_VPX_FB_MAX; i++) {
        if (s->fb[i].p) o2n_gpu_arena_free(s->fb[i].p);
        s->fb[i].p = NULL;
        s->fb[i].size = 0;
        s->fb[i].used = false;
    }
    s->bytes = 0;
    o2n_spin_unlock(&g_fb_lk);
}

uint32_t o2n_vpx_fb_count(const O2nVpxFbSet *s) {
    uint32_t n = 0;
    for (int i = 0; i < O2N_VPX_FB_MAX; i++) {
        if (s->fb[i].p) n++;
    }
    return n;
}

static void vt_execute(VPxWorker *w) {
    if (w->hook) w->had_error |= !w->hook(w->data1, w->data2);
}

static void vt_loop(void *arg) {
    VPxWorker *w = (VPxWorker *)arg;
    VPxWorkerImpl *im = w->impl_;
    mutexLock(&im->m);
    for (;;) {
        while (w->status_ == VPX_WORKER_STATUS_OK)
            condvarWait(&im->c, &im->m);
        if (w->status_ != VPX_WORKER_STATUS_WORKING) break;
        mutexUnlock(&im->m);
        vt_execute(w); /* the job itself runs without the lock */
        mutexLock(&im->m);
        w->status_ = VPX_WORKER_STATUS_OK;
        condvarWakeAll(&im->c); /* whoever syncs with it */
    }
    mutexUnlock(&im->m); /* told to end */
}

static void vt_change(VPxWorker *w, VPxWorkerStatus st) {
    VPxWorkerImpl *im = w->impl_;
    if (!im) return;
    mutexLock(&im->m);
    const bool alive = w->status_ >= VPX_WORKER_STATUS_OK;
    while (alive && w->status_ != VPX_WORKER_STATUS_OK)
        condvarWait(&im->c, &im->m); /* its last job is not done */
    if (alive && st != VPX_WORKER_STATUS_OK) {
        w->status_ = st; /* a job for its loop, or the end of it */
        condvarWakeAll(&im->c);
    }
    mutexUnlock(&im->m);
}

static void vt_init(VPxWorker *w) {
    memset(w, 0, sizeof(*w));
    w->status_ = VPX_WORKER_STATUS_NOT_OK;
}

static int vt_sync(VPxWorker *w) {
    vt_change(w, VPX_WORKER_STATUS_OK);
    return !w->had_error;
}

static int vt_reset(VPxWorker *w) {
    w->had_error = 0;
    if (w->status_ >= VPX_WORKER_STATUS_OK)
        return (w->status_ > VPX_WORKER_STATUS_OK) ? vt_sync(w) : 1;
    VPxWorkerImpl *im = (VPxWorkerImpl *)calloc(1, sizeof(*im));
    if (!im) return 0;
    mutexInit(&im->m);
    condvarInit(&im->c);
    w->impl_ = im;
    int core = (int)(g_vt_next++ % 3u);
    w->status_ = VPX_WORKER_STATUS_OK;
    Result rc = threadCreate(&im->t, vt_loop, w, NULL, VPX_STACK, WORKER_PRIO, core);
    if (R_SUCCEEDED(rc)) {
        svcSetThreadCoreMask(im->t.handle, -3, WORKER_CORES);
        rc = threadStart(&im->t);
        if (R_FAILED(rc)) threadClose(&im->t);
    }
    if (R_SUCCEEDED(rc))
        return 1;
    w->impl_ = NULL;
    w->status_ = VPX_WORKER_STATUS_NOT_OK;
    free(im);
    O2N_ERR("movie: libvpx thread: 0x%x", rc);
    return 0;
}

static void vt_launch(VPxWorker *w) {
    vt_change(w, VPX_WORKER_STATUS_WORKING);
}

static void vt_end(VPxWorker *w) {
    VPxWorkerImpl *im = w->impl_;
    if (im) {
        Thread *t = &im->t;
        vt_change(w, VPX_WORKER_STATUS_NOT_OK); /* its loop ends */
        threadWaitForExit(t);
        threadClose(t);
        w->impl_ = NULL;
        free(im);
    }
    w->status_ = VPX_WORKER_STATUS_NOT_OK; /* also of one that had no thread */
}

static VPxWorkerInterface g_wi = {
    vt_init, vt_reset, vt_sync, vt_launch, vt_execute, vt_end
};

int vpx_set_worker_interface(const VPxWorkerInterface *wi) {
    if (!wi || !wi->init || !wi->reset || !wi->sync ||
        !wi->launch || !wi->execute || !wi->end)
        return 0;
    g_wi = *wi;
    return 1;
}

const VPxWorkerInterface *vpx_get_worker_interface(void) {
    return &g_wi;
}

static uint64_t now_ns(void) {
    return armTicksToNs(armGetSystemTick());
}

static void codec_close(uint32_t k) {
    const bool open = g_vpx_on[k];
    g_vpx_on[k] = false;
    if (open)
        vpx_codec_destroy(&g_vpx[k]);
    o2n_vpx_fb_unuse(&g_fb[k]); /* kept for the next stream */
}

static bool codec_open(O2nMovieDec *d, uint32_t k, int w, int h) {
    struct mallinfo m0 = mallinfo();
    vpx_codec_dec_cfg_t cfg = { .threads = O2N_VPX_THREADS, .w = (unsigned)w, .h = (unsigned)h };
    vpx_codec_iface_t *iface = (d->type == MV_TYPE_VP8) ? vpx_codec_vp8_dx() : vpx_codec_vp9_dx();
    const char *cname = (d->type == MV_TYPE_VP8) ? "VP8" : "VP9";
    vpx_codec_err_t er = vpx_codec_dec_init(&g_vpx[k], iface, &cfg, 0);
    if (er != VPX_CODEC_OK) {
        O2N_ERR("movie: decoder %u: libvpx cannot make a %s decoder: %s",
                k, cname, vpx_codec_err_to_string(er));
        return false;
    }
    if (d->type == MV_TYPE_VP9) {
        g_fb[k].who = "movie";
        g_fb[k].k = k;
        er = vpx_codec_set_frame_buffer_functions(&g_vpx[k], o2n_vpx_get_fb,
                                                  o2n_vpx_release_fb, &g_fb[k]);
        if (er != VPX_CODEC_OK)
            O2N_ERR("movie: decoder %u: libvpx frame buffer callbacks: %s; its own allocation is used",
                    k, vpx_codec_err_to_string(er));
        /* Rows and the loop filter on several threads. */
        vpx_codec_control(&g_vpx[k], VP9D_SET_ROW_MT, 1);
        vpx_codec_control(&g_vpx[k], VP9D_SET_LOOP_FILTER_OPT, 1);
    }
    const struct mallinfo m1 = mallinfo();
    g_vpx_on[k] = true;
    O2N_INFO("movie: decoder %u: libvpx %s, %s decoder, %d threads; newlib heap in use %lu -> %lu KiB",
             k, vpx_codec_version_str(), cname, O2N_VPX_THREADS,
             (unsigned long)(m0.uordblks >> 10), (unsigned long)(m1.uordblks >> 10));
    return true;
}

static bool decode(O2nMovieDec *d, uint32_t k, const uint8_t *p, int32_t n,
                   int32_t s, int w, int h) {
    if (!g_vpx_on[k] && !codec_open(d, k, w, h)) return false;
    const char *cname = (d->type == MV_TYPE_VP8) ? "VP8" : "VP9";
    uint64_t t0 = now_ns();
    vpx_codec_err_t er = vpx_codec_decode(&g_vpx[k], p, (unsigned int)n, NULL, 0);
    if (er != VPX_CODEC_OK) {
        if (!(__atomic_fetch_or(&d->once, 1u << 16, __ATOMIC_RELAXED) & (1u << 16))) {
            const char *det = vpx_codec_error_detail(&g_vpx[k]);
            O2N_ERR("movie: decoder %u: %s decode error (first case, %d bytes): %s %s",
                    k, cname, n, vpx_codec_error(&g_vpx[k]), det ? det : "");
        }
        return false;
    }
    vpx_codec_iter_t iter = NULL;
    vpx_image_t *img = NULL, *last = NULL;
    while ((img = vpx_codec_get_frame(&g_vpx[k], &iter)) != NULL) last = img;
    uint64_t t1 = now_ns();
    d->dec_n++;
    d->dec_ns += (t1 - t0);
    if (t1 - t0 > d->dec_max) d->dec_max = (t1 - t0);
    if (!last) return false;
    if (last->fmt != VPX_IMG_FMT_I420) {
        if (!(__atomic_fetch_or(&d->once, 1u << 17, __ATOMIC_RELAXED) & (1u << 17)))
            O2N_ERR("movie: decoder %u: %s pictures of libvpx format 0x%x cannot be converted (only 8-bit 4:2:0 can); dropped",
                    k, cname, (unsigned)last->fmt);
        return false;
    }
    if ((int)last->d_w != w || (int)last->d_h != h) {
        if (!(__atomic_fetch_or(&d->once, 1u << 18, __ATOMIC_RELAXED) & (1u << 18)))
            O2N_ERR("movie: decoder %u: %s picture %u x %u does not match the output %d x %d (first case): cropped / padded",
                    k, cname, last->d_w, last->d_h, w, h);
    }
    d->bt709 = (last->cs == VPX_CS_BT_709 || (last->cs == VPX_CS_UNKNOWN && h >= 720));
    d->full = (last->range == VPX_CR_FULL_RANGE);

    size_t need = o2n_nv12_size(w, h);
    if (d->frm_cap[s] < need) {
        if (d->frm[s]) o2n_gpu_arena_free(d->frm[s]);
        d->frm[s] = (uint8_t *)o2n_gpu_arena_alloc(0x1000u, need);
        d->frm_cap[s] = d->frm[s] ? (uint32_t)need : 0u;
    }
    if (!d->frm[s]) {
        if (!(__atomic_fetch_or(&d->once, 1u << 19, __ATOMIC_RELAXED) & (1u << 19)))
            O2N_ERR("movie: decoder %u: no memory for a %d x %d picture (slot %d)", k, w, h, s);
        return false;
    }
    uint64_t c0 = now_ns();
    o2n_i420_to_nv12(last->planes[0], last->stride[0],
                     last->planes[1], last->stride[1],
                     last->planes[2], last->stride[2],
                     (int)last->d_w, (int)last->d_h,
                     d->frm[s], w, h);
    d->cvt_ns += (now_ns() - c0);

    if (d->dec_n % REPORT_PACKETS == 0u) {
        uint64_t d_avg = d->dec_ns / d->dec_n;
        uint64_t c_avg = d->cvt_ns / d->dec_n;
        O2N_INFO("movie: decoder %u: %lu packets: libvpx %lu.%02lu ms a packet (longest %lu ms), to NV12 %lu.%02lu ms; %u frame buffers, %lu MiB",
                 k, (unsigned long)d->dec_n,
                 (unsigned long)(d_avg / 1000000ull), (unsigned long)((d_avg / 10000ull) % 100ull),
                 (unsigned long)(d->dec_max / 1000000ull),
                 (unsigned long)(c_avg / 1000000ull), (unsigned long)((c_avg / 10000ull) % 100ull),
                 o2n_vpx_fb_count(&g_fb[k]), (unsigned long)(g_fb[k].bytes >> 20));
    }
    return true;
}

static bool pump_one(O2nMovieDec *d, uint32_t k) {
    O2nMvPacket pk;
    int32_t s = 0;
    int w = 1920, h = 1080;
    o2n_spin_lock(&d->lk);
    bool ok = d->key && !__atomic_load_n(&d->req, __ATOMIC_ACQUIRE) &&
              d->in[0] && o2n_mv_take(&d->c, &pk, &s);
    if (ok) {
        if (d->w > 0) w = d->w;
        if (d->h > 0) h = d->h;
    }
    o2n_spin_unlock(&d->lk);
    if (!ok) return false;

    bool got = (pk.size > 0) && decode(d, k, d->in[pk.in] + pk.off, pk.size, s, w, h);
    o2n_spin_lock(&d->lk);
    const uint32_t ev = o2n_mv_done(&d->c, &pk, s, got); /* a bit per event to raise */
    o2n_spin_unlock(&d->lk);
    const uint64_t now = o2n_movie_now();
    if (ev & (1u << O2N_MV_EV_INPUT)) o2n_movie_post(d, O2N_MV_EV_INPUT, now);
    if (ev & (1u << O2N_MV_EV_OUTPUT)) o2n_movie_post(d, O2N_MV_EV_OUTPUT, now);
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
    for (uint32_t i = 0; i < O2N_MV_NIN; i++) {
        if (d->in[i]) o2n_gpu_arena_free(d->in[i]); /* hk_dtor forgets them */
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

static void worker_main(void *arg) {
    (void)arg;
    for (;;) {
        /* Before the look around: work added during it ends the wait at once. */
        const uint32_t seen = __atomic_load_n(&g_o2n_movie.work, __ATOMIC_ACQUIRE);
        bool did = false;
        for (uint32_t k = 0; k < MV_MAX_DEC; k++) {
            O2nMovieDec *const d = g_o2n_movie.dec + k;
            const uint32_t asked = __atomic_load_n(&d->req, __ATOMIC_ACQUIRE);
            if (asked == MV_REQ_NONE) {
                did |= pump_one(d, k);
                continue;
            }
            do_request(d, k, asked);
            __atomic_store_n(&d->req, 0u, __ATOMIC_RELEASE);
            svcSignalToAddress(&d->req, SignalType_Signal, 0, -1);
            did = true;
        }
        if (!did)
            svcWaitForAddress(&g_o2n_movie.work, ArbitrationType_WaitIfEqual, (s32)seen, -1);
    }
}

bool o2n_movie_worker_start(void) {
    size_t bad = 0;
    void *scratch = malloc(O2N_YUV_SELFTEST_BYTES);
    if (scratch) {
        bad = o2n_yuv_selftest(scratch);
        free(scratch);
    }
    if (bad)
        O2N_ERR("movie: picture conversion self-test: the fast path differs at byte %lu",
                (unsigned long)(bad - 1u));

    Result rc = threadCreate(&g_worker, worker_main, NULL, NULL, WORKER_STACK, WORKER_PRIO, -2);
    const bool made = R_SUCCEEDED(rc);
    if (made) {
        svcSetThreadCoreMask(g_worker.handle, -3, WORKER_CORES);
        rc = threadStart(&g_worker);
    }
    const bool running = R_SUCCEEDED(rc);
    if (!running) {
        if (made) threadClose(&g_worker);
        O2N_ERR("movie: no thread for the decoder worker (0x%x): movies cannot play", rc);
        return false;
    }
    __atomic_store_n(&g_o2n_movie.worker_up, true, __ATOMIC_RELEASE); /* hk_ctor looks */
    O2N_INFO("movie: decoder worker up (priority 0x%x, cores 0x%x, %d libvpx threads); picture conversion self-test %s",
             WORKER_PRIO, WORKER_CORES, O2N_VPX_THREADS, bad ? "FAILED" : "ok");
    return true;
}

bool o2n_movie_start(void) {
    return o2n_movie_worker_start();
}
