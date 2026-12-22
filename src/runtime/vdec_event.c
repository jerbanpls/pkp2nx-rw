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
    const uint32_t rc = ((MakeEvent)g_vd.sdk.create_system_event)(ev, CLEAR_MANUAL, false);
    if (rc) {
        O2N_ERR("vdec: %s: nn::os::CreateSystemEvent failed (0x%x)", what, rc);
    }
    return !rc;
}

void vd_event_set(void *ev, int what)
{
    if (ev && what != O2N_VD_EV_KEEP) {
        ((OnEvent)(what == O2N_VD_EV_SIGNAL ? g_vd.sdk.signal_system_event
                                            : g_vd.sdk.clear_system_event))(ev);
    }
}

bool vd_event_dec(VdDec *d, int ev, bool sdk)
{
    if (ev == O2N_VD_EV_KEEP) {
        return false;
    }
    d->ev_pend = !sdk;
    if (sdk) {
        vd_event_set(d->event, ev);
    } else {
        d->ev_want = ev;
    }
    return !sdk;
}

/* --- sync point events ------------------------------------------------------- */

/* A sync point event: the SDK's event, and at VD_SPT_OFF our part of it. It is
   on the armed list (g_vd.spt) until its picture is there and it is set. */
static VdSpt *part(void *e)
{
    return (VdSpt *)((uint8_t *)e + VD_SPT_OFF);
}

static void disarm(void *e)
{
    for (uint32_t k = 0; k < VD_MAX_SPT; k++) {
        if (g_vd.spt[k] == e) {
            g_vd.spt[k] = NULL;
        }
    }
    part(e)->armed = 0;
    part(e)->sig = 0; /* left by the worker, not set yet: dropped */
}

static void fire(uint32_t at)
{
    void *e = g_vd.spt[at];
    g_vd.spt[at] = NULL;
    part(e)->armed = 0;
    part(e)->sig = 0;
    vd_event_set(e, O2N_VD_EV_SIGNAL);
}

bool vd_event_filled(const VdDec *d, uint32_t buffer, bool sdk)
{
    bool left = false;
    for (uint32_t k = 0; k < VD_MAX_SPT; k++) {
        VdSpt *s = g_vd.spt[k] ? part(g_vd.spt[k]) : NULL;
        if (!s || !s->armed || s->want[1] != d->key || s->want[2] != buffer ||
            !o2n_vd_sync_reached(&d->c, buffer, s->want[3])) {
            continue;
        }
        if (sdk) {
            fire(k);
        } else {
            s->armed = 0;
            s->sig = 1;
            left = true;
        }
    }
    return left;
}

/* Its pictures will not come, and a handle of a decoder that is gone counts as
   reached. */
void vd_event_dec_gone(const VdDec *d)
{
    for (uint32_t k = 0; k < VD_MAX_SPT; k++) {
        if (g_vd.spt[k] && part(g_vd.spt[k])->want[1] == d->key) {
            fire(k);
        }
    }
}

/* --- the notifier ------------------------------------------------------------- */

void vd_wake_notifier(void)
{
    __atomic_add_fetch(&g_vd.nseq, 1, __ATOMIC_RELEASE);
    svcSignalToAddress(&g_vd.nseq, SignalType_Signal, 0, -1);
}

static void notifier_main(void *arg)
{
    O2N_INFO("vdec: event notifier running");
    for (;;) {
        const uint32_t seen = __atomic_load_n(&g_vd.nseq, __ATOMIC_ACQUIRE);
        o2n_spin_lock(&g_vd.lk);
        for (uint32_t k = 0; k < VD_MAX_DEC; k++) {
            VdDec *d = &g_vd.dec[k];
            if (d->key && d->ev_pend) {
                vd_event_dec(d, d->ev_want, true);
            }
        }
        for (uint32_t k = 0; k < VD_MAX_SPT; k++) {
            if (g_vd.spt[k] && part(g_vd.spt[k])->sig) {
                fire(k);
            }
        }
        o2n_spin_unlock(&g_vd.lk);
        svcWaitForAddress(&g_vd.nseq, ArbitrationType_WaitIfEqual, (s32)seen, -1);
    }
}

static bool notifier_make(void)
{
    /* nn::os's ThreadType has 0x1c0 bytes. CreateThread maps the stack
       elsewhere, and its own pages are not accessible then: whole pages. */
    static uint8_t type[0x400] __attribute__((aligned(16)));
    static uint8_t stack[0x8000] __attribute__((aligned(0x1000)));
    const uint32_t rc = ((MakeThread)g_vd.sdk.create_thread)(type, notifier_main, NULL, stack,
                                                            sizeof(stack), NOTIFIER_PRIORITY);
    if (rc) {
        O2N_ERR("vdec: nn::os::CreateThread for the event notifier: 0x%x; no decoder "
                "or sync point event can be made",
                rc);
        return false;
    }
    if (g_vd.sdk.set_thread_name) {
        ((NameThread)g_vd.sdk.set_thread_name)(type, "o2n.VdecEvents");
    }
    ((StartThread)g_vd.sdk.start_thread)(type);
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
    if (s->w[0] != VD_SYNC_MAGIC) {
        return s->w[0] || s->w[1] ? FOREIGN : REACHED; /* an empty one is reached */
    }
    const uint32_t k = (s->w[1] & 0xff) - 1;
    if (k >= VD_MAX_DEC || g_vd.dec[k].key != s->w[1]) {
        return REACHED;
    }
    return o2n_vd_sync_reached(&g_vd.dec[k].c, s->w[2], s->w[3]) ? REACHED : WAITING;
}

static void tell_foreign(const VdSync *s)
{
    if (vd_once(VD_ONCE_FOREIGN_SYNC)) {
        O2N_ERR("vdec: a sync handle the runtime did not make (%08x %08x %08x %08x): taken as "
                "reached",
                s->w[0], s->w[1], s->w[2], s->w[3]);
    }
}

bool vd_sync_trywait(const VdSync *s)
{
    o2n_spin_lock(&g_vd.lk);
    const Sync is = sync_state(s);
    o2n_spin_unlock(&g_vd.lk);
    if (is == FOREIGN) {
        tell_foreign(s);
    }
    return is != WAITING;
}

#define LOOK_NS 1000000

void vd_sync_wait(const VdSync *s)
{
    while (!vd_sync_trywait(s)) {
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

uint32_t vd_spt_create(void *e)
{
    if (!e || !vd_events_up()) {
        return O2N_VD_RC_BAD_ARG;
    }
    memset(e, 0, VD_SPT_OFF + sizeof(VdSpt));
    if (!vd_event_make(e, "a sync point event")) {
        return O2N_VD_RC_BAD_ARG;
    }
    part(e)->magic = VD_SPT_MAGIC;
    return 0;
}

void vd_spt_holder(void *holder, void *e)
{
    ((MakeHolder)g_vd.sdk.holder_system_event)(holder, e);
}

uint32_t vd_spt_request(void *e, const VdSync *want)
{
    VdSpt *s = part(e);
    if (s->magic != VD_SPT_MAGIC) {
        if (vd_once(VD_ONCE_SPT_FOREIGN)) {
            O2N_ERR("vdec: RequestSyncPointEvent on an event the runtime did not make");
        }
        return O2N_VD_RC_BAD_ARG;
    }
    uint32_t k = 0;
    o2n_spin_lock(&g_vd.lk);
    disarm(e);
    memcpy(s->want, want->w, sizeof(s->want));
    const Sync is = sync_state(want);
    if (is == WAITING) {
        while (k < VD_MAX_SPT && g_vd.spt[k]) {
            k++;
        }
    }
    const bool full = k == VD_MAX_SPT;
    if (is == WAITING && !full) {
        g_vd.spt[k] = e;
        s->armed = 1;
        vd_event_set(e, O2N_VD_EV_CLEAR);
    } else {
        vd_event_set(e, O2N_VD_EV_SIGNAL);
    }
    o2n_spin_unlock(&g_vd.lk);
    if (is == FOREIGN) {
        tell_foreign(want);
    }
    if (full && vd_once(VD_ONCE_SPT_FULL)) {
        O2N_ERR("vdec: more than %u sync point events armed at once: signalled at once",
                VD_MAX_SPT);
    }
    return 0;
}

void vd_spt_cancel(void *e)
{
    if (part(e)->magic != VD_SPT_MAGIC) {
        return;
    }
    o2n_spin_lock(&g_vd.lk);
    disarm(e);
    vd_event_set(e, O2N_VD_EV_CLEAR);
    o2n_spin_unlock(&g_vd.lk);
}

bool vd_spt_trywait(const void *e)
{
    return ((TryWaitEvent)g_vd.sdk.trywait_system_event)((void *)(uintptr_t)e);
}

void vd_spt_destroy(void *e)
{
    if (part(e)->magic != VD_SPT_MAGIC) {
        return;
    }
    o2n_spin_lock(&g_vd.lk);
    disarm(e);
    o2n_spin_unlock(&g_vd.lk);
    ((OnEvent)g_vd.sdk.destroy_system_event)(e);
    part(e)->magic = 0;
}
