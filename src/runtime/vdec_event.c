/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The events and sync handles a player waits on for nn::codec's decoder.

   An application may make no kernel events on a Switch 1 (its limit is 0), so
   the events are the SDK's in-process ones, which only a thread that nn::os
   knows may set. In a call of the game that is its own thread. What the
   worker finishes is set by the notifier, made with nn::os::CreateThread
   before the first event. Every set and clear is under g_vd.lk, and the
   notifier takes the state of that moment, so it never undoes a newer one. */

#include <string.h>
#include <switch.h>

#include "o2n/log.h"
#include "vdec_priv.h"

/* nn::os, as the SDK defines them. */
typedef uint32_t (*MakeEvent)(void *ev, int clear_mode, bool interprocess);
typedef void (*OnEvent)(void *ev);
typedef bool (*TryWaitEvent)(void *ev);
typedef void (*MakeHolder)(void *holder, void *ev);
typedef uint32_t (*MakeThread)(void *type, void (*fn)(void *), void *arg, void *stack,
                               size_t size, int prio);
typedef void (*StartThread)(void *type);
typedef void (*NameThread)(void *type, const char *name);

#define CLEAR_MANUAL 0      /* EventClearMode_ManualClear: a look leaves it set */
#define NOTIFIER_PRIORITY 10 /* nn::os's; 16 is its default */

bool vd_event_make(void *ev, const char *what)
{
    const uint32_t rc = ((MakeEvent)g_vd.sdk[VD_SDK_create_system_event])(ev, CLEAR_MANUAL, false);
    if (rc) {
        O2N_ERR("vdec: %s: nn::os::CreateSystemEvent failed (0x%x)", what, rc);
    }
    return !rc;
}

void vd_event_set(void *ev, int what)
{
    if (ev && what != O2N_VD_EV_KEEP) {
        ((OnEvent)(what == O2N_VD_EV_SIGNAL ? g_vd.sdk[VD_SDK_signal_system_event]
                                            : g_vd.sdk[VD_SDK_clear_system_event]))(ev);
    }
}

bool vd_event_dec(VdDec *d, int ev, bool sdk)
{
    const bool left = ev != O2N_VD_EV_KEEP && !sdk;
    if (ev != O2N_VD_EV_KEEP) { /* what was left before is out of date */
        d->ev_left = left ? ev : O2N_VD_EV_KEEP;
    }
    if (sdk) {
        vd_event_set(d->event, ev);
    }
    return left;
}

/* --- sync point events ------------------------------------------------------- */

/* nn::syncpt's event object: the SDK's event first, which the game waits for, and
   behind what that may take our part of it. */
typedef struct {
    uint8_t event[0x40];
    uint32_t magic;
    bool armed; /* it waits for the picture of `want`, */
    bool due;   /* which came: the notifier has to set the event */
    VdSync want;
} SyncPoint;
#define SPT_MAGIC 0x5456324Fu /* "O2VT" */

/* Those that are armed or due. */
static SyncPoint *g_armed[64];
enum { ARMED_MAX = sizeof(g_armed) / sizeof(g_armed[0]) };

/* Off the list; what the worker left to be set is dropped. */
static void disarm(SyncPoint *e)
{
    for (uint32_t k = 0; k < ARMED_MAX; k++) {
        if (g_armed[k] == e) {
            g_armed[k] = NULL;
        }
    }
    e->armed = e->due = false;
}

static void fire(SyncPoint *e)
{
    disarm(e);
    vd_event_set(e, O2N_VD_EV_SIGNAL);
}

bool vd_event_filled(const VdDec *d, uint32_t buffer, bool sdk)
{
    bool left = false;
    for (uint32_t k = 0; k < ARMED_MAX; k++) {
        SyncPoint *e = g_armed[k];
        if (!e || !e->armed || e->want.key != d->key || e->want.ticket.buf != buffer ||
            !o2n_vd_reached(&d->core, e->want.ticket)) {
            continue;
        }
        if (sdk) {
            fire(e);
        } else {
            e->armed = false;
            e->due = left = true;
        }
    }
    return left;
}

/* Its pictures will not come, and a handle of a decoder that is gone counts as
   reached. */
void vd_event_dec_gone(const VdDec *d)
{
    for (uint32_t k = 0; k < ARMED_MAX; k++) {
        if (g_armed[k] && g_armed[k]->want.key == d->key) {
            fire(g_armed[k]);
        }
    }
}

/* As above, for a handle of a buffer that is unregistered: nothing can fill it. */
void vd_event_buffer_gone(const VdDec *d, uint32_t buffer)
{
    for (uint32_t k = 0; k < ARMED_MAX; k++) {
        SyncPoint *e = g_armed[k];
        if (e && e->want.key == d->key && e->want.ticket.buf == buffer) {
            fire(e);
        }
    }
}

/* --- the notifier ------------------------------------------------------------- */

static void notifier_main(void *arg)
{
    O2N_INFO("vdec: event notifier running");
    for (;;) {
        const uint32_t heard = vpx_heard(&g_vd.notifier);
        vd_hold();
        for (VdDec *d = g_vd.dec; d < g_vd.dec + VD_MAX_DEC; d++) {
            if (d->key) {
                vd_event_dec(d, d->ev_left, true);
            }
        }
        for (uint32_t k = 0; k < ARMED_MAX; k++) {
            if (g_armed[k] && g_armed[k]->due) {
                fire(g_armed[k]);
            }
        }
        vd_leave();
        vpx_sleep(&g_vd.notifier, heard);
    }
}

static bool notifier_make(void)
{
    /* nn::os's ThreadType has 0x1c0 bytes. CreateThread maps the stack
       elsewhere, and its own pages are not accessible then: whole pages. */
    static uint8_t type[0x400] __attribute__((aligned(16)));
    static uint8_t stack[0x8000] __attribute__((aligned(0x1000)));
    const uint32_t rc = ((MakeThread)g_vd.sdk[VD_SDK_create_thread])(type, notifier_main, NULL, stack,
                                                            sizeof(stack), NOTIFIER_PRIORITY);
    if (rc) {
        O2N_ERR("vdec: nn::os::CreateThread for the event notifier: 0x%x; no decoder "
                "or sync point event can be made",
                rc);
        return false;
    }
    if (g_vd.sdk[VD_SDK_set_thread_name]) {
        ((NameThread)g_vd.sdk[VD_SDK_set_thread_name])(type, "o2n.VdecEvents");
    }
    ((StartThread)g_vd.sdk[VD_SDK_start_thread])(type);
    O2N_INFO("vdec: event notifier thread made (nn::os priority %d)", NOTIFIER_PRIORITY);
    return true;
}

bool vd_events_up(void)
{
    enum { NONE, MAKING, UP, FAILED };
    static uint32_t state;
    uint32_t is = NONE;
    if (__atomic_compare_exchange_n(&state, &is, MAKING, false, __ATOMIC_ACQ_REL,
                                    __ATOMIC_ACQUIRE)) {
        is = notifier_make() ? UP : FAILED;
        __atomic_store_n(&state, is, __ATOMIC_RELEASE);
    }
    while (is == MAKING) { /* another thread is */
        svcSleepThread(100000);
        is = __atomic_load_n(&state, __ATOMIC_ACQUIRE);
    }
    return is == UP;
}

/* --- sync handles --------------------------------------------------------------- */

typedef enum { WAITING, REACHED, FOREIGN } Sync;

static Sync sync_state(const VdSync *s)
{
    if (s->magic != VD_SYNC_MAGIC) {
        return s->magic || s->key ? FOREIGN : REACHED; /* an empty one is reached */
    }
    const uint32_t k = (s->key & 0xff) - 1;
    if (k >= VD_MAX_DEC || g_vd.dec[k].key != s->key) {
        return REACHED;
    }
    const O2nVdCore *c = &g_vd.dec[k].core;
    const bool gone = s->ticket.buf < O2N_VD_BUFS && !c->buf[s->ticket.buf].reg;
    return gone || o2n_vd_reached(c, s->ticket) ? REACHED : WAITING;
}

static void tell_foreign(const VdSync *s)
{
    if (vd_once(VD_ONCE_FOREIGN_SYNC)) {
        O2N_ERR("vdec: a sync handle the runtime did not make (%08x %08x %08x %08x): taken as "
                "reached",
                s->magic, s->key, s->ticket.buf, s->ticket.gen);
    }
}

bool vd_sync_trywait(const VdSync *s)
{
    vd_hold();
    const Sync is = sync_state(s);
    vd_leave();
    if (is == FOREIGN) {
        tell_foreign(s);
    }
    return is != WAITING;
}

#define LOOK_NS 1000000
#define LOOKS_LATE 5000 /* 5 s or a little more: worth a line */

/* With no limit, as the SDK's: a player that goes on without its picture shows a
   wrong one. */
void vd_sync_wait(const VdSync *s)
{
    for (uint32_t looks = 1; !vd_sync_trywait(s); looks++) {
        if (looks == LOOKS_LATE) {
            O2N_ERR("vdec: decoder %u: the game waits for the picture of buffer %u since 5 s; "
                    "none comes after a Stop or Flush until new packets do",
                    s->key & 0xff, s->ticket.buf);
        }
        svcSleepThread(LOOK_NS);
    }
}

bool vd_sync_timedwait(const VdSync *s, int64_t ns)
{
    while (!vd_sync_trywait(s)) {
        if (ns <= 0) {
            return false;
        }
        svcSleepThread(ns < LOOK_NS ? ns : LOOK_NS);
        ns -= LOOK_NS;
    }
    return true;
}

/* --- nn::syncpt::sdk --------------------------------------------------------------- */

uint32_t vd_spt_create(void *event)
{
    SyncPoint *e = event;
    if (!e || !vd_events_up()) {
        return O2N_VD_RC_BAD_ARG;
    }
    memset(e, 0, sizeof(*e));
    if (!vd_event_make(e, "a sync point event")) {
        return O2N_VD_RC_BAD_ARG;
    }
    e->magic = SPT_MAGIC;
    return 0;
}

void vd_spt_holder(void *holder, void *e)
{
    ((MakeHolder)g_vd.sdk[VD_SDK_holder_system_event])(holder, e);
}

/* On the armed list, if that has room. */
static bool arm(SyncPoint *e)
{
    uint32_t k = 0;
    while (k < ARMED_MAX && g_armed[k]) {
        k++;
    }
    if (k < ARMED_MAX) {
        g_armed[k] = e;
        e->armed = true;
    }
    return k < ARMED_MAX;
}

uint32_t vd_spt_request(void *event, const VdSync *want)
{
    SyncPoint *e = event;
    if (e->magic != SPT_MAGIC) {
        return vd_refuse(VD_ONCE_SPT_FOREIGN,
                         "RequestSyncPointEvent on an event the runtime did not make");
    }
    vd_hold();
    disarm(e);
    e->want = *want;
    const Sync is = sync_state(want);
    const bool armed = is == WAITING && arm(e);
    vd_event_set(e, armed ? O2N_VD_EV_CLEAR : O2N_VD_EV_SIGNAL);
    vd_leave();
    if (is == FOREIGN) {
        tell_foreign(want);
    }
    if (is == WAITING && !armed && vd_once(VD_ONCE_SPT_FULL)) {
        O2N_ERR("vdec: more than %u sync point events armed at once: signalled at once",
                ARMED_MAX);
    }
    return 0;
}

void vd_spt_cancel(void *event)
{
    SyncPoint *e = event;
    if (e->magic == SPT_MAGIC) {
        vd_hold();
        disarm(e);
        vd_event_set(e, O2N_VD_EV_CLEAR);
        vd_leave();
    }
}

bool vd_spt_trywait(const void *e)
{
    return ((TryWaitEvent)g_vd.sdk[VD_SDK_trywait_system_event])((void *)(uintptr_t)e);
}

void vd_spt_destroy(void *event)
{
    SyncPoint *e = event;
    if (e->magic == SPT_MAGIC) {
        vd_hold();
        disarm(e);
        vd_leave();
        ((OnEvent)g_vd.sdk[VD_SDK_destroy_system_event])(e);
        e->magic = 0;
    }
}
