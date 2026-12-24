/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include <stddef.h>
#include <string.h>
#include <switch/arm/counter.h>
#include <switch/kernel/svc.h>
#include <switch/result.h>
#include <switch/types.h>

#include "movie_priv.h"
#include "o2n/arena.h"
#include "o2n/commit.h"
#include "o2n/gfx.h"
#include "o2n/log.h"
#include "o2n/util.h"
#include "o2n/yuv.h"

/* The SDK's functions these hooks call (O2nMovieSdk), by what they do:
   raise an event; an ABuffer's data, capacity and range; its MediaCodec
   entries' sync fence; a metadata's numbers and rectangles; a thread. */
typedef void (*FnSignal)(void *event);

typedef void *(*FnData)(const void *abuf);
typedef size_t (*FnCap)(const void *abuf);
typedef void (*FnSetData)(void *abuf, void *bytes, size_t cap);
typedef void (*FnSetRange)(void *abuf, int from, int len);
typedef void *(*FnSync)(const void *abuf);

typedef bool (*FnFindI32)(const void *meta, const char *key, int *value);
typedef void (*FnSetI32)(void *meta, const char *key, int value);
typedef void (*FnSetRect)(void *meta, const char *key, int left, int top, int right, int bottom);

typedef uint32_t (*FnCreate)(void *tt, void (*fn)(void *), void *arg,
                             void *stack, size_t size, int prio);
typedef void (*FnStart)(void *tt);
typedef void (*FnSetName)(void *tt, const char *name);

#define SDK_FN(t, f) ((t)(uintptr_t)g_o2n_movie.sdk.f)

#define DEFER_INPUT_NS 2000000ull
#define NOTIFIER_PRIO  10
#define PACE_PICS      300u

enum {
    C_CONFIGURE = 0,
    C_EVENTS,
    C_START,
    C_STOP,
    C_RESET,
    C_FLUSH,
    C_ACQ_IN,
    C_SEND,
    C_ACQ_OUT,
    C_OUT_FMT,
    C_BUF_FMT,
    C_OUT_SIZE,
    C_GET_OUT,
    C_RELEASE
};

static const char *const k_ev_name[4] = { "input", "output", "format", "error" };

O2nMovieState g_o2n_movie;

/* Events to raise later: the queue, its lock, and a number that changes with
   each entry, which the notifier thread sleeps on. */
static O2nMvDefer g_dq;
static O2nSpin g_dq_lk = O2N_SPIN_INIT;
static uint32_t g_dq_seq;
static O2nMovieDec *g_sig_dec;
static _Alignas(16) uint8_t g_nt_thread[0x400];
static _Alignas(0x1000) uint8_t g_nt_stack[0x10000];
static uint32_t g_nt_state;

uint64_t o2n_movie_now(void) {
    return armTicksToNs(armGetSystemTick());
}

static bool readable(const void *p, size_t n) {
    if (!p) return false;
    uint64_t a = (uint64_t)(uintptr_t)p;
    if (n && o2n_commit_inside(&g_o2n_commit, a) &&
        o2n_commit_inside(&g_o2n_commit, a + n - 1u))
        return true;
    uint64_t end = a + n;
    while (a < end) {
        MemoryInfo mi;
        u32 pi = 0;
        if (R_FAILED(svcQueryMemory(&mi, &pi, a))) return false;
        if (!(mi.perm & Perm_R) || mi.type == MemType_Unmapped || mi.addr + mi.size <= a)
            return false;
        a = mi.addr + mi.size;
    }
    return true;
}

static uint32_t dec_index(const O2nMovieDec *d) {
    return (uint32_t)(d - g_o2n_movie.dec);
}

static O2nMovieDec *dec_of(void **self) {
    if (!self) return NULL;
    O2nMovieDec *d = (O2nMovieDec *)self[1];
    if (d < g_o2n_movie.dec || d >= g_o2n_movie.dec + MV_MAX_DEC || !d->key)
        return NULL;
    return d;
}

static bool trace(O2nMovieDec *d, unsigned kind) {
    uint32_t n = __atomic_add_fetch(&d->ncall[kind], 1u, __ATOMIC_RELAXED);
    return n <= 12u || !(n & (n - 1u));
}

static bool once(O2nMovieDec *d, uint32_t bit) {
    return !(__atomic_fetch_or(&d->once, bit, __ATOMIC_RELAXED) & bit);
}

static void deliver(O2nMovieDec *d, int32_t i) {
    if (i < 0 || i >= 4) return;
    void *live = NULL;
    if (d->evc && readable(&d->evc[i], sizeof(void *)))
        live = d->evc[i];
    void *p = live;
    if (!p || ((uintptr_t)p & 7u) || !readable(p, 8u))
        p = d->ev[i];
    if (p) {
        SDK_FN(FnSignal, signal_event)(p);
    } else if (live && once(d, 1u << (8 + i))) {
        O2N_ERR("movie: decoder %u: %s event not raised: the client's entry %p is not an event",
                dec_index(d), k_ev_name[i & 3], live);
    }
}

void o2n_movie_post(O2nMovieDec *d, int32_t ev, uint64_t due) {
    o2n_spin_lock(&g_dq_lk);
    const bool queued = o2n_mv_defer_add(&g_dq, d->key, ev, due);
    __atomic_add_fetch(&g_dq_seq, 1u, __ATOMIC_RELEASE);
    o2n_spin_unlock(&g_dq_lk);
    if (!queued && once(d, 1u << 12))
        O2N_ERR("movie: decoder %u: a %s event is dropped, the queue of deferred events is full",
                dec_index(d), k_ev_name[ev & 3]);
    svcSignalToAddress(&g_dq_seq, SignalType_Signal, 0, -1); /* the notifier looks again */
}

/* The decoder an event's key stands for, or NULL if that one is gone (its slot
   may have a new one) or stopped. */
static O2nMovieDec *event_owner(uint32_t key) {
    const uint32_t slot = (key & 0xFFu) - 1u;
    O2nMovieDec *d = slot < MV_MAX_DEC ? &g_o2n_movie.dec[slot] : NULL;
    return d && d->key == key && d->c.started ? d : NULL;
}

static void notifier_main(void *arg) {
    (void)arg;
    O2N_INFO("movie: event notifier running");
    for (;;) {
        const uint64_t now = o2n_movie_now();
        uint64_t next = 0;
        uint32_t key = 0;
        int32_t ev = 0;
        o2n_spin_lock(&g_dq_lk);
        if (o2n_mv_defer_next(&g_dq, now, &key, &ev, &next)) {
            O2nMovieDec *owner = event_owner(key);
            if (owner == NULL) {
                o2n_spin_unlock(&g_dq_lk);
                continue;
            }
            /* events_off waits until g_sig_dec is NULL again. */
            __atomic_store_n(&g_sig_dec, owner, __ATOMIC_RELEASE);
            o2n_spin_unlock(&g_dq_lk);
            deliver(owner, ev);
            __atomic_store_n(&g_sig_dec, NULL, __ATOMIC_RELEASE);
        } else {
            /* Read under the lock: an entry added from here on changes it, and
               the wait returns at once. */
            const uint32_t seen = g_dq_seq;
            o2n_spin_unlock(&g_dq_lk);
            const int64_t ns = next == 0u ? -1 : (int64_t)(next - now);
            svcWaitForAddress(&g_dq_seq, ArbitrationType_WaitIfEqual, (s32)seen, ns);
        }
    }
}

static bool notifier_up(void) {
    uint32_t zero = 0u;
    if (__atomic_compare_exchange_n(&g_nt_state, &zero, 1u, false,
                                    __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        uint32_t rc = SDK_FN(FnCreate, create_thread)(
            g_nt_thread, notifier_main, NULL, g_nt_stack, sizeof(g_nt_stack), NOTIFIER_PRIO);
        if (rc == 0u) {
            if (g_o2n_movie.sdk.set_thread_name)
                SDK_FN(FnSetName, set_thread_name)(g_nt_thread, "o2n.MovieEvents");
            SDK_FN(FnStart, start_thread)(g_nt_thread);
            O2N_INFO("movie: event notifier thread made (nn::os priority %d)", NOTIFIER_PRIO);
            __atomic_store_n(&g_nt_state, 2u, __ATOMIC_RELEASE);
        } else {
            O2N_ERR("movie: nn::os::CreateThread for the event notifier: 0x%x; movies cannot play", rc);
            __atomic_store_n(&g_nt_state, 3u, __ATOMIC_RELEASE);
        }
    }
    uint32_t st;
    while ((st = __atomic_load_n(&g_nt_state, __ATOMIC_ACQUIRE)) == 1u)
        svcSleepThread(100000ll);
    return st == 2u;
}

/* No event of d is raised once this returns. */
static void events_off(O2nMovieDec *d) {
    o2n_spin_lock(&g_dq_lk);
    const uint32_t key = d->key;
    /* The notifier reads started under g_dq_lk, all others under d->lk. */
    o2n_spin_lock(&d->lk);
    O2nMvCore *core = &d->c;
    core->started = false;
    o2n_spin_unlock(&d->lk);
    o2n_mv_defer_drop(&g_dq, key);
    o2n_spin_unlock(&g_dq_lk);
    while (__atomic_load_n(&g_sig_dec, __ATOMIC_ACQUIRE) == d)
        svcSleepThread(100000ll);
}

/* Those queued are not raised; new ones may come. */
static void events_drop(O2nMovieDec *d) {
    o2n_spin_lock(&g_dq_lk);
    o2n_mv_defer_drop(&g_dq, d->key); /* all of this decoder's */
    o2n_spin_unlock(&g_dq_lk);
}

void o2n_movie_wake_worker(void) {
    __atomic_add_fetch(&g_o2n_movie.work, 1u, __ATOMIC_RELEASE);
    svcSignalToAddress(&g_o2n_movie.work, SignalType_Signal, 0, -1);
}

/* Has the worker do req for d and waits for it, however long; one at a time. */
static void request(O2nMovieDec *d, uint32_t req) {
    uint32_t *word = &d->req; /* the worker makes it 0 and wakes us */
    o2n_spin_lock(&d->rq);
    __atomic_store_n(word, req, __ATOMIC_RELEASE);
    o2n_movie_wake_worker();
    for (uint32_t s = 1u; __atomic_load_n(word, __ATOMIC_ACQUIRE) != 0u; s++) {
        const Result rc = svcWaitForAddress(word, ArbitrationType_WaitIfEqual, (s32)req,
                                            1000000000ll);
        const bool late = R_FAILED(rc) && __atomic_load_n(word, __ATOMIC_ACQUIRE) != 0u;
        if (late && s <= 5u)
            O2N_ERR("movie: decoder %u: request %u waits for the worker since %u s", dec_index(d),
                    req, s);
    }
    o2n_spin_unlock(&d->rq);
}

/* The same, with what is queued before and what the worker still adds dropped. */
static void request_quiet(O2nMovieDec *d, uint32_t req) {
    events_drop(d);
    request(d, req);
    events_drop(d);
}

static void size_of(O2nMovieDec *d, int *w, int *h) {
    *w = d->w > 0 ? d->w : 1920;
    *h = d->h > 0 ? d->h : 1080;
}

static void set_format(O2nMovieDec *d, void *md) {
    int w, h;
    size_of(d, &w, &h);
    FnSetI32 si = SDK_FN(FnSetI32, md_set_i32);
    FnSetRect sr = SDK_FN(FnSetRect, md_set_rect);
    si(md, "width", w);
    si(md, "height", h);
    sr(md, "crop", 0, 0, w - 1, h - 1);
    si(md, "stride", w);
    si(md, "slice-height", h);
    si(md, "nv12-y-stride", w);
    si(md, "nv12-y-offset", 0);
    si(md, "nv12-uv-offset", w * h);
    si(md, "nv12-uv-stride", w);
    si(md, "nv12-width", w);
    si(md, "nv12-height", h);
    si(md, "nv12-colorspace", (d->bt709 ? 3 : 1) + (d->full ? 1 : 0));
}

static void hk_ctor(void **self, int type, int fmt, int mode, int prio) {
    static const char *const k_type[6] = { "?", "H.264", "VP8", "VP9", "AAC", "Vorbis" };
    self[0] = (void *)(uintptr_t)(g_o2n_movie.sdk.vtable + 0x10u);
    self[1] = NULL;

    bool ok_type = (type == MV_TYPE_VP8 || type == MV_TYPE_VP9);
    bool ok_fmt = (fmt == MV_FMT_NV12 || (fmt == MV_FMT_ABGR && mode == MV_MODE_TEX));
    if (!ok_type || !ok_fmt) {
        const char *tn = (type >= 0 && type < 6) ? k_type[type] : "?";
        O2N_ERR("movie: decoder %p: type %d (%s), output format %d, mode %d is not implemented (VP8 / VP9 to NV12, or to RGBA in texture mode, are); every method fails",
                (void *)self, type, tn, fmt, mode);
        return;
    }
    if (!__atomic_load_n(&g_o2n_movie.worker_up, __ATOMIC_ACQUIRE)) {
        O2N_ERR("movie: decoder %p: the decoder's worker did not start at boot; every method fails",
                (void *)self);
        return;
    }
    if (!notifier_up()) return;

    /* A free slot: no key, and its input buffers given back by the worker. */
    O2nMovieDec *d = NULL;
    for (uint32_t i = 0; i < MV_MAX_DEC && !d; i++) {
        O2nMovieDec *slot = &g_o2n_movie.dec[i];
        o2n_spin_lock(&slot->lk);
        if (slot->key == 0u && slot->in[0] == NULL) {
            memset((uint8_t *)slot + offsetof(O2nMovieDec, self), 0,
                   sizeof(*slot) - offsetof(O2nMovieDec, self));
            slot->gen = (slot->gen + 1u) & 0xFFFFFFu;
            slot->key = (slot->gen << 8) | (i + 1u);
            o2n_mv_init(&slot->c, MV_INCAP, O2N_MV_NOUT);
            d = slot;
        }
        o2n_spin_unlock(&slot->lk);
    }
    if (!d) {
        O2N_ERR("movie: decoder %p: all %u places for decoders are taken; every method fails",
                (void *)self, (unsigned)MV_MAX_DEC);
        return;
    }

    uint32_t have = 0;
    while (have < O2N_MV_NIN &&
           (d->in[have] = (uint8_t *)o2n_gpu_arena_alloc(0x1000u, MV_INCAP)) != NULL)
        have++;
    if (have < O2N_MV_NIN) {
        O2N_ERR("movie: decoder %p: no memory for its %u MiB of input buffers (the GPU arena needs lazy memory and room); every method fails",
                (void *)self, (unsigned)((O2N_MV_NIN * MV_INCAP) >> 20));
        o2n_spin_lock(&d->lk);
        for (uint32_t j = 0; j < have; j++) {
            o2n_gpu_arena_free(d->in[j]);
            d->in[j] = NULL;
        }
        d->key = 0u; /* the slot is free again */
        o2n_spin_unlock(&d->lk);
        return;
    }

    d->bt709 = true; /* until a key frame says otherwise */
    d->prio = prio;
    d->mode = mode;
    d->fmt = fmt;
    d->type = type;
    d->self = self;
    self[1] = d; /* dec_of finds it from here on */
    O2N_INFO("movie: decoder %u (%p) is %s to format %d (%s), mode %d (%s), priority %d",
             dec_index(d), (void *)self, k_type[type], fmt, fmt == MV_FMT_NV12 ? "NV12" : "RGBA",
             mode, mode == MV_MODE_TEX ? "native texture" : "CPU", prio);
}

static void hk_dtor(void **self) {
    O2nMovieDec *d = dec_of(self);
    if (!d) return;
    events_off(d);
    request(d, MV_REQ_FREE);
    uint64_t dn = d->dec_n ? d->dec_n : 1ull;
    uint64_t tn = d->tex_n ? d->tex_n : 1ull;
    uint64_t d_avg = d->dec_ns / dn;
    uint64_t c_avg = d->cvt_ns / dn;
    uint64_t r_avg = d->rgb_ns / tn;
    uint64_t u_avg = d->up_ns / tn;
    O2N_INFO("movie: decoder %u destroyed: %u packets in, %u pictures out, most held %d; libvpx %lu.%02lu ms a packet (longest %lu ms), to NV12 %lu.%02lu ms; texture frames %lu: to RGBA %lu.%02lu ms, upload %lu.%02lu ms (longest %lu ms)",
             dec_index(d), d->ncall[C_SEND], d->ncall[C_ACQ_OUT], d->c.held_max,
             (unsigned long)(d_avg / 1000000ull), (unsigned long)((d_avg / 10000ull) % 100ull),
             (unsigned long)(d->dec_max / 1000000ull),
             (unsigned long)(c_avg / 1000000ull), (unsigned long)((c_avg / 10000ull) % 100ull),
             (unsigned long)d->tex_n,
             (unsigned long)(r_avg / 1000000ull), (unsigned long)((r_avg / 10000ull) % 100ull),
             (unsigned long)(u_avg / 1000000ull), (unsigned long)((u_avg / 10000ull) % 100ull),
             (unsigned long)(d->up_max / 1000000ull));
    o2n_spin_lock(&d->lk);
    for (uint32_t k = 0; k < O2N_MV_NIN; k++) d->in[k] = NULL;
    d->key = 0u;
    o2n_spin_unlock(&d->lk);
    self[1] = NULL;
}

static uint32_t hk_configure(void **self, void *md) {
    O2nMovieDec *d = dec_of(self);
    if (!d) return O2N_MV_NO_IMPL;
    int w = 0, h = 0;
    if (md) {
        SDK_FN(FnFindI32, md_find_i32)(md, "width", &w);
        SDK_FN(FnFindI32, md_find_i32)(md, "height", &h);
    }
    const bool given = w > 0 && h > 0;
    o2n_spin_lock(&d->lk);
    if (given && !d->fmt_sent) { /* the client knows the size after that */
        d->h = h;
        d->w = w;
    }
    o2n_spin_unlock(&d->lk);
    if (trace(d, C_CONFIGURE))
        O2N_INFO("movie: decoder %u: Configure: width %d height %d", dec_index(d), w, h);
    return 0u;
}

static uint32_t hk_register_events(void **self, void **ev) {
    O2nMovieDec *d = dec_of(self);
    if (!d) return O2N_MV_NO_IMPL;
    bool ok = ev && readable(ev, 4u * sizeof(void *));
    int late = 0;
    for (int i = 0; i < 4; i++) {
        void *p = ok ? ev[i] : NULL;
        if (p && !((uintptr_t)p & 7u) && readable(p, 8u)) {
            d->ev[i] = p;
        } else {
            d->ev[i] = NULL;
            late++;
        }
    }
    d->evc = ok ? ev : NULL;
    if (trace(d, C_EVENTS))
        O2N_INFO("movie: decoder %u: RegisterClientEvents %p: %p %p %p %p%s",
                 dec_index(d), (void *)ev, d->ev[0], d->ev[1], d->ev[2], d->ev[3],
                 late ? " (some are not events yet; the table is looked at again whenever one is raised)" : "");
    return 0u;
}

static uint32_t hk_start(void **self) {
    O2nMovieDec *d = dec_of(self);
    if (!d) return 0x2002u;
    o2n_spin_lock(&d->lk);
    o2n_mv_start(&d->c); /* buffers can be taken from here on */
    o2n_spin_unlock(&d->lk);
    if (trace(d, C_START)) O2N_INFO("movie: decoder %u: Start", dec_index(d));
    o2n_movie_post(d, O2N_MV_EV_INPUT, o2n_movie_now() + DEFER_INPUT_NS);
    return 0u;
}

static uint32_t hk_stop(void **self) {
    O2nMovieDec *d = dec_of(self);
    if (!d) return 0x2003u;
    if (trace(d, C_STOP)) O2N_INFO("movie: decoder %u: Stop", dec_index(d));
    events_off(d);
    request(d, MV_REQ_CLOSE); /* the worker closes libvpx's decoder */
    events_drop(d);
    return 0u;
}

static uint32_t hk_reset(void **self) {
    O2nMovieDec *d = dec_of(self);
    if (!d) return O2N_MV_NO_IMPL;
    if (trace(d, C_RESET)) O2N_INFO("movie: decoder %u: Reset", dec_index(d));
    request_quiet(d, MV_REQ_CLOSE);
    o2n_spin_lock(&d->lk);
    d->fmt_sent = false; /* the next picture's size is told anew */
    o2n_spin_unlock(&d->lk);
    return 0u;
}

static uint32_t hk_flush(void **self) {
    O2nMovieDec *d = dec_of(self);
    if (!d) return O2N_MV_NO_IMPL;
    if (trace(d, C_FLUSH)) O2N_INFO("movie: decoder %u: Flush", dec_index(d));
    request_quiet(d, MV_REQ_FLUSH);
    return 0u;
}

static uint32_t hk_acquire_input(void **self, int32_t *idx, int32_t *left) {
    O2nMovieDec *d = dec_of(self);
    if (!d) return O2N_MV_NO_IMPL;
    if (!idx || !left) return O2N_MV_BAD_ARG;
    uint64_t wake = 0; /* when to tell the client to try again, if none is free */
    o2n_spin_lock(&d->lk);
    const uint32_t r = o2n_mv_acquire_input(&d->c, o2n_movie_now(), idx, left, &wake);
    o2n_spin_unlock(&d->lk);
    if (wake) o2n_movie_post(d, O2N_MV_EV_INPUT, wake);
    if (trace(d, C_ACQ_IN))
        O2N_INFO("movie: decoder %u: AcquireInputBufferIndex -> 0x%x, index %d, %d left",
                 dec_index(d), r, *idx, *left);
    return r;
}

static uint32_t hk_get_input(void **self, int32_t i, void *buf) {
    O2nMovieDec *d = dec_of(self);
    if (!d) return O2N_MV_NO_IMPL;
    if (!buf || i < 0 || i >= O2N_MV_NIN) return O2N_MV_BAD_ARG;
    SDK_FN(FnSetData, buf_set_data)(buf, d->in[i], MV_INCAP);
    SDK_FN(FnSetRange, buf_set_range)(buf, 0, (int)MV_INCAP);
    return 0u;
}

static uint32_t hk_send_input(void **self, int32_t i, int32_t off, int32_t size,
                              int64_t pts, uint32_t flags) {
    O2nMovieDec *d = dec_of(self);
    if (!d) return O2N_MV_NO_IMPL;
    uint32_t what = 0; /* O2N_MV_SENT_* */
    bool first = false, sized = false;
    o2n_spin_lock(&d->lk);
    bool in_range = (i >= 0 && i < O2N_MV_NIN && off >= 0 && size > 0 &&
                     (uint64_t)(uint32_t)off + (uint32_t)size <= MV_INCAP);
    if (!d->w && in_range) {
        int kw = 0, kh = 0;
        bool ok = (d->type == MV_TYPE_VP9)
                  ? o2n_vp9_frame_size(d->in[i] + off, (size_t)size, &kw, &kh)
                  : o2n_vp8_frame_size(d->in[i] + off, (size_t)size, &kw, &kh);
        if (ok && kw > 0 && kh > 0) {
            d->w = kw;
            d->h = kh;
            sized = true;
        }
    }
    uint32_t r = o2n_mv_send(&d->c, i, off, size, pts, flags, &what);
    if (r == 0u && (what & O2N_MV_SENT_QUEUED) && !d->fmt_sent) {
        d->fmt_sent = true;
        first = true;
        if (!d->w) { d->w = 1920; d->h = 1080; }
    }
    int w = d->w, h = d->h, queued = d->c.npend;
    o2n_spin_unlock(&d->lk);

    if (sized) O2N_INFO("movie: decoder %u: key frame %d x %d", dec_index(d), w, h);
    if (r && once(d, 1u << 0))
        O2N_ERR("movie: decoder %u: SendInputBufferForDecode(index %d, offset %d, length %d) refused (0x%x; first case)",
                dec_index(d), i, off, size, r);
    if (trace(d, C_SEND))
        O2N_INFO("movie: decoder %u: SendInputBufferForDecode index %d offset %d length %d time %ld us flags 0x%x -> 0x%x (%d queued)",
                 dec_index(d), i, off, size, (long)pts, flags, r, queued);
    if (first) { /* the client asks for the format, then takes pictures */
        O2N_INFO("movie: decoder %u: format changed, output %d x %d", dec_index(d), w, h);
        deliver(d, O2N_MV_EV_FORMAT);
    }
    if (what & O2N_MV_SENT_QUEUED) o2n_movie_wake_worker();
    return r;
}

static uint32_t hk_acquire_output(void **self, int32_t *idx, int64_t *pts,
                                  uint32_t *flags, int32_t *left) {
    O2nMovieDec *d = dec_of(self);
    if (!d) return O2N_MV_NO_IMPL;
    if (!idx || !pts || !flags || !left) return O2N_MV_BAD_ARG;
    bool next = false; /* another picture is ready */
    o2n_spin_lock(&d->lk);
    const uint32_t r = o2n_mv_acquire_output(&d->c, idx, pts, flags, left, &next);
    o2n_spin_unlock(&d->lk);
    if (r != 0u) return r;
    uint64_t now = o2n_movie_now();
    if (next) o2n_movie_post(d, O2N_MV_EV_OUTPUT, now + DEFER_INPUT_NS);
    if (trace(d, C_ACQ_OUT))
        O2N_INFO("movie: decoder %u: AcquireOutputBufferIndex -> index %d time %ld us flags 0x%x, %d left",
                 dec_index(d), *idx, (long)*pts, *flags, *left);
    if (d->pace_n == 0u) {
        d->pace_pts0 = *pts;
        d->pace_t0 = now;
    }
    d->pace_n++;
    if (d->pace_n > PACE_PICS) {
        uint64_t ms = (now - d->pace_t0) / 1000000ull;
        uint64_t pps = ms ? (PACE_PICS * 1000ull / ms) : 0ull;
        O2N_INFO("movie: decoder %u: %u pictures in %lu ms (%lu per second), stream %ld ms",
                 dec_index(d), PACE_PICS, (unsigned long)ms, (unsigned long)pps,
                 (long)((*pts - d->pace_pts0) / 1000));
        d->pace_n = 0u;
    }
    d->pics++;
    return 0u;
}

static uint32_t hk_output_format(void **self, void *md) {
    O2nMovieDec *d = dec_of(self);
    if (!d) return O2N_MV_NO_IMPL;
    if (!md) return O2N_MV_BAD_ARG;
    set_format(d, md);
    if (trace(d, C_OUT_FMT)) O2N_INFO("movie: decoder %u: GetOutputFormat", dec_index(d));
    return 0u;
}

static uint32_t hk_buffer_format(void **self, int32_t i, void *md) {
    O2nMovieDec *d = dec_of(self);
    if (!d) return O2N_MV_NO_IMPL;
    if (!md) return O2N_MV_BAD_ARG;
    set_format(d, md);
    if (trace(d, C_BUF_FMT))
        O2N_INFO("movie: decoder %u: GetOutputBufferFormat index %d", dec_index(d), i);
    return 0u;
}

static uint32_t hk_output_size(void **self, int32_t *size, int32_t *mode) {
    O2nMovieDec *d = dec_of(self);
    if (!d) return O2N_MV_NO_IMPL;
    if (!size || !mode) return O2N_MV_BAD_ARG;
    int w, h;
    size_of(d, &w, &h);
    *size = (int32_t)o2n_nv12_size(w, h);
    *mode = d->mode;
    if (trace(d, C_OUT_SIZE))
        O2N_INFO("movie: decoder %u: GetOutputBufferSize -> %d (%d x %d)",
                 dec_index(d), *size, w, h);
    return 0u;
}

static uint32_t out_texture(O2nMovieDec *d, int32_t i, void *buf) {
    void *p = SDK_FN(FnData, buf_data)(buf);
    size_t cap = SDK_FN(FnCap, buf_capacity)(buf);
    int tw = 0, th = 0;
    uint32_t f = 0;
    if (!p || cap < 8u || !readable(p, 0x80u) || !o2n_nvn_movie_texture(p, &tw, &th, &f)) {
        if (once(d, 1u << 1))
            O2N_ERR("movie: decoder %u: texture-mode buffer %p (%lu bytes) is not a texture the runtime made",
                    dec_index(d), p, (unsigned long)cap);
        return O2N_MV_BAD_ARG;
    }
    bool bgr = (f >= 0x99u && f <= 0x9Cu);
    bool rgb = (f == 0x25u || f == 0x37u || f == 0x38u || f == 0x6Du || bgr);
    if (!rgb && once(d, 1u << 2))
        O2N_ERR("movie: decoder %u: client texture format 0x%x is not RGBA8 / RGBX8 / BGRA8 / BGRX8; written as RGBA bytes",
                dec_index(d), f);

    int w, h;
    size_of(d, &w, &h);
    int ow = w < tw ? w : tw;
    int oh = h < th ? h : th;
    size_t need = o2n_nv12_size(w, h);
    bool pic = d->c.out[i].pic && d->frm[i] && d->frm_cap[i] >= need;
    uint64_t r_us = 0, u_us = 0;

    if (pic && ow > 0 && oh > 0) {
        uint32_t rbytes = (uint32_t)ow * (uint32_t)oh * 4u;
        if (d->rgba_cap < rbytes) {
            if (d->rgba) o2n_gpu_arena_free(d->rgba);
            d->rgba = (uint8_t *)o2n_gpu_arena_alloc(0x1000u, rbytes);
            d->rgba_cap = d->rgba ? rbytes : 0u;
        }
        if (!d->rgba) {
            if (once(d, 1u << 3))
                O2N_ERR("movie: decoder %u: no memory for a %d x %d RGBA picture",
                        dec_index(d), ow, oh);
            return O2N_MV_BAD_ARG;
        }
        uint64_t t0 = o2n_movie_now();
        o2n_nv12_to_rgba(d->frm[i], w, h, d->rgba, ow, oh,
                         d->bt709 ? O2N_YUV_BT709 : O2N_YUV_BT601, d->full, bgr);
        uint64_t t1 = o2n_movie_now();
        uint32_t rc = o2n_nvn_movie_write(p, d->rgba, ow, oh);
        uint64_t t2 = o2n_movie_now();
        d->tex_n++;
        d->rgb_ns += (t1 - t0);
        d->up_ns += (t2 - t1);
        if (t2 - t1 > d->up_max) d->up_max = (t2 - t1);
        r_us = (t1 - t0) / 1000ull;
        u_us = (t2 - t1) / 1000ull;
        if (rc && once(d, 1u << 4))
            O2N_ERR("movie: decoder %u: writing the frame into texture %p: 0x%x",
                    dec_index(d), p, rc);
    }

    if (g_o2n_movie.sdk.buf_nvn_sync) {
        void *sync = SDK_FN(FnSync, buf_nvn_sync)(buf);
        if (sync && o2n_nvn_movie_signal(sync) != 0u && once(d, 1u << 5))
            O2N_ERR("movie: decoder %u: the runtime does not know the sync %p of the output buffer; the client may wait for it",
                    dec_index(d), sync);
    }
    if (trace(d, C_GET_OUT))
        O2N_INFO("movie: decoder %u: GetOutputBuffer index %d -> texture %p (%d x %d, format 0x%x)%s, to RGBA %lu us, upload %lu us",
                 dec_index(d), i, p, tw, th, f,
                 pic ? "" : " (nothing was decoded for it, and nothing written)",
                 (unsigned long)r_us, (unsigned long)u_us);
    o2n_spin_lock(&d->lk);
    int n = o2n_mv_rendered(&d->c, i);
    int pend = o2n_mv_pending(&d->c);
    o2n_spin_unlock(&d->lk);
    if (n && pend) o2n_movie_wake_worker();
    return 0u;
}

static uint32_t hk_get_output(void **self, int32_t i, void *buf) {
    O2nMovieDec *d = dec_of(self);
    if (!d) return O2N_MV_NO_IMPL;
    if (!buf || i < 0 || i >= d->c.nout) return O2N_MV_BAD_ARG;
    if (d->mode == MV_MODE_TEX) return out_texture(d, i, buf);

    SDK_FN(FnSetRange, buf_set_range)(buf, 0, 0);
    void *p = SDK_FN(FnData, buf_data)(buf);
    size_t cap = SDK_FN(FnCap, buf_capacity)(buf);
    int w, h;
    size_of(d, &w, &h);
    size_t need = o2n_nv12_size(w, h);
    if (!p || cap < need) {
        if (once(d, 1u << 6))
            O2N_ERR("movie: decoder %u: a frame needs %lu bytes, the client's output buffer has %lu",
                    dec_index(d), (unsigned long)need, (unsigned long)cap);
        return O2N_MV_BAD_ARG;
    }
    const bool pic = d->c.out[i].pic && d->frm[i] && need <= d->frm_cap[i];
    if (pic) {
        memcpy(p, d->frm[i], need); /* o2n_nv12_size's layout, as the worker wrote it */
    } else {
        size_t ys = (size_t)w * (size_t)h;
        memset(p, 16, ys);
        memset((uint8_t *)p + ys, 128, need - ys);
    }
    SDK_FN(FnSetRange, buf_set_range)(buf, 0, (int)need);
    if (trace(d, C_GET_OUT))
        O2N_INFO("movie: decoder %u: GetOutputBuffer index %d -> %lu bytes%s",
                 dec_index(d), i, (unsigned long)need, pic ? "" : " (black frame)");
    return 0u;
}

static uint32_t hk_get_output_fmt(void **self, int32_t i, void *buf, void *md) {
    O2nMovieDec *d = dec_of(self);
    if (!d) return O2N_MV_NO_IMPL;
    if (md) set_format(d, md);
    return hk_get_output(self, i, buf);
}

static uint32_t hk_release_output(void **self, int32_t i) {
    O2nMovieDec *d = dec_of(self);
    if (!d) return O2N_MV_NO_IMPL;
    if (i < 0 || i >= d->c.nout) return O2N_MV_BAD_ARG;
    o2n_spin_lock(&d->lk);
    bool held = o2n_mv_release(&d->c, i);
    int pend = o2n_mv_pending(&d->c);
    o2n_spin_unlock(&d->lk);
    if (trace(d, C_RELEASE))
        O2N_INFO("movie: decoder %u: ReleaseOutputBufferIndex %d%s",
                 dec_index(d), i, held ? "" : " (not held: nothing to release)");
    if (held && pend) o2n_movie_wake_worker();
    return 0u;
}

static uint32_t hk_last_error(void **self) {
    (void)self;
    return 0u;
}

void o2n_movie_set_sdk(const O2nMovieSdk *sdk) {
    g_o2n_movie.sdk = *sdk;
}

const O2nHookDef g_o2n_movie_hooks[] = {
    { "_ZN5movie7DecoderC2ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi", (uint64_t)(uintptr_t)hk_ctor },
    { "_ZN5movie7DecoderD2Ev", (uint64_t)(uintptr_t)hk_dtor },
    { "_ZN5movie7Decoder9ConfigureEPNS_9MediaDataE", (uint64_t)(uintptr_t)hk_configure },
    { "_ZN5movie7Decoder20RegisterClientEventsEPNS_13DecoderEventsE", (uint64_t)(uintptr_t)hk_register_events },
    { "_ZN5movie7Decoder5StartEv", (uint64_t)(uintptr_t)hk_start },
    { "_ZN5movie7Decoder4StopEv", (uint64_t)(uintptr_t)hk_stop },
    { "_ZN5movie7Decoder5ResetEv", (uint64_t)(uintptr_t)hk_reset },
    { "_ZN5movie7Decoder5FlushEv", (uint64_t)(uintptr_t)hk_flush },
    { "_ZN5movie7Decoder23AcquireInputBufferIndexEPiS1_", (uint64_t)(uintptr_t)hk_acquire_input },
    { "_ZN5movie7Decoder14GetInputBufferEiPNS_6BufferE", (uint64_t)(uintptr_t)hk_get_input },
    { "_ZN5movie7Decoder24SendInputBufferForDecodeEiiilj", (uint64_t)(uintptr_t)hk_send_input },
    { "_ZN5movie7Decoder24AcquireOutputBufferIndexEPiPlPjS1_", (uint64_t)(uintptr_t)hk_acquire_output },
    { "_ZN5movie7Decoder15GetOutputFormatEPNS_9MediaDataE", (uint64_t)(uintptr_t)hk_output_format },
    { "_ZN5movie7Decoder21GetOutputBufferFormatEiPNS_9MediaDataE", (uint64_t)(uintptr_t)hk_buffer_format },
    { "_ZN5movie7Decoder19GetOutputBufferSizeEPiS1_", (uint64_t)(uintptr_t)hk_output_size },
    { "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferE", (uint64_t)(uintptr_t)hk_get_output },
    { "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferEPNS_9MediaDataE", (uint64_t)(uintptr_t)hk_get_output_fmt },
    { "_ZN5movie7Decoder24ReleaseOutputBufferIndexEi", (uint64_t)(uintptr_t)hk_release_output },
    { "_ZN5movie7Decoder12GetLastErrorEv", (uint64_t)(uintptr_t)hk_last_error },
};
const uint32_t g_o2n_movie_hook_count = O2N_ARRAY_SIZE(g_o2n_movie_hooks);

const O2nMovieSym g_o2n_movie_syms[] = {
    { "_ZTVN5movie7DecoderE", offsetof(O2nMovieSdk, vtable), true, false },
    { "_ZN2nn2os11SignalEventEPNS0_9EventTypeE", offsetof(O2nMovieSdk, signal_event), false, false },
    { "_ZN2nn2os12CreateThreadEPNS0_10ThreadTypeEPFvPvES3_S3_mi", offsetof(O2nMovieSdk, create_thread), false, false },
    { "_ZN2nn2os11StartThreadEPNS0_10ThreadTypeE", offsetof(O2nMovieSdk, start_thread), false, false },
    { "_ZN2nn2os13SetThreadNameEPNS0_10ThreadTypeEPKc", offsetof(O2nMovieSdk, set_thread_name), false, true },
    { "_ZN5movie6Buffer18SetDataAndCapacityEPvm", offsetof(O2nMovieSdk, buf_set_data), false, false },
    { "_ZN5movie6Buffer8SetRangeEii", offsetof(O2nMovieSdk, buf_set_range), false, false },
    { "_ZNK5movie6Buffer4DataEv", offsetof(O2nMovieSdk, buf_data), false, false },
    { "_ZNK5movie6Buffer8CapacityEv", offsetof(O2nMovieSdk, buf_capacity), false, false },
    { "_ZNK5movie6Buffer10GetNvnSyncEv", offsetof(O2nMovieSdk, buf_nvn_sync), false, true },
    { "_ZN5movie9MediaData8SetInt32EPKci", offsetof(O2nMovieSdk, md_set_i32), false, false },
    { "_ZN5movie9MediaData7SetRectEPKciiii", offsetof(O2nMovieSdk, md_set_rect), false, false },
    { "_ZNK5movie9MediaData9FindInt32EPKcPi", offsetof(O2nMovieSdk, md_find_i32), false, false },
};
const uint32_t g_o2n_movie_sym_count = O2N_ARRAY_SIZE(g_o2n_movie_syms);
