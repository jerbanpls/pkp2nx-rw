/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The methods of the game's movie decoder object, each replaced by one here
   (g_o2n_movie_hooks). The game's threads call them; they only do the
   bookkeeping (movie_core.h) and hand pictures over. The decoding is the
   worker's (movie_vpx.c), and events that are due later are raised by a thread
   of their own, the notifier. */

#include <stddef.h>
#include <string.h>
#include <switch/arm/counter.h>
#include <switch/kernel/svc.h>
#include <switch/result.h>
#include <switch/types.h>

#include "movie_priv.h"
#include "o2n/arena.h"
#include "o2n/commit.h"
#include "o2n/gate.h"
#include "o2n/gfx.h"
#include "o2n/util.h"
#include "o2n/yuv.h"

#define FN(f) ((uint64_t)(uintptr_t)(f))

#define EVENTS         4
#define EVENT_BYTES    8u       /* of an event object, the least that is looked at */
#define RETRY_NS       2000000u /* until the client is told to ask again */
#define NOTIFIER_PRIO  10
#define PACE_PICS      300u     /* pictures between two lines about their pace */

/* Results only Start and Stop give, for an object that is not ours. */
#define RC_START 0x2002u
#define RC_STOP  0x2003u

/* The calls that are logged, and counted in O2nMovieDec.ncall. */
enum {
    CALL_CONFIGURE,
    CALL_EVENTS,
    CALL_START,
    CALL_STOP,
    CALL_RESET,
    CALL_FLUSH,
    CALL_INPUT_INDEX,
    CALL_SEND,
    CALL_OUTPUT_INDEX,
    CALL_FORMAT,
    CALL_FORMAT_OF,
    CALL_SIZE,
    CALL_OUTPUT,
    CALL_RELEASE
};

O2nMovieState g_o2n_movie;

/* --- small things ---------------------------------------------------------- */

uint64_t o2n_movie_now(void) {
    return armTicksToNs(armGetSystemTick());
}

static void wake_all(uint32_t *word) {
    svcSignalToAddress(word, SignalType_Signal, 0, -1);
}

/* The worker is told that there is something to do. */
static void wake_worker(void) {
    __atomic_add_fetch(&g_o2n_movie.work, 1u, __ATOMIC_RELEASE);
    wake_all(&g_o2n_movie.work);
}

bool o2n_movie_room(uint8_t **at, uint32_t *cap, size_t need) {
    if (*cap < need) {
        if (*at) o2n_gpu_arena_free(*at);
        *at = (uint8_t *)o2n_gpu_arena_alloc(0x1000u, need);
        *cap = *at ? (uint32_t)need : 0u;
    }
    return *at != NULL;
}

/* Counts a call. True for the first 12, then for the powers of two. */
static bool call_shown(O2nMovieDec *d, unsigned call) {
    const uint32_t n = __atomic_add_fetch(&d->ncall[call], 1u, __ATOMIC_RELAXED);
    return n <= 12u || (n & (n - 1u)) == 0u;
}

#define TRACE(d, call, ...) do { if (call_shown(d, call)) MV_INFO(d, __VA_ARGS__); } while (0)

/* Lazy memory counts as readable: a touch maps it. */
static bool readable(const void *p, size_t n) {
    const uint64_t first = FN(p), last = first + n - 1u;
    if (!p) return false;
    return (o2n_commit_inside(&g_o2n_commit, first) && o2n_commit_inside(&g_o2n_commit, last)) ||
           o2n_gate_readable(first, n);
}

/* The decoder of a client's object, whose second word points at it. NULL: not
   one of ours, as the constructor refused it or it is destroyed. */
static O2nMovieDec *dec_of(void **self) {
    O2nMovieDec *const d = self ? (O2nMovieDec *)self[1] : NULL;
    const bool ours = d >= g_o2n_movie.dec && d < g_o2n_movie.dec + MV_MAX_DEC;
    return ours && d->key ? d : NULL;
}

/* --- the SDK's functions --------------------------------------------------- */

#define SDK(name, result, ...) ((result (*)(__VA_ARGS__))(uintptr_t)g_o2n_movie.sdk.name)

/* A buffer object of the client. */
typedef struct {
    uint8_t *at;
    size_t size;
} Memory;

static Memory buffer_memory(const void *buf) {
    Memory m;
    m.at = SDK(buf_data, void *, const void *)(buf);
    m.size = SDK(buf_capacity, size_t, const void *)(buf);
    return m;
}

/* Says that its first len bytes are in use. */
static void buffer_used(void *buf, size_t len) {
    SDK(buf_set_range, void, void *, int, int)(buf, 0, (int)len);
}

/* Numbers of a metadata object. */
typedef struct {
    const char *key;
    int value;
} MdNumber;

static void md_put(void *md, const MdNumber *list, size_t n) {
    for (const MdNumber *e = list; e < list + n; e++)
        SDK(md_set_i32, void, void *, const char *, int)(md, e->key, e->value);
}

/* 0 if it is not there. */
static int md_get(const void *md, const char *key) {
    int value = 0;
    SDK(md_find_i32, bool, const void *, const char *, int *)(md, key, &value);
    return value;
}

/* What the client's pictures look like: NV12, both planes without gaps. */
static void md_describe(const O2nMovieDec *d, void *md) {
    const MvSize s = mv_size(d);
    const int matrix = d->bt709 ? 3 : 1; /* and 1 more for the full range */
    const MdNumber picture[] = {{"width", s.w}, {"height", s.h}};
    const MdNumber planes[] = {
        {"stride", s.w}, {"slice-height", s.h},
        {"nv12-y-stride", s.w}, {"nv12-y-offset", 0},
        {"nv12-uv-offset", s.w * s.h}, {"nv12-uv-stride", s.w},
        {"nv12-width", s.w}, {"nv12-height", s.h},
        {"nv12-colorspace", d->full ? matrix + 1 : matrix},
    };
    md_put(md, picture, O2N_ARRAY_SIZE(picture));
    SDK(md_set_rect, void, void *, const char *, int, int, int, int)(md, "crop", 0, 0, s.w - 1,
                                                                     s.h - 1);
    md_put(md, planes, O2N_ARRAY_SIZE(planes));
}

/* --- events ---------------------------------------------------------------- */

/* Events due later. g_later_lk: for the queue and the number, which each new
   entry changes and the notifier sleeps on. g_raising: whose event the
   notifier raises right now, without the lock. */
static O2nSpin g_later_lk = O2N_SPIN_INIT;
static O2nMvDefer g_later;
static uint32_t g_later_seq;
static O2nMovieDec *g_raising;

enum { NOTIFIER_NONE, NOTIFIER_STARTS, NOTIFIER_UP, NOTIFIER_FAILED };
static uint32_t g_notifier;
static _Alignas(16) uint8_t g_notifier_thread[0x400]; /* an nn::os::ThreadType */
static _Alignas(0x1000) uint8_t g_notifier_stack[0x10000];

static const char *event_name(int32_t ev) {
    static const char *const names[EVENTS] = {
        [O2N_MV_EV_INPUT] = "input", [O2N_MV_EV_OUTPUT] = "output",
        [O2N_MV_EV_FORMAT] = "format", [O2N_MV_EV_ERROR] = "error"};
    return names[ev & (EVENTS - 1)];
}

static bool is_event(const void *p) {
    return p && ((uintptr_t)p & 7u) == 0u && readable(p, EVENT_BYTES);
}

/* Raises one of the client's events: as its list has it now, else as it was
   when the client gave us the list. */
static void event_raise(O2nMovieDec *d, int32_t ev) {
    if (ev < 0 || ev >= EVENTS) return;
    const bool list = d->evc && readable(&d->evc[ev], sizeof(d->evc[ev]));
    void *const listed = list ? d->evc[ev] : NULL;
    void *const event = is_event(listed) ? listed : d->ev[ev];
    if (event)
        SDK(signal_event, void, void *)(event);
    else if (listed && mv_first(d, MV_TOLD_NO_EVENT + (unsigned)ev))
        MV_ERR(d, "%s event not raised: the client's entry %p is not an event", event_name(ev),
               listed);
}

void o2n_movie_post(O2nMovieDec *d, int32_t ev, uint64_t due) {
    o2n_spin_lock(&g_later_lk);
    const bool fits = o2n_mv_defer_add(&g_later, d->key, ev, due);
    __atomic_add_fetch(&g_later_seq, 1u, __ATOMIC_RELEASE);
    o2n_spin_unlock(&g_later_lk);
    if (!fits && mv_first(d, MV_TOLD_QUEUE_FULL))
        MV_ERR(d, "a %s event is dropped, the queue of deferred events is full", event_name(ev));
    wake_all(&g_later_seq);
}

/* The decoder an event's key stands for, or NULL if that one is gone (its slot
   may have a new one) or stopped. */
static O2nMovieDec *event_owner(uint32_t key) {
    const uint32_t slot = (key & 0xFFu) - 1u;
    O2nMovieDec *d = slot < MV_MAX_DEC ? &g_o2n_movie.dec[slot] : NULL;
    return d && d->key == key && d->c.started ? d : NULL;
}

/* What the notifier does next. */
typedef struct {
    O2nMovieDec *to; /* raise ev of this one, */
    int32_t ev;
    int64_t sleep;   /* or sleep that long (-1: with no limit) while the queue's */
    uint32_t seq;    /* number is this; 0: look again at once */
} Next;

static Next event_next(void) {
    Next n = {.to = NULL};
    uint32_t key;
    uint64_t due;
    const uint64_t now = o2n_movie_now();
    o2n_spin_lock(&g_later_lk);
    if (o2n_mv_defer_next(&g_later, now, &key, &n.ev, &due)) {
        n.to = event_owner(key);
        if (n.to) /* events_drop waits for this one */
            __atomic_store_n(&g_raising, n.to, __ATOMIC_RELEASE);
    } else {
        /* The number is read under the lock: an entry added from here on
           changes it, and the wait returns at once. */
        n.seq = g_later_seq;
        n.sleep = due ? (int64_t)(due - now) : -1;
    }
    o2n_spin_unlock(&g_later_lk);
    return n;
}

static void notifier_main(void *arg) {
    (void)arg;
    O2N_INFO("movie: event notifier running");
    while (true) {
        const Next n = event_next();
        if (n.to) {
            event_raise(n.to, n.ev);
            __atomic_store_n(&g_raising, NULL, __ATOMIC_RELEASE);
        } else if (n.sleep) {
            svcWaitForAddress(&g_later_seq, ArbitrationType_WaitIfEqual, (s32)n.seq, n.sleep);
        }
    }
}

/* One of the SDK's threads, as it calls the SDK. */
static bool notifier_make(void) {
    const uint32_t rc = SDK(create_thread, uint32_t, void *, void (*)(void *), void *, void *,
                            size_t, int)(g_notifier_thread, notifier_main, NULL, g_notifier_stack,
                                         sizeof(g_notifier_stack), NOTIFIER_PRIO);
    if (rc) {
        O2N_ERR("movie: nn::os::CreateThread for the event notifier: 0x%x; movies cannot play",
                rc);
        return false;
    }
    if (g_o2n_movie.sdk.set_thread_name)
        SDK(set_thread_name, void, void *, const char *)(g_notifier_thread, "o2n.MovieEvents");
    SDK(start_thread, void, void *)(g_notifier_thread);
    O2N_INFO("movie: event notifier thread made (nn::os priority %d)", NOTIFIER_PRIO);
    return true;
}

/* The first decoder makes the notifier; others wait until that is decided. */
static bool notifier_ready(void) {
    uint32_t now = NOTIFIER_NONE;
    if (__atomic_compare_exchange_n(&g_notifier, &now, NOTIFIER_STARTS, false, __ATOMIC_ACQ_REL,
                                    __ATOMIC_ACQUIRE)) {
        const uint32_t made = notifier_make() ? NOTIFIER_UP : NOTIFIER_FAILED;
        __atomic_store_n(&g_notifier, made, __ATOMIC_RELEASE);
    }
    while ((now = __atomic_load_n(&g_notifier, __ATOMIC_ACQUIRE)) == NOTIFIER_STARTS)
        svcSleepThread(100000);
    return now == NOTIFIER_UP;
}

/* Drops the events queued for d. stops: it is stopped with that, and none of
   them is raised any more once this returns. */
static void events_drop(O2nMovieDec *d, bool stops) {
    o2n_spin_lock(&g_later_lk);
    if (stops) {
        /* The notifier reads it under the queue's lock, all others under the
           decoder's. */
        o2n_spin_lock(&d->lk);
        d->c.started = false;
        o2n_spin_unlock(&d->lk);
    }
    o2n_mv_defer_drop(&g_later, d->key);
    o2n_spin_unlock(&g_later_lk);
    while (stops && __atomic_load_n(&g_raising, __ATOMIC_ACQUIRE) == d) /* the last one */
        svcSleepThread(100000);
}

/* --- requests to the worker ------------------------------------------------ */

/* Has the worker do req for d and waits for it, however long; one at a time.
   The worker makes the word 0 again and wakes us. */
static void request(O2nMovieDec *d, uint32_t req) {
    o2n_spin_lock(&d->rq);
    __atomic_store_n(&d->req, req, __ATOMIC_RELEASE);
    wake_worker();
    uint32_t turns = 0;
    while (__atomic_load_n(&d->req, __ATOMIC_ACQUIRE) != MV_REQ_NONE) {
        turns++;
        if (R_SUCCEEDED(svcWaitForAddress(&d->req, ArbitrationType_WaitIfEqual, (s32)req,
                                          1000000000)))
            continue;
        /* A second went by, or it was done before the wait began. */
        if (__atomic_load_n(&d->req, __ATOMIC_ACQUIRE) != MV_REQ_NONE && turns <= 5u)
            MV_ERR(d, "request %u waits for the worker since %u s", req, turns);
    }
    o2n_spin_unlock(&d->rq);
}

/* --- making and destroying ------------------------------------------------- */

static const char *type_name(int type) {
    static const char *const names[] = {"?", "H.264", "VP8", "VP9", "AAC", "Vorbis"};
    return type >= 0 && type < (int)O2N_ARRAY_SIZE(names) ? names[type] : "?";
}

static bool playable(int type, int fmt, int mode) {
    if (type != MV_TYPE_VP8 && type != MV_TYPE_VP9) return false;
    return fmt == MV_FMT_NV12 || (fmt == MV_FMT_ABGR && mode == MV_MODE_TEX);
}

/* Slot i, ready for a new decoder, if it is free: it has no key, and the worker
   has given its input buffers back. */
static O2nMovieDec *slot_take(uint32_t i, int type, int mode) {
    O2nMovieDec *const d = &g_o2n_movie.dec[i];
    o2n_spin_lock(&d->lk);
    const bool vacant = !d->key && !d->in[0];
    if (vacant) {
        const size_t kept = offsetof(O2nMovieDec, type); /* the lock, key and gen */
        memset((uint8_t *)d + kept, 0, sizeof(*d) - kept);
        d->gen = (d->gen + 1u) & 0xFFFFFFu;
        d->key = d->gen << 8 | (i + 1u);
        d->type = type;
        d->mode = mode;
        d->bt709 = true; /* until a key frame says otherwise */
        o2n_mv_init(&d->c, MV_INCAP, O2N_MV_NOUT);
    }
    o2n_spin_unlock(&d->lk);
    return vacant ? d : NULL;
}

/* Frees the slot, and the first `inputs` of its input buffers. */
static void slot_give_up(O2nMovieDec *d, uint32_t inputs) {
    o2n_spin_lock(&d->lk);
    for (uint32_t i = 0; i < O2N_MV_NIN; i++) {
        if (i < inputs) o2n_gpu_arena_free(d->in[i]);
        d->in[i] = NULL;
    }
    d->key = 0u;
    o2n_spin_unlock(&d->lk);
}

/* Gives it input buffers; how many there was memory for. */
static uint32_t slot_inputs(O2nMovieDec *d) {
    uint32_t got = 0;
    while (got < O2N_MV_NIN && (d->in[got] = (uint8_t *)o2n_gpu_arena_alloc(0x1000u, MV_INCAP)))
        got++;
    return got;
}

/* Whether the client can have such a decoder; a line in the log if not. id: its
   object, which is how the log names it until it has a number. */
static bool servable(const void *id, int type, int fmt, int mode) {
    if (!playable(type, fmt, mode)) {
        O2N_ERR("movie: decoder %p: type %d (%s), output format %d, mode %d is not implemented "
                "(VP8 / VP9 to NV12, or to RGBA in texture mode, are); every method fails",
                id, type, type_name(type), fmt, mode);
        return false;
    }
    if (!__atomic_load_n(&g_o2n_movie.worker_up, __ATOMIC_ACQUIRE)) {
        O2N_ERR("movie: decoder %p: the decoder's worker did not start at boot; every method fails",
                id);
        return false;
    }
    return notifier_ready();
}

/* A slot with its input buffers, or NULL and a line in the log. */
static O2nMovieDec *slot_make(const void *id, int type, int mode) {
    O2nMovieDec *d = NULL;
    for (uint32_t i = 0; !d && i < MV_MAX_DEC; i++) d = slot_take(i, type, mode);
    if (!d) {
        O2N_ERR("movie: decoder %p: all %u places for decoders are taken; every method fails", id,
                MV_MAX_DEC);
        return NULL;
    }
    const uint32_t got = slot_inputs(d);
    if (got == O2N_MV_NIN) return d;
    O2N_ERR("movie: decoder %p: no memory for its %u MiB of input buffers (the GPU arena needs "
            "lazy memory and room); every method fails", id, (O2N_MV_NIN * MV_INCAP) >> 20);
    slot_give_up(d, got);
    return NULL;
}

/* A constructor has no result: an object without a decoder is refused by each
   method (dec_of). */
static void hk_ctor(void **self, int type, int fmt, int mode, int prio) {
    self[0] = (void *)(uintptr_t)(g_o2n_movie.sdk.vtable + 0x10u); /* behind its two header words */
    self[1] = NULL;
    if (!servable(self, type, fmt, mode)) return;
    O2nMovieDec *const d = slot_make(self, type, mode);
    if (!d) return;
    self[1] = d;
    O2N_INFO("movie: decoder %u (%p) is %s to format %d (%s), mode %d (%s), priority %d",
             mv_index(d), (void *)self, type_name(type), fmt, fmt == MV_FMT_NV12 ? "NV12" : "RGBA",
             mode, mode == MV_MODE_TEX ? "native texture" : "CPU", prio);
}

static void hk_dtor(void **self) {
    O2nMovieDec *const d = dec_of(self);
    if (!d) return;
    events_drop(d, true);
    request(d, MV_REQ_FREE);
    const MvMs dec = mv_mean(d->dec_ns, d->dec_n), nv12 = mv_mean(d->cvt_ns, d->dec_n);
    const MvMs rgba = mv_mean(d->rgb_ns, d->tex_n), upload = mv_mean(d->up_ns, d->tex_n);
    O2N_INFO("movie: decoder %u destroyed: %u packets in, %u pictures out, most held %d; libvpx "
             MV_MS " ms a packet (longest %lu ms), to NV12 " MV_MS " ms; texture frames %lu: to "
             "RGBA " MV_MS " ms, upload " MV_MS " ms (longest %lu ms)",
             mv_index(d), d->ncall[CALL_SEND], d->ncall[CALL_OUTPUT_INDEX], d->c.held_max, dec.ms,
             dec.part, (unsigned long)(d->dec_max / 1000000u), nv12.ms, nv12.part,
             (unsigned long)d->tex_n, rgba.ms, rgba.part, upload.ms, upload.part,
             (unsigned long)(d->up_max / 1000000u));
    slot_give_up(d, 0); /* the worker has freed its buffers */
    self[1] = NULL;
}

/* --- setting up and control ------------------------------------------------ */

/* The size may come from here, or from the first key frame. Once the client
   was told the format it does not change. */
static uint32_t hk_configure(void **self, void *md) {
    O2nMovieDec *const d = dec_of(self);
    if (!d) return O2N_MV_NO_IMPL;
    MvSize s = {0, 0};
    if (md) {
        s.w = md_get(md, "width");
        s.h = md_get(md, "height");
    }
    o2n_spin_lock(&d->lk);
    if (s.w > 0 && s.h > 0 && !d->fmt_sent) {
        d->w = s.w;
        d->h = s.h;
    }
    o2n_spin_unlock(&d->lk);
    TRACE(d, CALL_CONFIGURE, "Configure: width %d height %d", s.w, s.h);
    return 0u;
}

static uint32_t hk_events(void **self, void **list) {
    O2nMovieDec *const d = dec_of(self);
    if (!d) return O2N_MV_NO_IMPL;
    const bool there = readable(list, sizeof(d->ev));
    bool all = true;
    for (int ev = 0; ev < EVENTS; ev++) {
        void *const event = there ? list[ev] : NULL;
        d->ev[ev] = is_event(event) ? event : NULL;
        all = all && d->ev[ev];
    }
    d->evc = there ? list : NULL; /* the notifier may look: the list last */
    TRACE(d, CALL_EVENTS, "RegisterClientEvents %p: %p %p %p %p%s", (void *)list, d->ev[0],
          d->ev[1], d->ev[2], d->ev[3],
          all ? "" : " (some are not events yet; the table is looked at again whenever one is "
                     "raised)");
    return 0u;
}

static uint32_t hk_start(void **self) {
    O2nMovieDec *const d = dec_of(self);
    if (!d) return RC_START;
    o2n_spin_lock(&d->lk);
    o2n_mv_start(&d->c); /* buffers can be taken from here on */
    o2n_spin_unlock(&d->lk);
    TRACE(d, CALL_START, "Start");
    o2n_movie_post(d, O2N_MV_EV_INPUT, o2n_movie_now() + RETRY_NS);
    return 0u;
}

/* Stop, Reset and Flush differ in little: */
typedef struct {
    const char *name;
    unsigned call;    /* CALL_* */
    uint32_t refused; /* the result for an object that is not ours */
    uint32_t req;     /* what the worker does */
    bool stops;       /* no event from now on, until Start */
    bool new_size;    /* the next picture's size is told anew */
} Control;

/* The events go twice: those of before, and those the worker still added. */
static uint32_t control(void **self, const Control *c) {
    O2nMovieDec *const d = dec_of(self);
    if (!d) return c->refused;
    TRACE(d, c->call, "%s", c->name);
    events_drop(d, c->stops);
    request(d, c->req);
    events_drop(d, false);
    if (c->new_size) {
        o2n_spin_lock(&d->lk);
        d->fmt_sent = false;
        o2n_spin_unlock(&d->lk);
    }
    return 0u;
}

static uint32_t hk_stop(void **self) {
    static const Control stop = {.name = "Stop", .call = CALL_STOP, .refused = RC_STOP,
                                 .req = MV_REQ_CLOSE, .stops = true};
    return control(self, &stop);
}

static uint32_t hk_reset(void **self) {
    static const Control reset = {.name = "Reset", .call = CALL_RESET, .refused = O2N_MV_NO_IMPL,
                                  .req = MV_REQ_CLOSE, .new_size = true};
    return control(self, &reset);
}

static uint32_t hk_flush(void **self) {
    static const Control flush = {.name = "Flush", .call = CALL_FLUSH, .refused = O2N_MV_NO_IMPL,
                                  .req = MV_REQ_FLUSH};
    return control(self, &flush);
}

/* --- packets in ------------------------------------------------------------ */

static uint32_t hk_input_index(void **self, int32_t *index, int32_t *left) {
    O2nMovieDec *const d = dec_of(self);
    if (!d) return O2N_MV_NO_IMPL;
    if (!index || !left) return O2N_MV_BAD_ARG;
    uint64_t again = 0; /* when one gets free, if none is */
    o2n_spin_lock(&d->lk);
    const uint32_t rc = o2n_mv_acquire_input(&d->c, o2n_movie_now(), index, left, &again);
    o2n_spin_unlock(&d->lk);
    if (again) o2n_movie_post(d, O2N_MV_EV_INPUT, again);
    TRACE(d, CALL_INPUT_INDEX, "AcquireInputBufferIndex -> 0x%x, index %d, %d left", rc, *index,
          *left);
    return rc;
}

static uint32_t hk_input_buffer(void **self, int32_t i, void *buf) {
    O2nMovieDec *const d = dec_of(self);
    if (!d) return O2N_MV_NO_IMPL;
    const bool known = i >= 0 && i < O2N_MV_NIN;
    if (!known || !buf) return O2N_MV_BAD_ARG;
    SDK(buf_set_data, void, void *, void *, size_t)(buf, d->in[i], MV_INCAP);
    buffer_used(buf, MV_INCAP);
    return 0u;
}

/* Takes the size from a key frame, if it is not known yet. Under d->lk. */
static bool size_learn(O2nMovieDec *d, int32_t i, int32_t off, int32_t len) {
    if (d->w || i < 0 || i >= O2N_MV_NIN || off < 0 || len <= 0 ||
        (uint32_t)off + (uint32_t)len > MV_INCAP)
        return false;
    bool (*const frame_size)(const uint8_t *, size_t, int *, int *) =
        d->type == MV_TYPE_VP9 ? o2n_vp9_frame_size : o2n_vp8_frame_size;
    MvSize s = {0, 0};
    if (!frame_size(d->in[i] + off, (size_t)len, &s.w, &s.h) || s.w <= 0 || s.h <= 0)
        return false;
    d->w = s.w;
    d->h = s.h;
    return true;
}

/* The first packet makes the client ask for the format; it takes pictures
   after that, so the size is settled here. */
static uint32_t hk_input_send(void **self, int32_t i, int32_t off, int32_t len, int64_t pts,
                              uint32_t flags) {
    O2nMovieDec *const d = dec_of(self);
    if (!d) return O2N_MV_NO_IMPL;
    uint32_t done = 0; /* O2N_MV_SENT_* */
    o2n_spin_lock(&d->lk);
    const bool learned = size_learn(d, i, off, len);
    const uint32_t rc = o2n_mv_send(&d->c, i, off, len, pts, flags, &done);
    const bool queued = done & O2N_MV_SENT_QUEUED;
    const bool first = queued && !d->fmt_sent;
    if (first) {
        const MvSize s = mv_size(d);
        d->fmt_sent = true;
        d->w = s.w;
        d->h = s.h;
    }
    const MvSize now = {d->w, d->h};
    const int waiting = d->c.npend;
    o2n_spin_unlock(&d->lk);

    if (learned) MV_INFO(d, "key frame %d x %d", now.w, now.h);
    if (rc && mv_first(d, MV_TOLD_REFUSED))
        MV_ERR(d, "SendInputBufferForDecode(index %d, offset %d, length %d) refused (0x%x; first "
               "case)", i, off, len, rc);
    TRACE(d, CALL_SEND, "SendInputBufferForDecode index %d offset %d length %d time %ld us flags "
          "0x%x -> 0x%x (%d queued)", i, off, len, (long)pts, flags, rc, waiting);
    if (first) {
        MV_INFO(d, "format changed, output %d x %d", now.w, now.h);
        event_raise(d, O2N_MV_EV_FORMAT);
    }
    if (queued) wake_worker();
    return rc;
}

/* --- pictures out ---------------------------------------------------------- */

/* A line for every PACE_PICS pictures the client took: how fast it took them,
   and how much of the stream they are. */
static void pace_note(O2nMovieDec *d, int64_t pts, uint64_t now) {
    if (d->pace_n++ == 0u) {
        d->pace_t0 = now;
        d->pace_pts0 = pts;
        return;
    }
    if (d->pace_n <= PACE_PICS) return;
    const uint64_t ms = (now - d->pace_t0) / 1000000u;
    MV_INFO(d, "%u pictures in %lu ms (%lu per second), stream %ld ms", PACE_PICS,
            (unsigned long)ms, (unsigned long)(ms ? PACE_PICS * 1000u / ms : 0u),
            (long)((pts - d->pace_pts0) / 1000));
    d->pace_n = 0u;
}

static uint32_t hk_output_index(void **self, int32_t *index, int64_t *pts, uint32_t *flags,
                                int32_t *left) {
    O2nMovieDec *const d = dec_of(self);
    if (!d) return O2N_MV_NO_IMPL;
    if (!index || !pts || !flags || !left) return O2N_MV_BAD_ARG;
    bool more = false;
    o2n_spin_lock(&d->lk);
    const uint32_t rc = o2n_mv_acquire_output(&d->c, index, pts, flags, left, &more);
    o2n_spin_unlock(&d->lk);
    if (rc) return rc;
    const uint64_t now = o2n_movie_now();
    if (more) o2n_movie_post(d, O2N_MV_EV_OUTPUT, now + RETRY_NS);
    TRACE(d, CALL_OUTPUT_INDEX,
          "AcquireOutputBufferIndex -> index %d time %ld us flags 0x%x, %d left", *index,
          (long)*pts, *flags, *left);
    pace_note(d, *pts, now);
    return 0u;
}

static uint32_t hk_output_format(void **self, void *md) {
    O2nMovieDec *const d = dec_of(self);
    if (!d || !md) return d ? O2N_MV_BAD_ARG : O2N_MV_NO_IMPL;
    md_describe(d, md);
    TRACE(d, CALL_FORMAT, "GetOutputFormat");
    return 0u;
}

/* All output buffers have the one format. */
static uint32_t hk_output_format_of(void **self, int32_t i, void *md) {
    O2nMovieDec *const d = dec_of(self);
    if (!d || !md) return d ? O2N_MV_BAD_ARG : O2N_MV_NO_IMPL;
    md_describe(d, md);
    TRACE(d, CALL_FORMAT_OF, "GetOutputBufferFormat index %d", i);
    return 0u;
}

static uint32_t hk_output_size(void **self, int32_t *bytes, int32_t *mode) {
    O2nMovieDec *const d = dec_of(self);
    if (!d) return O2N_MV_NO_IMPL;
    if (!bytes || !mode) return O2N_MV_BAD_ARG;
    const MvSize s = mv_size(d);
    *mode = d->mode;
    *bytes = (int32_t)o2n_nv12_size(s.w, s.h);
    TRACE(d, CALL_SIZE, "GetOutputBufferSize -> %d (%d x %d)", *bytes, s.w, s.h);
    return 0u;
}

/* The NV12 picture of output buffer i, `need` bytes. NULL: nothing was decoded
   for it. */
static const uint8_t *picture_of(const O2nMovieDec *d, int32_t i, size_t need) {
    return d->c.out[i].pic && d->frm_cap[i] >= need ? d->frm[i] : NULL;
}

/* The client's texture behind an output buffer. */
typedef struct {
    void *tex;
    int w, h;
    uint32_t format;
} Target;

static bool target_of(O2nMovieDec *d, const void *buf, Target *t) {
    const Memory m = buffer_memory(buf);
    *t = (Target){.tex = m.at};
    if (m.size >= 8u && readable(m.at, 0x80u) &&
        o2n_nvn_movie_texture(t->tex, &t->w, &t->h, &t->format))
        return true;
    if (mv_first(d, MV_TOLD_NO_TEXTURE))
        MV_ERR(d, "texture-mode buffer %p (%lu bytes) is not a texture the runtime made", t->tex,
               (unsigned long)m.size);
    return false;
}

/* Whether blue comes first in a texture of this format. */
static bool target_bgr(O2nMovieDec *d, uint32_t format) {
    switch (format) {
    case 0x99: /* BGRA8 and BGRX8, linear and sRGB */
    case 0x9A:
    case 0x9B:
    case 0x9C:
        return true;
    default:
        if (mv_first(d, MV_TOLD_FORMAT))
            MV_ERR(d, "client texture format 0x%x is not RGBA8 / RGBX8 / BGRA8 / BGRX8; written "
                   "as RGBA bytes", format);
        return false;
    case 0x25: /* RGBA8 and RGBX8, linear and sRGB */
    case 0x37:
    case 0x38:
    case 0x6D:
        return false;
    }
}

/* Converts a picture and writes it into the texture, as much as fits; the times
   both took go to us[]. False: no memory for that. */
static bool target_draw(O2nMovieDec *d, const uint8_t *nv12, const Target *t, bool bgr,
                        uint64_t us[2]) {
    const MvSize s = mv_size(d);
    const int w = t->w < s.w ? t->w : s.w, h = t->h < s.h ? t->h : s.h;
    if (w <= 0 || h <= 0) return true;
    if (!o2n_movie_room(&d->rgba, &d->rgba_cap, (uint32_t)w * (uint32_t)h * 4u)) {
        if (mv_first(d, MV_TOLD_NO_RGBA))
            MV_ERR(d, "no memory for a %d x %d RGBA picture", w, h);
        return false;
    }
    const uint64_t begin = o2n_movie_now();
    o2n_nv12_to_rgba(nv12, s.w, s.h, d->rgba, w, h, d->bt709 ? O2N_YUV_BT709 : O2N_YUV_BT601,
                     d->full, bgr);
    const uint64_t converted = o2n_movie_now();
    const uint32_t rc = o2n_nvn_movie_write(t->tex, d->rgba, w, h);
    const uint64_t upload = o2n_movie_now() - converted;
    d->tex_n++;
    d->rgb_ns += converted - begin;
    d->up_ns += upload;
    if (d->up_max < upload) d->up_max = upload;
    us[0] = (converted - begin) / 1000u;
    us[1] = upload / 1000u;
    if (rc && mv_first(d, MV_TOLD_WRITE))
        MV_ERR(d, "writing the frame into texture %p: 0x%x", t->tex, rc);
    return true;
}

/* The client may wait for this before it uses the picture. */
static void target_signal(O2nMovieDec *d, const void *buf) {
    if (!g_o2n_movie.sdk.buf_nvn_sync) return;
    void *const sync = SDK(buf_nvn_sync, void *, const void *)(buf);
    if (sync && o2n_nvn_movie_signal(sync) && mv_first(d, MV_TOLD_SYNC))
        MV_ERR(d, "the runtime does not know the sync %p of the output buffer; the client may "
               "wait for it", sync);
}

static uint32_t output_to_texture(O2nMovieDec *d, int32_t i, const void *buf) {
    Target t;
    if (!target_of(d, buf, &t)) return O2N_MV_BAD_ARG;
    const bool bgr = target_bgr(d, t.format);
    const MvSize s = mv_size(d);
    const uint8_t *const nv12 = picture_of(d, i, o2n_nv12_size(s.w, s.h));
    uint64_t us[2] = {0, 0};
    if (nv12 && !target_draw(d, nv12, &t, bgr, us)) return O2N_MV_BAD_ARG;
    target_signal(d, buf);
    TRACE(d, CALL_OUTPUT, "GetOutputBuffer index %d -> texture %p (%d x %d, format 0x%x)%s, to "
          "RGBA %lu us, upload %lu us", i, t.tex, t.w, t.h, t.format,
          nv12 ? "" : " (nothing was decoded for it, and nothing written)", (unsigned long)us[0],
          (unsigned long)us[1]);
    /* Buffers shown before are free now, which the worker may wait for. */
    o2n_spin_lock(&d->lk);
    const bool freed = o2n_mv_rendered(&d->c, i) != 0, waits = o2n_mv_pending(&d->c);
    o2n_spin_unlock(&d->lk);
    if (freed && waits) wake_worker();
    return 0u;
}

/* A picture for the CPU, copied; black when nothing was decoded for it. */
static uint32_t output_to_memory(O2nMovieDec *d, int32_t i, void *buf) {
    buffer_used(buf, 0);
    const Memory m = buffer_memory(buf);
    const MvSize s = mv_size(d);
    const size_t need = o2n_nv12_size(s.w, s.h), luma = (size_t)s.w * (size_t)s.h;
    if (!m.at || m.size < need) {
        if (mv_first(d, MV_TOLD_SMALL))
            MV_ERR(d, "a frame needs %lu bytes, the client's output buffer has %lu",
                   (unsigned long)need, (unsigned long)m.size);
        return O2N_MV_BAD_ARG;
    }
    const uint8_t *const nv12 = picture_of(d, i, need);
    if (nv12) {
        memcpy(m.at, nv12, need);
    } else {
        memset(m.at, 16, luma);
        memset(m.at + luma, 128, need - luma);
    }
    buffer_used(buf, need);
    TRACE(d, CALL_OUTPUT, "GetOutputBuffer index %d -> %lu bytes%s", i, (unsigned long)need,
          nv12 ? "" : " (black frame)");
    return 0u;
}

static uint32_t hk_output_buffer(void **self, int32_t i, void *buf) {
    O2nMovieDec *const d = dec_of(self);
    if (!d) return O2N_MV_NO_IMPL;
    const bool known = i >= 0 && i < d->c.nout;
    if (!known || !buf) return O2N_MV_BAD_ARG;
    return d->mode == MV_MODE_TEX ? output_to_texture(d, i, buf) : output_to_memory(d, i, buf);
}

static uint32_t hk_output_and_format(void **self, int32_t i, void *buf, void *md) {
    const O2nMovieDec *const d = dec_of(self);
    if (d && md) md_describe(d, md);
    return hk_output_buffer(self, i, buf);
}

static uint32_t hk_output_release(void **self, int32_t i) {
    O2nMovieDec *const d = dec_of(self);
    if (!d) return O2N_MV_NO_IMPL;
    if (i < 0 || i >= d->c.nout) return O2N_MV_BAD_ARG;
    o2n_spin_lock(&d->lk);
    const bool freed = o2n_mv_release(&d->c, i), waits = o2n_mv_pending(&d->c);
    o2n_spin_unlock(&d->lk);
    TRACE(d, CALL_RELEASE, "ReleaseOutputBufferIndex %d%s", i,
          freed ? "" : " (not held: nothing to release)");
    if (freed && waits) wake_worker();
    return 0u;
}

static uint32_t hk_last_error(void **self) {
    (void)self;
    return 0u;
}

/* --- hooking --------------------------------------------------------------- */

void o2n_movie_set_sdk(const O2nMovieSdk *sdk) {
    g_o2n_movie.sdk = *sdk;
}

const O2nHookDef g_o2n_movie_hooks[] = {
    { "_ZN5movie7DecoderC2ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi", FN(hk_ctor) },
    { "_ZN5movie7DecoderD2Ev", FN(hk_dtor) },
    { "_ZN5movie7Decoder9ConfigureEPNS_9MediaDataE", FN(hk_configure) },
    { "_ZN5movie7Decoder20RegisterClientEventsEPNS_13DecoderEventsE", FN(hk_events) },
    { "_ZN5movie7Decoder5StartEv", FN(hk_start) },
    { "_ZN5movie7Decoder4StopEv", FN(hk_stop) },
    { "_ZN5movie7Decoder5ResetEv", FN(hk_reset) },
    { "_ZN5movie7Decoder5FlushEv", FN(hk_flush) },
    { "_ZN5movie7Decoder23AcquireInputBufferIndexEPiS1_", FN(hk_input_index) },
    { "_ZN5movie7Decoder14GetInputBufferEiPNS_6BufferE", FN(hk_input_buffer) },
    { "_ZN5movie7Decoder24SendInputBufferForDecodeEiiilj", FN(hk_input_send) },
    { "_ZN5movie7Decoder24AcquireOutputBufferIndexEPiPlPjS1_", FN(hk_output_index) },
    { "_ZN5movie7Decoder15GetOutputFormatEPNS_9MediaDataE", FN(hk_output_format) },
    { "_ZN5movie7Decoder21GetOutputBufferFormatEiPNS_9MediaDataE", FN(hk_output_format_of) },
    { "_ZN5movie7Decoder19GetOutputBufferSizeEPiS1_", FN(hk_output_size) },
    { "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferE", FN(hk_output_buffer) },
    { "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferEPNS_9MediaDataE", FN(hk_output_and_format) },
    { "_ZN5movie7Decoder24ReleaseOutputBufferIndexEi", FN(hk_output_release) },
    { "_ZN5movie7Decoder12GetLastErrorEv", FN(hk_last_error) },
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
