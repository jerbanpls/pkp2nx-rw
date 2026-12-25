/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The methods of the game's movie decoder object, each replaced by one here
   (g_o2n_movie_player). The game's threads call them; they only do the
   bookkeeping (movie_core.h) and hand pictures over. The decoding is the
   worker's (movie_vpx.c), and events that are due later are raised by a thread
   of their own, the notifier. */

#include <stddef.h>
#include <string.h>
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
#define LOOK_AGAIN_NS  100000    /* at what takes much less than a ms, and is rare */
#define NOTIFIER_PRIO  10
#define PACE_PICS      300u     /* pictures between two lines about their pace */

/* Results only Start and Stop give, for an object that is not ours. */
#define RC_START 0x2002u
#define RC_STOP  0x2003u

/* The calls that are logged, and counted in O2nMovieDec.calls. */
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

struct O2nMovieState g_o2n_movie;

/* --- small things ---------------------------------------------------------- */

static void wake_all(uint32_t *word) {
    svcSignalToAddress(word, SignalType_Signal, 0, -1);
}

bool o2n_movie_room(VpxRoom *r, size_t need) {
    if (r->cap < need) {
        if (r->at) o2n_gpu_arena_free(r->at);
        r->at = (uint8_t *)o2n_gpu_arena_alloc(0x1000u, need);
        r->cap = r->at ? (uint32_t)need : 0u;
    }
    return r->at != NULL;
}

/* Counts a call. True for the first 12, then for the powers of two. */
static bool call_shown(O2nMovieDec *d, unsigned call) {
    const uint32_t n = __atomic_add_fetch(&d->calls[call], 1u, __ATOMIC_RELAXED);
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

/* The game's movie::Decoder: its first word is the class's, the rest is ours. */
typedef struct {
    uint64_t vtable;
    O2nMovieDec *dec;
} Client;

/* NULL: not one of ours, as the constructor refused it or it is destroyed. */
static O2nMovieDec *dec_of(const Client *self) {
    O2nMovieDec *const d = self ? self->dec : NULL;
    const bool ours = d >= g_o2n_movie.dec && d < g_o2n_movie.dec + MV_MAX_DEC;
    return ours && d->key ? d : NULL;
}

/* --- the SDK's functions --------------------------------------------------- */

/* What the hooks use of the SDK, and the class's table: found by k_needs. */
enum {
    SDK_vtable, SDK_signal_event, SDK_create_thread, SDK_start_thread, SDK_set_thread_name,
    SDK_buf_set_data, SDK_buf_set_range, SDK_buf_data, SDK_buf_capacity, SDK_buf_nvn_sync,
    SDK_md_set_i32, SDK_md_set_rect, SDK_md_find_i32, SDK_COUNT
};
static uint64_t g_sdk[SDK_COUNT];
#define SDK(name, result, ...) ((result (*)(__VA_ARGS__))(uintptr_t)g_sdk[SDK_##name])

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
    const int matrix = d->colours.bt709 ? 3 : 1; /* and 1 more for the full range */
    const MdNumber picture[] = {{"width", s.w}, {"height", s.h}};
    const MdNumber planes[] = {
        {"stride", s.w}, {"slice-height", s.h},
        {"nv12-y-stride", s.w}, {"nv12-y-offset", 0},
        {"nv12-uv-offset", (int)o2n_nv12_bytes(s.w, s.h).luma}, {"nv12-uv-stride", s.w},
        {"nv12-width", s.w}, {"nv12-height", s.h},
        {"nv12-colorspace", d->colours.full ? matrix + 1 : matrix},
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
static O2nMvLaters g_later;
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
    void **const entry = d->events.list ? &d->events.list[ev] : NULL;
    void *const listed = entry && readable(entry, sizeof(*entry)) ? *entry : NULL;
    void *const event = is_event(listed) ? listed : d->events.was[ev];
    if (event)
        SDK(signal_event, void, void *)(event);
    else if (listed && mv_first(d, MV_TOLD_NO_EVENT + (unsigned)ev))
        MV_ERR(d, "%s event not raised: the client's entry %p is not an event", event_name(ev),
               listed);
}

static void event_later(O2nMovieDec *d, int32_t ev, uint64_t due) {
    o2n_spin_lock(&g_later_lk);
    const bool fits = o2n_mv_later_add(&g_later, (O2nMvLater){.due = due, .dec = d->key, .ev = ev});
    __atomic_add_fetch(&g_later_seq, 1u, __ATOMIC_RELEASE);
    o2n_spin_unlock(&g_later_lk);
    if (!fits && mv_first(d, MV_TOLD_QUEUE_FULL))
        MV_ERR(d, "a %s event is dropped, the queue of deferred events is full", event_name(ev));
    wake_all(&g_later_seq);
}

void o2n_movie_tell(O2nMovieDec *d, O2nMvNews news, uint64_t due) {
    if (news.input) event_later(d, O2N_MV_EV_INPUT, due);
    if (news.output) event_later(d, O2N_MV_EV_OUTPUT, due);
}

/* The client is to ask again: at once it would do so without pause. */
static void tell_soon(O2nMovieDec *d, O2nMvNews news, uint64_t now) {
    o2n_movie_tell(d, news, now + RETRY_NS);
}

/* The decoder an event's key stands for, or NULL if that one is gone (its slot
   may have a new one) or stopped. */
static O2nMovieDec *event_owner(uint32_t key) {
    const uint32_t slot = (key & 0xFFu) - 1u;
    O2nMovieDec *d = slot < MV_MAX_DEC ? &g_o2n_movie.dec[slot] : NULL;
    return d && d->key == key && d->core.started ? d : NULL;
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
    O2nMvLater e;
    const uint64_t now = vpx_now();
    o2n_spin_lock(&g_later_lk);
    if (o2n_mv_later_next(&g_later, now, &e)) {
        n.ev = e.ev;
        n.to = event_owner(e.dec);
        if (n.to) /* events_end waits for this one */
            __atomic_store_n(&g_raising, n.to, __ATOMIC_RELEASE);
    } else {
        /* The number is read under the lock: an entry added from here on
           changes it, and the wait returns at once. */
        n.seq = g_later_seq;
        n.sleep = e.due ? (int64_t)(e.due - now) : -1;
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
    if (g_sdk[SDK_set_thread_name])
        SDK(set_thread_name, void, void *, const char *)(g_notifier_thread, "o2n.MovieEvents");
    SDK(start_thread, void, void *)(g_notifier_thread);
    O2N_INFO("movie: event notifier thread made (nn::os priority %d)", NOTIFIER_PRIO);
    return true;
}

/* The first decoder makes the notifier; others wait until that is decided. */
static bool notifier_ready(void) {
    uint32_t is = NOTIFIER_NONE;
    if (__atomic_compare_exchange_n(&g_notifier, &is, NOTIFIER_STARTS, false, __ATOMIC_ACQ_REL,
                                    __ATOMIC_ACQUIRE)) {
        const uint32_t made = notifier_make() ? NOTIFIER_UP : NOTIFIER_FAILED;
        __atomic_store_n(&g_notifier, made, __ATOMIC_RELEASE);
    }
    for (;;) {
        is = __atomic_load_n(&g_notifier, __ATOMIC_ACQUIRE);
        if (is != NOTIFIER_STARTS) return is == NOTIFIER_UP;
        svcSleepThread(LOOK_AGAIN_NS);
    }
}

/* The queued events of d are not raised. */
static void events_drop(const O2nMovieDec *d) {
    o2n_spin_lock(&g_later_lk);
    o2n_mv_later_drop(&g_later, d->key);
    o2n_spin_unlock(&g_later_lk);
}

/* d stops: none of its events is raised any more once this returns. That it is
   started is read by the notifier under the queue's lock, by all others under
   the decoder's, so it changes with both. */
static void events_end(O2nMovieDec *d) {
    o2n_spin_lock(&g_later_lk);
    o2n_mv_run(mv_enter(d), false);
    mv_leave(d);
    o2n_mv_later_drop(&g_later, d->key);
    o2n_spin_unlock(&g_later_lk);
    while (__atomic_load_n(&g_raising, __ATOMIC_ACQUIRE) == d) /* the last one */
        svcSleepThread(LOOK_AGAIN_NS);
}

/* --- requests to the worker ------------------------------------------------ */

/* Has the worker do `want` for d (MV_REQ_*) and waits for it, however long. */
static void ask_worker(O2nMovieDec *d, uint32_t want) {
    o2n_spin_lock(&d->ask.turn);
    vpx_ask(&d->ask, want, &g_o2n_movie.worker);
    for (uint32_t waits = 1; vpx_asked(&d->ask); waits++) {
        if (!vpx_ask_wait(&d->ask, want) && vpx_asked(&d->ask) && waits <= 5u)
            MV_ERR(d, "request %u waits for the worker since %u s", want, waits);
    }
    o2n_spin_unlock(&d->ask.turn);
}

/* --- making and destroying ------------------------------------------------- */

static const char *codec_name(int codec) {
    static const char *const names[] = {"?", "H.264", "VP8", "VP9", "AAC", "Vorbis"};
    return codec >= 0 && codec < (int)O2N_ARRAY_SIZE(names) ? names[codec] : "?";
}

static bool playable(int codec, int output, int mode) {
    const bool rgba = output == MV_OUTPUT_RGBA && mode == MV_INTO_TEXTURE;
    return (codec == MV_CODEC_VP8 || codec == MV_CODEC_VP9) && (rgba || output == MV_OUTPUT_NV12);
}

/* The first free slot, ready for a new decoder: it has no key, and the worker
   has given its input buffers back. NULL: all are taken. */
static O2nMovieDec *slot_take(int codec, int mode) {
    for (O2nMovieDec *d = g_o2n_movie.dec; d < g_o2n_movie.dec + MV_MAX_DEC; d++) {
        O2nMvCore *const core = mv_enter(d);
        const bool vacant = !d->key && !d->in[0];
        if (vacant) {
            const size_t kept = offsetof(O2nMovieDec, codec); /* the lock, key and gen */
            memset((uint8_t *)d + kept, 0, sizeof(*d) - kept);
            d->gen = (d->gen + 1u) & 0xFFFFFFu;
            d->key = d->gen << 8 | (mv_index(d) + 1u);
            d->codec = codec;
            d->mode = mode;
            d->colours.bt709 = true; /* until a key frame says otherwise */
            o2n_mv_init(core, MV_INCAP, O2N_MV_NOUT);
        }
        mv_leave(d);
        if (vacant) return d;
    }
    return NULL;
}

/* Frees the slot, and the first `inputs` of its input buffers. */
static void slot_give_up(O2nMovieDec *d, uint32_t inputs) {
    mv_enter(d);
    for (uint32_t i = 0; i < inputs; i++) o2n_gpu_arena_free(d->in[i]);
    memset(d->in, 0, sizeof(d->in));
    d->key = 0u;
    mv_leave(d);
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
static bool servable(const Client *id, int codec, int output, int mode) {
    const bool plays = playable(codec, output, mode);
    if (!plays)
        O2N_ERR("movie: decoder %p: codec %d (%s) to output format %d in mode %d is not served "
                "(VP8 and VP9 are, to NV12, or to RGBA in a texture); every method fails",
                (const void *)id, codec, codec_name(codec), output, mode);
    else if (!vpx_worker_runs(&g_o2n_movie.worker))
        O2N_ERR("movie: decoder %p: the decoder's worker did not start at boot; every method fails",
                (const void *)id);
    else
        return notifier_ready();
    return false;
}

/* A slot with its input buffers, or NULL and a line in the log. */
static O2nMovieDec *slot_make(const Client *id, int codec, int mode) {
    O2nMovieDec *const d = slot_take(codec, mode);
    if (!d) {
        O2N_ERR("movie: decoder %p: all %u places for decoders are taken; every method fails",
                (const void *)id, MV_MAX_DEC);
        return NULL;
    }
    const uint32_t got = slot_inputs(d);
    if (got == O2N_MV_NIN) return d;
    O2N_ERR("movie: decoder %p: no memory for its %u MiB of input buffers (the GPU arena needs "
            "lazy memory and room); every method fails", (const void *)id,
            (O2N_MV_NIN * MV_INCAP) >> 20);
    slot_give_up(d, got);
    return NULL;
}

/* A constructor has no result: an object without a decoder is refused by each
   method (dec_of). */
static void hk_ctor(Client *self, int codec, int output, int mode, int prio) {
    *self = (Client){.vtable = g_sdk[SDK_vtable] + 0x10u}; /* behind its two header words */
    if (!servable(self, codec, output, mode)) return;
    O2nMovieDec *const d = slot_make(self, codec, mode);
    if (!d) return;
    self->dec = d;
    O2N_INFO("movie: decoder %u (%p) is %s to format %d (%s), mode %d (%s), priority %d",
             mv_index(d), (void *)self, codec_name(codec), output,
             output == MV_OUTPUT_NV12 ? "NV12" : "RGBA", mode,
             mode == MV_INTO_TEXTURE ? "native texture" : "CPU", prio);
}

/* The last word about a decoder. */
static void sum_up(const O2nMovieDec *d) {
    const VpxTally *const t = &d->decoded;
    const VpxMs dec = vpx_mean(t->ns, t->packets), nv12 = vpx_mean(t->to_nv12, t->packets);
    const VpxMs rgba = vpx_mean(d->shown.convert, d->shown.frames);
    const VpxMs upload = vpx_mean(d->shown.upload, d->shown.frames);
    O2N_INFO("movie: decoder %u destroyed: %u packets in, %u pictures out, most held %d; libvpx "
             VPX_MS " ms a packet (longest %lu ms), to NV12 " VPX_MS " ms; texture frames %lu: to "
             "RGBA " VPX_MS " ms, upload " VPX_MS " ms (longest %lu ms)",
             mv_index(d), d->calls[CALL_SEND], d->calls[CALL_OUTPUT_INDEX], d->core.held_max,
             dec.ms, dec.part, (unsigned long)(t->longest / 1000000u), nv12.ms, nv12.part,
             (unsigned long)d->shown.frames, rgba.ms, rgba.part, upload.ms, upload.part,
             (unsigned long)(d->shown.upload_max / 1000000u));
}

/* The object forgets its decoder, so a second call finds none. */
static void hk_dtor(Client *self) {
    O2nMovieDec *const d = dec_of(self);
    if (!d) return;
    events_end(d);
    ask_worker(d, MV_REQ_FREE);
    sum_up(d);
    slot_give_up(d, 0); /* the worker has freed its buffers */
    self->dec = NULL;
}

/* --- setting up and control ------------------------------------------------ */

/* While it is not settled, the size may come from Configure or from the first
   key frame. These three are called between mv_enter and mv_leave. */
static bool size_offer(O2nMovieDec *d, MvSize s) {
    const bool taken = !d->settled && s.w > 0 && s.h > 0;
    if (taken) d->size = s;
    return taken;
}

static bool size_learn(O2nMovieDec *d, const O2nMvPacket *p) {
    MvSize s = {0, 0};
    if (d->size.w || p->in < 0 || p->in >= O2N_MV_NIN || p->off < 0 || p->size <= 0 ||
        (uint32_t)p->off + (uint32_t)p->size > MV_INCAP)
        return false;
    return o2n_key_frame_size(d->codec == MV_CODEC_VP9, d->in[p->in] + p->off, (size_t)p->size,
                              &s.w, &s.h) &&
           size_offer(d, s);
}

/* True: it was open until now, and the client has to be told. */
static bool size_settle(O2nMovieDec *d) {
    const bool open = !d->settled;
    if (open) d->size = mv_size(d);
    d->settled = true;
    return open;
}

static uint32_t hk_configure(Client *self, void *md) {
    O2nMovieDec *const d = dec_of(self);
    if (!d) return O2N_MV_NO_IMPL;
    MvSize s = {0, 0};
    if (md) {
        s.w = md_get(md, "width");
        s.h = md_get(md, "height");
    }
    mv_enter(d);
    size_offer(d, s);
    mv_leave(d);
    TRACE(d, CALL_CONFIGURE, "Configure: width %d height %d", s.w, s.h);
    return 0u;
}

static uint32_t hk_events(Client *self, void **list) {
    O2nMovieDec *const d = dec_of(self);
    if (!d) return O2N_MV_NO_IMPL;
    void **const was = d->events.was;
    const bool there = readable(list, sizeof(d->events.was));
    bool all = true;
    for (int ev = 0; ev < EVENTS; ev++) {
        void *const event = there ? list[ev] : NULL;
        was[ev] = is_event(event) ? event : NULL;
        all = all && was[ev];
    }
    d->events.list = there ? list : NULL; /* the notifier may look: the list last */
    TRACE(d, CALL_EVENTS, "RegisterClientEvents %p: %p %p %p %p%s", (void *)list, was[0], was[1],
          was[2], was[3],
          all ? "" : " (some are not events yet; the table is looked at again whenever one is "
                     "raised)");
    return 0u;
}

static uint32_t hk_start(Client *self) {
    O2nMovieDec *const d = dec_of(self);
    if (!d) return RC_START;
    o2n_mv_run(mv_enter(d), true); /* buffers can be taken from here on */
    mv_leave(d);
    TRACE(d, CALL_START, "Start");
    tell_soon(d, (O2nMvNews){.input = true}, vpx_now());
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
static uint32_t control(Client *self, const Control *c) {
    O2nMovieDec *const d = dec_of(self);
    if (!d) return c->refused;
    TRACE(d, c->call, "%s", c->name);
    if (c->stops)
        events_end(d);
    else
        events_drop(d);
    ask_worker(d, c->req);
    events_drop(d);
    if (c->new_size) {
        mv_enter(d);
        d->settled = false;
        mv_leave(d);
    }
    return 0u;
}

static uint32_t hk_stop(Client *self) {
    static const Control stop = {.name = "Stop", .call = CALL_STOP, .refused = RC_STOP,
                                 .req = MV_REQ_CLOSE, .stops = true};
    return control(self, &stop);
}

static uint32_t hk_reset(Client *self) {
    static const Control reset = {.name = "Reset", .call = CALL_RESET, .refused = O2N_MV_NO_IMPL,
                                  .req = MV_REQ_CLOSE, .new_size = true};
    return control(self, &reset);
}

static uint32_t hk_flush(Client *self) {
    static const Control flush = {.name = "Flush", .call = CALL_FLUSH, .refused = O2N_MV_NO_IMPL,
                                  .req = MV_REQ_FLUSH};
    return control(self, &flush);
}

/* --- packets in ------------------------------------------------------------ */

static uint32_t hk_input_index(Client *self, int32_t *index, int32_t *left) {
    O2nMovieDec *const d = dec_of(self);
    if (!d) return O2N_MV_NO_IMPL;
    if (!index || !left) return O2N_MV_BAD_ARG;
    O2nMvCore *const core = mv_enter(d);
    const O2nMvInput got = o2n_mv_get_input(core, vpx_now());
    mv_leave(d);
    const uint32_t rc = got.idx < 0 ? O2N_MV_NO_INPUT : 0u;
    *index = got.idx;
    *left = got.left;
    if (got.again) o2n_movie_tell(d, (O2nMvNews){.input = true}, got.again);
    TRACE(d, CALL_INPUT_INDEX, "AcquireInputBufferIndex -> 0x%x, index %d, %d left", rc, got.idx,
          got.left);
    return rc;
}

static uint32_t hk_input_buffer(Client *self, int32_t i, void *buf) {
    O2nMovieDec *const d = dec_of(self);
    if (!d) return O2N_MV_NO_IMPL;
    const bool known = i >= 0 && i < O2N_MV_NIN;
    if (!known || !buf) return O2N_MV_BAD_ARG;
    SDK(buf_set_data, void, void *, void *, size_t)(buf, d->in[i], MV_INCAP);
    buffer_used(buf, MV_INCAP);
    return 0u;
}

/* The first packet makes the client ask for the format; it takes pictures
   after that, so the size is settled here. */
static uint32_t hk_input_send(Client *self, int32_t i, int32_t off, int32_t len, int64_t pts,
                              uint32_t flags) {
    O2nMovieDec *const d = dec_of(self);
    if (!d) return O2N_MV_NO_IMPL;
    const O2nMvPacket packet = {.in = i, .off = off, .size = len, .flags = flags, .pts = pts};
    O2nMvCore *const core = mv_enter(d);
    const bool learned = size_learn(d, &packet);
    const O2nMvSent sent = o2n_mv_send(core, &packet);
    const bool first = sent == O2N_MV_ACCEPTED && size_settle(d);
    const MvSize size = d->size;
    const int waiting = o2n_mv_waiting(core);
    const bool work = mv_leave(d);

    const uint32_t rc = sent == O2N_MV_REFUSED ? O2N_MV_BAD_ARG : 0u;
    if (learned) MV_INFO(d, "key frame %d x %d", size.w, size.h);
    if (rc && mv_first(d, MV_TOLD_REFUSED))
        MV_ERR(d, "SendInputBufferForDecode(index %d, offset %d, length %d) refused (0x%x; first "
               "case)", i, off, len, rc);
    TRACE(d, CALL_SEND, "SendInputBufferForDecode index %d offset %d length %d time %ld us flags "
          "0x%x -> 0x%x (%d queued)", i, off, len, (long)pts, flags, rc, waiting);
    if (first) {
        MV_INFO(d, "format changed, output %d x %d", size.w, size.h);
        event_raise(d, O2N_MV_EV_FORMAT);
    }
    if (work) vpx_ring(&g_o2n_movie.worker.work);
    return rc;
}

/* --- pictures out ---------------------------------------------------------- */

/* A line for every PACE_PICS pictures the client took: how fast it took them,
   and how much of the stream they are. */
static void pace_note(O2nMovieDec *d, int64_t pts, uint64_t now) {
    if (d->pace.pictures == 0u) {
        d->pace.from = now;
        d->pace.pts = pts;
    }
    if (d->pace.pictures++ < PACE_PICS) return;
    const uint64_t ms = (now - d->pace.from) / 1000000u;
    MV_INFO(d, "%u pictures in %lu ms (%lu per second), stream %ld ms", PACE_PICS,
            (unsigned long)ms, (unsigned long)(ms ? PACE_PICS * 1000u / ms : 0u),
            (long)((pts - d->pace.pts) / 1000));
    d->pace.pictures = 0u;
}

static uint32_t hk_output_index(Client *self, int32_t *index, int64_t *pts, uint32_t *flags,
                                int32_t *left) {
    O2nMovieDec *const d = dec_of(self);
    if (!d) return O2N_MV_NO_IMPL;
    if (!index || !pts || !flags || !left) return O2N_MV_BAD_ARG;
    const O2nMvPicture got = o2n_mv_get_output(mv_enter(d));
    mv_leave(d);
    *index = got.idx;
    *left = got.left;
    if (got.idx < 0) return O2N_MV_NO_OUTPUT;
    *pts = got.pts;
    *flags = got.flags;
    const uint64_t now = vpx_now();
    if (got.left) tell_soon(d, (O2nMvNews){.output = true}, now);
    TRACE(d, CALL_OUTPUT_INDEX,
          "AcquireOutputBufferIndex -> index %d time %ld us flags 0x%x, %d left", got.idx,
          (long)got.pts, got.flags, got.left);
    pace_note(d, got.pts, now);
    return 0u;
}

static uint32_t hk_output_format(Client *self, void *md) {
    O2nMovieDec *const d = dec_of(self);
    if (!d || !md) return d ? O2N_MV_BAD_ARG : O2N_MV_NO_IMPL;
    md_describe(d, md);
    TRACE(d, CALL_FORMAT, "GetOutputFormat");
    return 0u;
}

/* All output buffers have the one format. */
static uint32_t hk_output_format_of(Client *self, int32_t i, void *md) {
    O2nMovieDec *const d = dec_of(self);
    if (!d || !md) return d ? O2N_MV_BAD_ARG : O2N_MV_NO_IMPL;
    md_describe(d, md);
    TRACE(d, CALL_FORMAT_OF, "GetOutputBufferFormat index %d", i);
    return 0u;
}

static uint32_t hk_output_size(Client *self, int32_t *bytes, int32_t *mode) {
    O2nMovieDec *const d = dec_of(self);
    if (!d) return O2N_MV_NO_IMPL;
    if (!bytes || !mode) return O2N_MV_BAD_ARG;
    const MvSize s = mv_size(d);
    *mode = d->mode;
    *bytes = (int32_t)o2n_nv12_bytes(s.w, s.h).all;
    TRACE(d, CALL_SIZE, "GetOutputBufferSize -> %d (%d x %d)", *bytes, s.w, s.h);
    return 0u;
}

/* The NV12 picture of output buffer i, `need` bytes. NULL: nothing was decoded
   for it. */
static const uint8_t *picture_of(const O2nMovieDec *d, int32_t i, size_t need) {
    return d->core.out[i].pic && d->pic[i].cap >= need ? d->pic[i].at : NULL;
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
    if (!o2n_movie_room(&d->rgba, (uint32_t)w * (uint32_t)h * 4u)) {
        if (mv_first(d, MV_TOLD_NO_RGBA))
            MV_ERR(d, "no memory for a %d x %d RGBA picture", w, h);
        return false;
    }
    const uint64_t begin = vpx_now();
    o2n_nv12_to_rgba(nv12, s.w, s.h, d->rgba.at, w, h,
                     d->colours.bt709 ? O2N_YUV_BT709 : O2N_YUV_BT601, d->colours.full, bgr);
    const uint64_t converted = vpx_now();
    const uint32_t rc = o2n_nvn_movie_write(t->tex, d->rgba.at, w, h);
    const uint64_t upload = vpx_now() - converted;
    d->shown.frames++;
    d->shown.convert += converted - begin;
    d->shown.upload += upload;
    if (d->shown.upload_max < upload) d->shown.upload_max = upload;
    us[0] = (converted - begin) / 1000u;
    us[1] = upload / 1000u;
    if (rc && mv_first(d, MV_TOLD_WRITE))
        MV_ERR(d, "writing the frame into texture %p: 0x%x", t->tex, rc);
    return true;
}

/* The client may wait for this before it uses the picture. */
static void target_signal(O2nMovieDec *d, const void *buf) {
    if (!g_sdk[SDK_buf_nvn_sync]) return;
    void *const sync = SDK(buf_nvn_sync, void *, const void *)(buf);
    if (sync && o2n_nvn_movie_signal(sync) && mv_first(d, MV_TOLD_SYNC))
        MV_ERR(d, "the runtime does not know the sync %p of the output buffer; the client may "
               "wait for it", sync);
}

/* Both give the picture of output i to the client. False: its buffer will not do. */
static bool output_to_texture(O2nMovieDec *d, int32_t i, const void *buf) {
    Target t;
    if (!target_of(d, buf, &t)) return false;
    const bool bgr = target_bgr(d, t.format);
    const MvSize s = mv_size(d);
    const uint8_t *const nv12 = picture_of(d, i, o2n_nv12_bytes(s.w, s.h).all);
    uint64_t us[2] = {0, 0};
    if (nv12 && !target_draw(d, nv12, &t, bgr, us)) return false;
    target_signal(d, buf);
    TRACE(d, CALL_OUTPUT, "GetOutputBuffer index %d -> texture %p (%d x %d, format 0x%x)%s, to "
          "RGBA %lu us, upload %lu us", i, t.tex, t.w, t.h, t.format,
          nv12 ? "" : " (nothing was decoded for it, and nothing written)", (unsigned long)us[0],
          (unsigned long)us[1]);
    /* Buffers shown before are free now, which the worker may wait for. */
    o2n_mv_shown(mv_enter(d), i);
    if (mv_leave(d)) vpx_ring(&g_o2n_movie.worker.work);
    return true;
}

/* Copied for the CPU; black when nothing was decoded for it. */
static bool output_to_memory(O2nMovieDec *d, int32_t i, void *buf) {
    buffer_used(buf, 0);
    const Memory m = buffer_memory(buf);
    const MvSize s = mv_size(d);
    const O2nNv12Bytes need = o2n_nv12_bytes(s.w, s.h);
    const bool fits = m.at && m.size >= need.all;
    if (fits) {
        const uint8_t *const nv12 = picture_of(d, i, need.all);
        if (nv12) {
            memcpy(m.at, nv12, need.all);
        } else {
            memset(m.at, 16, need.luma);
            memset(m.at + need.luma, 128, need.all - need.luma);
        }
        buffer_used(buf, need.all);
        TRACE(d, CALL_OUTPUT, "GetOutputBuffer index %d -> %lu bytes%s", i,
              (unsigned long)need.all, nv12 ? "" : " (black frame)");
    } else if (mv_first(d, MV_TOLD_SMALL)) {
        MV_ERR(d, "a frame needs %lu bytes, the client's output buffer has %lu",
               (unsigned long)need.all, (unsigned long)m.size);
    }
    return fits;
}

static uint32_t hk_output_buffer(Client *self, int32_t i, void *buf) {
    O2nMovieDec *const d = dec_of(self);
    if (!d) return O2N_MV_NO_IMPL;
    const bool known = i >= 0 && i < d->core.nout;
    const bool given = known && buf &&
                       (d->mode == MV_INTO_TEXTURE ? output_to_texture(d, i, buf)
                                                   : output_to_memory(d, i, buf));
    return given ? 0u : O2N_MV_BAD_ARG;
}

static uint32_t hk_output_and_format(Client *self, int32_t i, void *buf, void *md) {
    const O2nMovieDec *const d = dec_of(self);
    if (d && md) md_describe(d, md);
    return hk_output_buffer(self, i, buf);
}

static uint32_t hk_output_release(Client *self, int32_t i) {
    O2nMovieDec *const d = dec_of(self);
    if (!d) return O2N_MV_NO_IMPL;
    if (i < 0 || i >= d->core.nout) return O2N_MV_BAD_ARG;
    const bool held = o2n_mv_release(mv_enter(d), i);
    const bool work = mv_leave(d);
    TRACE(d, CALL_RELEASE, "ReleaseOutputBufferIndex %d%s", i,
          held ? "" : " (not held: nothing to release)");
    if (work) vpx_ring(&g_o2n_movie.worker.work);
    return 0u;
}

static uint32_t hk_last_error(Client *self) {
    (void)self;
    return 0u;
}

/* --- hooking --------------------------------------------------------------- */

/* A method of the class, by its mangled name. */
#define METHOD(name, fn) { "_ZN5movie7Decoder" name, FN(fn) }
static const O2nHookDef k_methods[] = {
    METHOD("C2ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi", hk_ctor),
    METHOD("D2Ev", hk_dtor),
    METHOD("9ConfigureEPNS_9MediaDataE", hk_configure),
    METHOD("20RegisterClientEventsEPNS_13DecoderEventsE", hk_events),
    METHOD("5StartEv", hk_start),
    METHOD("4StopEv", hk_stop),
    METHOD("5ResetEv", hk_reset),
    METHOD("5FlushEv", hk_flush),
    METHOD("23AcquireInputBufferIndexEPiS1_", hk_input_index),
    METHOD("14GetInputBufferEiPNS_6BufferE", hk_input_buffer),
    METHOD("24SendInputBufferForDecodeEiiilj", hk_input_send),
    METHOD("24AcquireOutputBufferIndexEPiPlPjS1_", hk_output_index),
    METHOD("15GetOutputFormatEPNS_9MediaDataE", hk_output_format),
    METHOD("21GetOutputBufferFormatEiPNS_9MediaDataE", hk_output_format_of),
    METHOD("19GetOutputBufferSizeEPiS1_", hk_output_size),
    METHOD("15GetOutputBufferEiPNS_6BufferE", hk_output_buffer),
    METHOD("15GetOutputBufferEiPNS_6BufferEPNS_9MediaDataE", hk_output_and_format),
    METHOD("24ReleaseOutputBufferIndexEi", hk_output_release),
    METHOD("12GetLastErrorEv", hk_last_error),
};

/* What these call, functions and the class's table, and where each goes. */
#define NEEDS(symbol, field, ...) \
    { .name = symbol, .off = SDK_##field * sizeof(g_sdk[0]), ##__VA_ARGS__ }
static const O2nHookSym k_needs[] = {
    NEEDS("_ZTVN5movie7DecoderE", vtable, .object = true),
    NEEDS("_ZN2nn2os11SignalEventEPNS0_9EventTypeE", signal_event),
    NEEDS("_ZN2nn2os12CreateThreadEPNS0_10ThreadTypeEPFvPvES3_S3_mi", create_thread),
    NEEDS("_ZN2nn2os11StartThreadEPNS0_10ThreadTypeE", start_thread),
    NEEDS("_ZN2nn2os13SetThreadNameEPNS0_10ThreadTypeEPKc", set_thread_name, .optional = true),
    NEEDS("_ZN5movie6Buffer18SetDataAndCapacityEPvm", buf_set_data),
    NEEDS("_ZN5movie6Buffer8SetRangeEii", buf_set_range),
    NEEDS("_ZNK5movie6Buffer4DataEv", buf_data),
    NEEDS("_ZNK5movie6Buffer8CapacityEv", buf_capacity),
    NEEDS("_ZNK5movie6Buffer10GetNvnSyncEv", buf_nvn_sync, .optional = true),
    NEEDS("_ZN5movie9MediaData8SetInt32EPKci", md_set_i32),
    NEEDS("_ZN5movie9MediaData7SetRectEPKciiii", md_set_rect),
    NEEDS("_ZNK5movie9MediaData9FindInt32EPKcPi", md_find_i32),
};

const O2nPlayer g_o2n_movie_player = {
    .hooks = k_methods, .hook_count = O2N_ARRAY_SIZE(k_methods),
    .needs = k_needs, .need_count = O2N_ARRAY_SIZE(k_needs),
    .sdk = g_sdk, .start = o2n_movie_start};
