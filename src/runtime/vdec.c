/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include <string.h>
#include <switch.h>

#include "o2n/log.h"
#include "o2n/util.h"
#include "o2n/yuv.h"
#include "vdec_priv.h"

#define VD_CLEAR_MANUAL  0
#define VD_PACKET_MAX    (16u << 20)
#define VD_REQ_WAIT_NS   1000000000ll
#define VD_NOTIFIER_PRIO 10

typedef uint32_t (*CreateEvFn)(void *ev, int mode, bool interprocess);
typedef void (*EventFn)(void *ev);
typedef uint32_t (*ThreadFn)(void *tt, void (*fn)(void *), void *arg,
                             void *stack, size_t size, int prio);
typedef void (*StartFn)(void *tt);
typedef void (*NameFn)(void *tt, const char *name);
typedef void (*HolderFn)(void *holder, void *ev);
typedef bool (*TryWaitFn)(void *ev);

typedef struct {
    uint32_t w[4];
} VdSync;

typedef struct {
    uint32_t magic;
    uint16_t w, h;
    uint32_t fmt, mode;
    uint8_t pad[48];
} VdPref;

_Static_assert(sizeof(VdPref) == 64, "VideoDecoderImagePreference is 64 bytes");

enum {
    ONCE_UNSUPPORTED = 1u << 0,
    ONCE_ENCRYPTED   = 1u << 1,
    ONCE_FOREIGN_SYNC = 1u << 2,
    ONCE_HDR         = 1u << 3,
    ONCE_NATIVE      = 1u << 4,
    ONCE_ALIAS       = 1u << 5,
    ONCE_REGION      = 1u << 6,
    ONCE_RGBA_REGION = 1u << 7,
    ONCE_SPT_FULL    = 1u << 8,
    ONCE_SPT_FOREIGN = 1u << 9,
    ONCE_PREF        = 1u << 10,
    ONCE_FIFO        = 1u << 11,
    ONCE_NO_WORKER   = 1u << 12
};

VdState g_vd = { .lk = O2N_SPIN_INIT };

static const char *const k_codec[] = { "VP8", "VP9", "H.264", "AV1" };
static uint32_t g_once;
static _Alignas(16) uint8_t g_nt_thread[0x400];
static _Alignas(0x1000) uint8_t g_nt_stack[0x8000];
static uint32_t g_nt_state;

static bool once(uint32_t bit) {
    return !(__atomic_fetch_or(&g_once, bit, __ATOMIC_RELAXED) & bit);
}

void o2n_vdec_set_sdk(const O2nVdecSdk *sdk) {
    g_vd.sdk = *sdk;
}

void vd_wake_worker(void) {
    __atomic_add_fetch(&g_vd.work, 1u, __ATOMIC_RELEASE);
    svcSignalToAddress(&g_vd.work, SignalType_Signal, 0, -1);
}

void vd_wake_notifier(void) {
    __atomic_add_fetch(&g_vd.nseq, 1u, __ATOMIC_RELEASE);
    svcSignalToAddress(&g_vd.nseq, SignalType_Signal, 0, -1);
}

static bool event_make(void *ev, const char *what) {
    uint32_t rc = ((CreateEvFn)(uintptr_t)g_vd.sdk.create_system_event)(ev, VD_CLEAR_MANUAL, false);
    if (rc) {
        O2N_ERR("vdec: %s: nn::os::CreateSystemEvent failed (0x%x)", what, rc);
        return false;
    }
    return true;
}

static void event_do(void *ev, int what) {
    if (!ev) return;
    if (what == O2N_VD_EV_SIGNAL)
        ((EventFn)(uintptr_t)g_vd.sdk.signal_system_event)(ev);
    else if (what == O2N_VD_EV_CLEAR)
        ((EventFn)(uintptr_t)g_vd.sdk.clear_system_event)(ev);
}

static VdDec *dec_of(void *t) {
    if (!t) return NULL;
    const VdTypeHead *hd = (const VdTypeHead *)t;
    if (hd->magic != VD_MAGIC) return NULL;
    uint32_t k = (hd->key & 0xFFu) - 1u;
    if (k >= VD_MAX_DEC) return NULL;
    VdDec *d = &g_vd.dec[k];
    return (d->key == hd->key && !d->quit) ? d : NULL;
}

static uint32_t pool_of(const void *t) {
    if (!t) return 0u;
    const VdTypeHead *hd = (const VdTypeHead *)t;
    if (hd->magic != VD_MAGIC || hd->key < 1u || hd->key > VD_MAX_POOL) return 0u;
    const VdPool *p = &g_vd.pool[hd->key - 1u];
    return (p->magic == VD_MAGIC && p->type == t) ? hd->key : 0u;
}

static VdSpt *spt_of(void *e) {
    return (VdSpt *)((uint8_t *)e + VD_SPT_OFF);
}

static void spt_unarm(void *e) {
    for (int k = 0; k < VD_MAX_SPT; k++) {
        if (g_vd.spt[k] == e) g_vd.spt[k] = NULL;
    }
    VdSpt *s = spt_of(e);
    s->armed = 0u;
    s->sig = 0u;
}

static bool dec_event(VdDec *d, int ev, bool sdk) {
    if (ev == O2N_VD_EV_KEEP) return false;
    if (sdk) {
        event_do(d->event, ev);
        d->ev_pend = false;
        return false;
    }
    d->ev_want = ev;
    d->ev_pend = true;
    return true;
}

static void notify_pending(void) {
    for (int k = 0; k < VD_MAX_DEC; k++) {
        VdDec *d = &g_vd.dec[k];
        if (d->key && d->ev_pend) {
            d->ev_pend = false;
            event_do(d->event, d->ev_want);
        }
    }
    for (int k = 0; k < VD_MAX_SPT; k++) {
        void *e = g_vd.spt[k];
        if (e && spt_of(e)->sig) {
            spt_of(e)->sig = 0u;
            g_vd.spt[k] = NULL;
            event_do(e, O2N_VD_EV_SIGNAL);
        }
    }
}

static void notifier_main(void *arg) {
    (void)arg;
    O2N_INFO("vdec: event notifier running");
    for (;;) {
        uint32_t seq = __atomic_load_n(&g_vd.nseq, __ATOMIC_ACQUIRE);
        o2n_spin_lock(&g_vd.lk);
        notify_pending();
        o2n_spin_unlock(&g_vd.lk);
        svcWaitForAddress(&g_vd.nseq, ArbitrationType_WaitIfEqual, (s32)seq, -1);
    }
}

static bool notifier_up(void) {
    uint32_t st = __atomic_load_n(&g_nt_state, __ATOMIC_ACQUIRE);
    if (st == 0u) {
        uint32_t zero = 0u;
        if (__atomic_compare_exchange_n(&g_nt_state, &zero, 1u, false,
                                        __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            uint32_t rc = ((ThreadFn)(uintptr_t)g_vd.sdk.create_thread)(
                g_nt_thread, notifier_main, NULL, g_nt_stack, sizeof(g_nt_stack), VD_NOTIFIER_PRIO);
            if (rc == 0u) {
                if (g_vd.sdk.set_thread_name)
                    ((NameFn)(uintptr_t)g_vd.sdk.set_thread_name)(g_nt_thread, "o2n.VdecEvents");
                ((StartFn)(uintptr_t)g_vd.sdk.start_thread)(g_nt_thread);
                O2N_INFO("vdec: event notifier thread made (nn::os priority %d)", VD_NOTIFIER_PRIO);
                __atomic_store_n(&g_nt_state, 2u, __ATOMIC_RELEASE);
            } else {
                O2N_ERR("vdec: nn::os::CreateThread for the event notifier: 0x%x; no decoder or sync point event can be made", rc);
                __atomic_store_n(&g_nt_state, 3u, __ATOMIC_RELEASE);
            }
        }
    }
    while ((st = __atomic_load_n(&g_nt_state, __ATOMIC_ACQUIRE)) == 1u)
        svcSleepThread(100000ll);
    return st == 2u;
}

static int sync_state(const VdSync *s) {
    if (s->w[0] != VD_SYNC_MAGIC) return (s->w[0] || s->w[1]) ? -1 : 1;
    uint32_t k = (s->w[1] & 0xFFu) - 1u;
    if (k >= VD_MAX_DEC || g_vd.dec[k].key != s->w[1]) return 1;
    return o2n_vd_sync_reached(&g_vd.dec[k].c, s->w[2], s->w[3]) ? 1 : 0;
}

static void log_foreign_sync(const VdSync *s) {
    if (once(ONCE_FOREIGN_SYNC))
        O2N_ERR("vdec: a sync handle the runtime did not make (%08x %08x %08x %08x): taken as reached",
                s->w[0], s->w[1], s->w[2], s->w[3]);
}

static bool spt_fire(const VdDec *d, uint32_t idx, bool sdk) {
    bool left = false;
    for (int k = 0; k < VD_MAX_SPT; k++) {
        void *e = g_vd.spt[k];
        if (!e) continue;
        VdSpt *s = spt_of(e);
        if (!s->armed || s->want[1] != d->key || s->want[2] != idx) continue;
        if (!o2n_vd_sync_reached(&d->c, idx, s->want[3])) continue;
        s->armed = 0u;
        if (sdk) {
            g_vd.spt[k] = NULL;
            event_do(e, O2N_VD_EV_SIGNAL);
        } else {
            s->sig = 1u;
            left = true;
        }
    }
    return left;
}

bool vd_apply(VdDec *d, const O2nVdFilled *f, const O2nVdDropped *drop, int ev, bool sdk) {
    bool wake = false;
    if (drop) {
        for (uint32_t i = 0; i < drop->n; i++) {
            uint32_t p = drop->pic[i];
            if (p < VD_MAX_FRAMES && g_vd.frm[p].refs > 0u)
                g_vd.frm[p].refs--;
        }
    }
    if (f) {
        for (uint32_t i = 0; i < f->n; i++)
            wake |= spt_fire(d, f->idx[i], sdk);
    }
    wake |= dec_event(d, ev, sdk);
    return wake;
}

static bool request(VdDec *d, uint32_t req, uint32_t slot, uint64_t size) {
    o2n_spin_lock(&d->rq);
    d->req_slot = slot;
    d->req_size = size;
    d->req_ok = 0u;
    __atomic_store_n(&d->req, req, __ATOMIC_RELEASE);
    vd_wake_worker();
    uint32_t waits = 0u;
    uint32_t r;
    while ((r = __atomic_load_n(&d->req, __ATOMIC_ACQUIRE)) != 0u) {
        svcWaitForAddress(&d->req, ArbitrationType_WaitIfEqual, (s32)r, VD_REQ_WAIT_NS);
        if (++waits == 5u && __atomic_load_n(&d->req, __ATOMIC_ACQUIRE) != 0u)
            O2N_ERR("vdec: decoder %u: the worker has not answered request %u for 5 s",
                    (unsigned)(d - g_vd.dec), req);
    }
    bool ok = (__atomic_load_n(&d->req_ok, __ATOMIC_ACQUIRE) != 0u);
    o2n_spin_unlock(&d->rq);
    return ok;
}

static uint32_t hk_video_init(void) { return 0u; }
static uint32_t hk_video_fin(void) { return 0u; }

static uint32_t hk_work(uint64_t *size, uint64_t *align, uint64_t bs, uint16_t w, uint16_t h) {
    (void)bs; (void)w; (void)h;
    if (size) *size = 0x1000ull;
    if (align) *align = 0x1000ull;
    return 0u;
}

static uint32_t dec_init(void *t, int codec, uint16_t w, uint16_t h, uint32_t in, uint32_t out) {
    if (!t) return O2N_VD_RC_BAD_ARG;
    if (!__atomic_load_n(&g_vd.worker_up, __ATOMIC_ACQUIRE)) {
        if (once(ONCE_NO_WORKER))
            O2N_ERR("vdec: the decoder's worker is not running: no %s decoder", k_codec[codec & 3]);
        return O2N_VD_RC_BAD_ARG;
    }
    if (!notifier_up()) return O2N_VD_RC_BAD_ARG;

    o2n_spin_lock(&g_vd.lk);
    VdDec *d = NULL;
    uint32_t idx = 0u;
    for (uint32_t i = 0; i < VD_MAX_DEC; i++) {
        if (!g_vd.dec[i].key && !__atomic_load_n(&g_vd.dec[i].req, __ATOMIC_ACQUIRE)) {
            d = &g_vd.dec[i];
            idx = i;
            break;
        }
    }
    if (!d) {
        o2n_spin_unlock(&g_vd.lk);
        O2N_ERR("vdec: more than %u video decoders at once: no %s decoder",
                (unsigned)VD_MAX_DEC, k_codec[codec & 3]);
        return O2N_VD_RC_BAD_ARG;
    }
    d->gen++;
    uint32_t key = (idx + 1u) | ((d->gen & 0xFFFFFFu) << 8);
    d->key = key;
    d->codec = codec;
    d->w = w;
    d->h = h;
    d->type = t;
    d->event = (uint8_t *)t + VD_EVENT_OFF;
    d->ev_pend = false;
    d->quit = false;
    d->dec_n = d->dec_ns = d->dec_max = d->cvt_ns = d->nopic = 0ull;
    d->props_early = 0u;
    d->once = 0u;
    o2n_vd_init(&d->c);
    o2n_spin_unlock(&g_vd.lk);

    memset(t, 0, VD_EVENT_OFF + 0x30u);
    if (!event_make(d->event, "a decoder's submission-ready event")) {
        o2n_spin_lock(&g_vd.lk);
        d->key = 0u;
        o2n_spin_unlock(&g_vd.lk);
        return O2N_VD_RC_BAD_ARG;
    }

    o2n_spin_lock(&g_vd.lk);
    VdTypeHead hd = { VD_MAGIC, key };
    memcpy(t, &hd, sizeof(hd));
    event_do(d->event, O2N_VD_EV_SIGNAL);
    o2n_spin_unlock(&g_vd.lk);

    O2N_INFO("vdec: %s decoder %u: %ux%u, input format %u, output format %u (libvpx on the runtime's worker)",
             k_codec[codec & 3], idx, (unsigned)w, (unsigned)h, in, out);
    return 0u;
}

static uint32_t hk_init_vp9_work(void *t, void *work, uint64_t wsize, uint64_t bs,
                                 uint16_t w, uint16_t h, uint32_t refs, uint32_t in, uint32_t out) {
    (void)work; (void)wsize; (void)bs; (void)refs;
    return dec_init(t, VD_VP9, w, h, in, out);
}

static uint32_t hk_init_vp9(void *t, uint64_t bs, uint16_t w, uint16_t h,
                            uint32_t refs, uint32_t in, uint32_t out) {
    (void)bs; (void)refs;
    return dec_init(t, VD_VP9, w, h, in, out);
}

static uint32_t hk_init_vp8_work(void *t, void *work, uint64_t wsize, uint64_t bs,
                                 uint16_t w, uint16_t h, uint32_t refs, uint32_t in, uint32_t out) {
    (void)work; (void)wsize; (void)bs; (void)refs;
    return dec_init(t, VD_VP8, w, h, in, out);
}

static uint32_t hk_init_vp8(void *t, uint64_t bs, uint16_t w, uint16_t h,
                            uint32_t refs, uint32_t in, uint32_t out) {
    (void)bs; (void)refs;
    return dec_init(t, VD_VP8, w, h, in, out);
}

static uint32_t hk_init_unsupported(void *t) {
    (void)t;
    if (once(ONCE_UNSUPPORTED))
        O2N_ERR("vdec: an H.264 or AV1 decoder: not served (the runtime decodes VP8 and VP9 only); its movie cannot play");
    return O2N_VD_RC_BAD_ARG;
}

static uint32_t hk_fin(void *t) {
    o2n_spin_lock(&g_vd.lk);
    VdDec *d = dec_of(t);
    if (!d) {
        o2n_spin_unlock(&g_vd.lk);
        return 0u;
    }
    d->quit = true;
    void *ev = d->event;
    for (int k = 0; k < VD_MAX_SPT; k++) {
        void *e = g_vd.spt[k];
        if (!e) continue;
        VdSpt *s = spt_of(e);
        if (s->armed && s->want[1] == d->key) {
            s->armed = 0u;
            g_vd.spt[k] = NULL;
            event_do(e, O2N_VD_EV_SIGNAL);
        }
    }
    o2n_spin_unlock(&g_vd.lk);
    request(d, VD_REQ_FREE, 0u, 0ull);
    ((EventFn)(uintptr_t)g_vd.sdk.destroy_system_event)(ev);
    ((VdTypeHead *)t)->magic = 0u;
    return 0u;
}

static uint32_t hk_reg(void *t, uint32_t i, void *pool, uint32_t pidx) {
    O2nVdFilled f = { 0 };
    O2nVdDropped drop = { 0 };
    bool full = false;
    int ev = O2N_VD_EV_KEEP;
    o2n_spin_lock(&g_vd.lk);
    VdDec *d = dec_of(t);
    uint32_t pn = pool_of(pool);
    uint32_t rc = d ? o2n_vd_register(&d->c, i, pn, pidx, &full, &f, &drop, &ev) : O2N_VD_RC_BAD_ARG;
    if (d && !rc) vd_apply(d, &f, &drop, ev, true);
    o2n_spin_unlock(&g_vd.lk);
    vd_wake_worker();
    if (rc)
        O2N_ERR("vdec: Register…DecoderBuffer: index %u is out of range (%u buffers)", i, (unsigned)O2N_VD_BUFS);
    else if (full && once(ONCE_FIFO))
        O2N_ERR("vdec: Register…DecoderBuffer %u: %u buffers are acquirable already; this one is not", i, (unsigned)O2N_VD_BUFS);
    return rc;
}

static uint32_t hk_unreg(void *t, uint32_t i) {
    O2nVdDropped drop = { 0 };
    o2n_spin_lock(&g_vd.lk);
    VdDec *d = dec_of(t);
    uint32_t rc = d ? o2n_vd_unregister(&d->c, i, &drop) : O2N_VD_RC_BAD_ARG;
    if (d && !rc) vd_apply(d, NULL, &drop, O2N_VD_EV_KEEP, true);
    o2n_spin_unlock(&g_vd.lk);
    vd_wake_worker();
    return rc;
}

static uint32_t hk_start(void *t) {
    o2n_spin_lock(&g_vd.lk);
    VdDec *d = dec_of(t);
    if (d) dec_event(d, o2n_vd_start(&d->c), true);
    o2n_spin_unlock(&g_vd.lk);
    return d ? 0u : O2N_VD_RC_BAD_ARG;
}

static uint32_t dec_reset(void *t) {
    O2nVdDropped drop = { 0 };
    o2n_spin_lock(&g_vd.lk);
    VdDec *d = dec_of(t);
    if (d) {
        int ev = o2n_vd_reset(&d->c, &drop);
        vd_apply(d, NULL, &drop, ev, true);
    }
    o2n_spin_unlock(&g_vd.lk);
    vd_wake_worker();
    return 0u;
}

static uint32_t hk_stop(void *t) { return dec_reset(t); }
static uint32_t hk_flush(void *t) { return dec_reset(t); }

static uint32_t hk_event(void **out, void *t) {
    o2n_spin_lock(&g_vd.lk);
    VdDec *d = dec_of(t);
    if (out) *out = d ? d->event : NULL;
    o2n_spin_unlock(&g_vd.lk);
    return d ? 0u : O2N_VD_RC_BAD_ARG;
}

static uint32_t hk_submit(uint64_t *out, void *t, const void *data, uint64_t size,
                          int64_t ts, bool eos) {
    if (size > VD_PACKET_MAX || (size && !data)) {
        O2N_ERR("vdec: a packet of %lu bytes: refused", (unsigned long)size);
        return O2N_VD_RC_BAD_ARG;
    }
    for (int tries = 0; tries < 4; tries++) {
        o2n_spin_lock(&g_vd.lk);
        VdDec *d = dec_of(t);
        if (!d) {
            o2n_spin_unlock(&g_vd.lk);
            return O2N_VD_RC_BAD_ARG;
        }
        uint32_t next = (d->c.qhead + d->c.qcount) % O2N_VD_HOLD;
        if (size && o2n_vd_pending(&d->c) < O2N_VD_HOLD && d->in_cap[next] < size) {
            o2n_spin_unlock(&g_vd.lk);
            if (!request(d, VD_REQ_GROW, next, size)) {
                O2N_ERR("vdec: decoder %u: no memory for a packet of %lu bytes: refused",
                        (unsigned)(d - g_vd.dec), (unsigned long)size);
                return O2N_VD_RC_BUSY;
            }
            continue;
        }
        uint32_t slot = 0;
        int ev = O2N_VD_EV_KEEP;
        uint32_t rc = o2n_vd_submit(&d->c, (uint32_t)size, ts, eos, &slot, &ev);
        if (!rc) {
            if (size) memcpy(d->in[slot], data, (size_t)size);
            if (out) *out = d->c.submits;
        }
        dec_event(d, ev, true);
        uint32_t refused = d->c.refused;
        uint32_t pics = d->c.nheld;
        uint32_t pend = o2n_vd_pending(&d->c);
        uint32_t idx = (uint32_t)(d - g_vd.dec);
        o2n_spin_unlock(&g_vd.lk);
        if (rc && refused <= 4u)
            O2N_INFO("vdec: decoder %u: busy (result 3603): a packet refused with %u pictures waiting for a buffer and %u packets to decode",
                     idx, pics, pend);
        if (!rc) vd_wake_worker();
        return rc;
    }
    O2N_ERR("vdec: a packet of %lu bytes found no room after 4 tries: refused", (unsigned long)size);
    return O2N_VD_RC_BUSY;
}

static uint32_t hk_submit_encrypted(void) {
    if (once(ONCE_ENCRYPTED))
        O2N_ERR("vdec: an encrypted input buffer: protected streams are not served");
    return O2N_VD_RC_BAD_ARG;
}

static uint32_t hk_acquire(uint32_t *idx, VdSync *sync, void *t) {
    o2n_spin_lock(&g_vd.lk);
    VdDec *d = dec_of(t);
    uint32_t i = 0, gen = 0;
    uint32_t rc = d ? o2n_vd_acquire(&d->c, &i, &gen) : O2N_VD_RC_BAD_ARG;
    if (!rc) {
        if (idx) *idx = i;
        if (sync) {
            sync->w[0] = VD_SYNC_MAGIC;
            sync->w[1] = d->key;
            sync->w[2] = i;
            sync->w[3] = gen;
        }
    }
    o2n_spin_unlock(&g_vd.lk);
    return rc;
}

static uint32_t hk_release(void *t, uint32_t i, VdSync sync) {
    (void)sync;
    O2nVdFilled f = { 0 };
    O2nVdDropped drop = { 0 };
    int ev = O2N_VD_EV_KEEP;
    o2n_spin_lock(&g_vd.lk);
    VdDec *d = dec_of(t);
    uint32_t rc = d ? o2n_vd_release(&d->c, i, &f, &drop, &ev) : O2N_VD_RC_BAD_ARG;
    if (d && !rc) vd_apply(d, &f, &drop, ev, true);
    o2n_spin_unlock(&g_vd.lk);
    if (rc)
        O2N_ERR("vdec: Release…DecoderOutputBuffer: buffer %u is not registered", i);
    vd_wake_worker();
    return rc;
}

static uint32_t hk_props(uint16_t *w, uint16_t *h, uint16_t *cw, uint16_t *ch,
                         int64_t *ts, bool *eos, void *t, uint32_t i) {
    o2n_spin_lock(&g_vd.lk);
    VdDec *d = dec_of(t);
    uint16_t pw = 0, ph = 0;
    int64_t pts = 0;
    bool peos = false;
    uint32_t rc = d ? o2n_vd_props(&d->c, i, &pw, &ph, &pts, &peos) : O2N_VD_RC_BAD_ARG;
    if (!rc) {
        if (w) *w = pw;
        if (cw) *cw = pw;
        if (h) *h = ph;
        if (ch) *ch = ph;
        if (ts) *ts = pts;
        if (eos) *eos = peos;
    } else if (d && rc == O2N_VD_RC_NONE) {
        if (d->props_early++ == 0u)
            O2N_ERR("vdec: decoder %u: picture properties asked for buffer %u before its picture came (result 3604); a movie player may then read a frame it never got",
                    (unsigned)(d - g_vd.dec), i);
    }
    o2n_spin_unlock(&g_vd.lk);
    return rc;
}

static VdPref hk_pref(uint16_t w, uint16_t h, uint32_t fmt, uint32_t mode) {
    VdPref p;
    memset(&p, 0, sizeof(p));
    p.magic = VD_MAGIC;
    p.w = w;
    p.h = h;
    p.fmt = fmt;
    p.mode = mode;
    return p;
}

static uint32_t hk_pool_size(uint64_t *size, uint64_t *align, const VdPref *p, uint32_t n) {
    (void)p;
    if (size) *size = 0x1000ull * (n ? n : 1u);
    if (align) *align = 0x1000ull;
    return 0u;
}

static uint32_t hk_pool_init(void *t, void *mem, uint64_t size, const VdPref *p,
                             uint32_t n, uint32_t mode) {
    (void)mem; (void)size; (void)mode;
    if (!t || !p) return O2N_VD_RC_BAD_ARG;
    if (p->magic != VD_MAGIC && once(ONCE_PREF))
        O2N_ERR("vdec: an image pool from a preference the runtime did not make");
    o2n_spin_lock(&g_vd.lk);
    int slot = -1;
    for (int k = 0; k < VD_MAX_POOL; k++) {
        if (!g_vd.pool[k].magic) { slot = k; break; }
    }
    if (slot < 0) {
        o2n_spin_unlock(&g_vd.lk);
        O2N_ERR("vdec: more than %u image pools at once", (unsigned)VD_MAX_POOL);
        return O2N_VD_RC_BAD_ARG;
    }
    g_vd.pool[slot].magic = VD_MAGIC;
    g_vd.pool[slot].w = p->w;
    g_vd.pool[slot].h = p->h;
    g_vd.pool[slot].fmt = p->fmt;
    g_vd.pool[slot].count = n ? n : 1u;
    g_vd.pool[slot].type = t;
    VdTypeHead hd = { VD_MAGIC, (uint32_t)(slot + 1) };
    memcpy(t, &hd, sizeof(hd));
    o2n_spin_unlock(&g_vd.lk);
    return 0u;
}

static void hk_pool_fin(void *t) {
    o2n_spin_lock(&g_vd.lk);
    uint32_t k = pool_of(t);
    if (k) {
        memset(&g_vd.pool[k - 1u], 0, sizeof(g_vd.pool[k - 1u]));
        ((VdTypeHead *)t)->magic = 0u;
    }
    o2n_spin_unlock(&g_vd.lk);
}

static int frame_take(uint32_t n, uint32_t i, VdFrame *copy) {
    if (!n) return -1;
    for (int k = 0; k < VD_MAX_DEC; k++) {
        const VdDec *d = &g_vd.dec[k];
        if (!d->key) continue;
        for (int b = 0; b < O2N_VD_BUFS; b++) {
            const O2nVdBuf *bf = &d->c.buf[b];
            if (bf->reg && bf->filled && bf->pool == n && bf->pidx == i &&
                bf->pic < VD_MAX_FRAMES && g_vd.frm[bf->pic].mem) {
                g_vd.frm[bf->pic].refs++;
                *copy = g_vd.frm[bf->pic];
                return (int)bf->pic;
            }
        }
    }
    return -1;
}

static void frame_drop(int f) {
    if (f < 0 || f >= VD_MAX_FRAMES) return;
    o2n_spin_lock(&g_vd.lk);
    if (g_vd.frm[f].refs > 0u) g_vd.frm[f].refs--;
    o2n_spin_unlock(&g_vd.lk);
}

static void rows_set(uint8_t *dst, uint64_t stride, uint32_t w, uint32_t rows, uint8_t v) {
    for (uint32_t r = 0; r < rows; r++)
        memset(dst + r * stride, v, w);
}

static void dcache_clean(const void *p, uint64_t n) {
    uint64_t a = (uint64_t)(uintptr_t)p & ~63ull;
    uint64_t end = (uint64_t)(uintptr_t)p + n;
    for (; a < end; a += 64ull)
        __asm__ volatile("dc cvac, %0" :: "r"(a) : "memory");
    __asm__ volatile("dsb ish" ::: "memory");
}

static void read_note(const VdFrame *fr, uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                      const void *ydst, uint64_t ystride,
                      const void *uvdst, uint64_t uvstride) {
    if (__atomic_exchange_n(&g_vd.read_noted, true, __ATOMIC_RELAXED)) return;
    uint32_t cy = h / 2u;
    uint32_t cx = (w / 2u) & ~1u;
    uint32_t sy = (y + cy < fr->h) ? (y + cy) : (fr->h - 1u);
    uint32_t sx = (x + cx < fr->w) ? (x + cx) : ((fr->w - 1u) & ~1u);
    const uint8_t *uvs = fr->mem + (size_t)fr->w * fr->h;
    uint8_t dy = fr->mem[(size_t)sy * fr->w + sx];
    uint8_t du = uvs[(size_t)(sy / 2u) * fr->w + sx];
    uint8_t dv = uvs[(size_t)(sy / 2u) * fr->w + sx + 1u];
    const volatile uint8_t *gy = (const volatile uint8_t *)ydst;
    const volatile uint8_t *guv = (const volatile uint8_t *)uvdst;
    uint8_t ry = gy[(size_t)cy * ystride + cx];
    uint8_t ru = guv[(size_t)(cy / 2u) * uvstride + cx];
    uint8_t rv = guv[(size_t)(cy / 2u) * uvstride + cx + 1u];
    O2N_INFO("vdec: the game's first picture read: %ux%u into 0x%lx / 0x%lx (strides %lu / %lu); centre Y %u U %u V %u decoded, %u %u %u read back from the game's memory",
             (unsigned)w, (unsigned)h,
             (unsigned long)(uintptr_t)ydst, (unsigned long)(uintptr_t)uvdst,
             (unsigned long)ystride, (unsigned long)uvstride,
             dy, du, dv, ry, ru, rv);
}

static uint32_t hk_read_nv12(const void *t, uint32_t i, uint16_t x, uint16_t y,
                             uint16_t w, uint16_t h,
                             void *ydst, uint64_t ystride, uint64_t ysize,
                             void *uvdst, uint64_t uvstride, uint64_t uvsize) {
    uint32_t ch = (h + 1u) / 2u;
    uint32_t cw = (w + 1u) & ~1u;
    bool ok = ydst && uvdst && w && h && !(x & 1u) && !(y & 1u) &&
              ystride >= w && uvstride >= cw &&
              ysize >= (uint64_t)(h - 1u) * ystride + w &&
              uvsize >= (uint64_t)(ch - 1u) * uvstride + cw;
    VdFrame fr = { 0 };
    int f = -1;
    if (ok) {
        o2n_spin_lock(&g_vd.lk);
        f = frame_take(pool_of(t), i, &fr);
        o2n_spin_unlock(&g_vd.lk);
        if (f >= 0 && (x + w > ((fr.w + 1u) & ~1u) || y + h > ((fr.h + 1u) & ~1u)))
            ok = false;
    }
    if (!ok) {
        frame_drop(f);
        if (once(ONCE_REGION))
            O2N_ERR("vdec: ReadDecoderOutputImageNv12: region %u,%u %ux%u, strides %lu / %lu, sizes %lu / %lu: not a region of the picture these buffers hold",
                    (unsigned)x, (unsigned)y, (unsigned)w, (unsigned)h,
                    (unsigned long)ystride, (unsigned long)uvstride,
                    (unsigned long)ysize, (unsigned long)uvsize);
        return O2N_VD_RC_BAD_ARG;
    }
    __atomic_fetch_add(&g_vd.reads, 1u, __ATOMIC_RELAXED);
    if (f < 0) {
        __atomic_fetch_add(&g_vd.reads_black, 1u, __ATOMIC_RELAXED);
        rows_set((uint8_t *)ydst, ystride, w, h, 16u);
        rows_set((uint8_t *)uvdst, uvstride, cw, ch, 128u);
        dcache_clean(ydst, (uint64_t)(h - 1u) * ystride + w);
        dcache_clean(uvdst, (uint64_t)(ch - 1u) * uvstride + cw);
        return 0u;
    }
    uint32_t yrows = (y + h <= fr.h) ? h : (fr.h > y ? (uint32_t)(fr.h - y) : 0u);
    uint32_t ycols = (x + w <= fr.w) ? w : (fr.w > x ? (uint32_t)(fr.w - x) : 0u);
    uint32_t crows = (yrows + 1u) / 2u;
    uint32_t ccols = (ycols + 1u) & ~1u;
    const uint8_t *ysrc = fr.mem + (size_t)y * fr.w + x;
    const uint8_t *uvsrc = fr.mem + (size_t)fr.w * fr.h + (size_t)(y / 2u) * fr.w + x;
    if (!x && w == fr.w && h == yrows && ystride == w && uvstride == w &&
        crows == ch && ccols == cw) {
        memcpy(ydst, ysrc, (size_t)w * h);
        memcpy(uvdst, uvsrc, (size_t)cw * ch);
    } else {
        for (uint32_t r = 0; r < yrows; r++) {
            uint8_t *d = (uint8_t *)ydst + r * ystride;
            memcpy(d, ysrc + r * fr.w, ycols);
            if (ycols < w && ycols) memset(d + ycols, d[ycols - 1u], w - ycols);
        }
        for (uint32_t r = yrows; r < h; r++) {
            uint8_t *d = (uint8_t *)ydst + r * ystride;
            if (yrows) memcpy(d, (uint8_t *)ydst + (yrows - 1u) * ystride, w);
            else memset(d, 16u, w);
        }
        for (uint32_t r = 0; r < crows; r++) {
            uint8_t *d = (uint8_t *)uvdst + r * uvstride;
            memcpy(d, uvsrc + r * fr.w, ccols);
            if (ccols < cw) memset(d + ccols, 128u, cw - ccols);
        }
        for (uint32_t r = crows; r < ch; r++)
            memset((uint8_t *)uvdst + r * uvstride, 128u, cw);
    }
    dcache_clean(ydst, (uint64_t)(h - 1u) * ystride + w);
    dcache_clean(uvdst, (uint64_t)(ch - 1u) * uvstride + cw);
    read_note(&fr, x, y, w, h, ydst, ystride, uvdst, uvstride);
    frame_drop(f);
    return 0u;
}

static uint32_t read_rgb(const void *t, uint32_t i, uint16_t x, uint16_t y,
                         uint16_t w, uint16_t h, void *dst, uint64_t stride,
                         uint64_t size, bool bgr) {
    bool ok = dst && !x && !y && w && h &&
              stride == (uint64_t)w * 4u && size >= (uint64_t)w * h * 4u;
    VdFrame fr = { 0 };
    int f = -1;
    if (ok) {
        o2n_spin_lock(&g_vd.lk);
        f = frame_take(pool_of(t), i, &fr);
        o2n_spin_unlock(&g_vd.lk);
        if (f >= 0 && (w > fr.w || h > fr.h)) ok = false;
    }
    if (!ok) {
        frame_drop(f);
        if (once(ONCE_RGBA_REGION))
            O2N_ERR("vdec: ReadDecoderOutputImage%s: region %u,%u %ux%u stride %lu: only the picture's top left at a tight stride is served",
                    bgr ? "Bgra" : "Rgba", (unsigned)x, (unsigned)y,
                    (unsigned)w, (unsigned)h, (unsigned long)stride);
        return O2N_VD_RC_BAD_ARG;
    }
    if (f < 0) {
        memset(dst, 0, (size_t)w * h * 4u);
    } else {
        o2n_nv12_to_rgba(fr.mem, fr.w, fr.h, (uint8_t *)dst, w, h,
                         fr.bt709 ? O2N_YUV_BT709 : O2N_YUV_BT601, fr.full, bgr);
        frame_drop(f);
    }
    dcache_clean(dst, (uint64_t)w * h * 4u);
    return 0u;
}

static uint32_t hk_read_rgba(const void *t, uint32_t i, uint16_t x, uint16_t y,
                             uint16_t w, uint16_t h, void *dst, uint64_t stride, uint64_t size) {
    return read_rgb(t, i, x, y, w, h, dst, stride, size, false);
}

static uint32_t hk_read_bgra(const void *t, uint32_t i, uint16_t x, uint16_t y,
                             uint16_t w, uint16_t h, void *dst, uint64_t stride, uint64_t size) {
    return read_rgb(t, i, x, y, w, h, dst, stride, size, true);
}

static uint32_t hk_read_hdr(void) {
    if (once(ONCE_HDR))
        O2N_ERR("vdec: ReadDecoderOutputImageRgbaHdr: HDR pictures are not served");
    return O2N_VD_RC_BAD_ARG;
}

static uint32_t hk_pool_alias(void) {
    if (once(ONCE_ALIAS))
        O2N_ERR("vdec: InitializeDecoderAliasImagePool: pools over native images are not served");
    return O2N_VD_RC_BAD_ARG;
}

static uint64_t hk_pool_native(const void *t, uint32_t i) {
    (void)t; (void)i;
    if (once(ONCE_NATIVE))
        O2N_ERR("vdec: GetDecoderImagePoolNativeImageHandle: the GPU route to a picture is not served (no handle)");
    return 0ull;
}

static bool hk_sync_trywait(const VdSync *s) {
    o2n_spin_lock(&g_vd.lk);
    int st = sync_state(s);
    o2n_spin_unlock(&g_vd.lk);
    if (st < 0) log_foreign_sync(s);
    return st != 0;
}

static void hk_sync_wait(const VdSync *s) {
    while (!hk_sync_trywait(s)) svcSleepThread(1000000ll);
}

static bool hk_sync_timedwait(const VdSync *s, int64_t ns) {
    int64_t left = ns;
    for (;;) {
        if (hk_sync_trywait(s)) return true;
        if (left <= 0) return false;
        int64_t step = left < 1000000ll ? left : 1000000ll;
        svcSleepThread(step);
        left -= step;
    }
}

static uint32_t hk_spt_create(void *e) {
    if (!e || !notifier_up()) return O2N_VD_RC_BAD_ARG;
    memset(e, 0, VD_SPT_OFF + sizeof(VdSpt));
    if (!event_make(e, "a sync point event")) return O2N_VD_RC_BAD_ARG;
    spt_of(e)->magic = VD_SPT_MAGIC;
    return 0u;
}

static void hk_spt_holder(void *holder, void *e) {
    ((HolderFn)(uintptr_t)g_vd.sdk.holder_system_event)(holder, e);
}

static uint32_t hk_spt_request(void *e, const VdSync *want) {
    if (!e || spt_of(e)->magic != VD_SPT_MAGIC) {
        if (once(ONCE_SPT_FOREIGN))
            O2N_ERR("vdec: RequestSyncPointEvent on an event the runtime did not make");
        return O2N_VD_RC_BAD_ARG;
    }
    bool full = false;
    o2n_spin_lock(&g_vd.lk);
    spt_unarm(e);
    event_do(e, O2N_VD_EV_CLEAR);
    VdSpt *s = spt_of(e);
    memcpy(s->want, want->w, sizeof(s->want));
    int st = sync_state(want);
    if (st == 0) {
        int slot = -1;
        for (int k = 0; k < VD_MAX_SPT; k++) {
            if (!g_vd.spt[k]) { slot = k; break; }
        }
        if (slot >= 0) {
            g_vd.spt[slot] = e;
            s->armed = 1u;
        } else {
            full = true;
        }
    }
    if (st != 0 || full) event_do(e, O2N_VD_EV_SIGNAL);
    o2n_spin_unlock(&g_vd.lk);
    if (st < 0) log_foreign_sync(want);
    if (full && once(ONCE_SPT_FULL))
        O2N_ERR("vdec: more than %u sync point events armed at once: signalled at once",
                (unsigned)VD_MAX_SPT);
    return 0u;
}

static void hk_spt_cancel(void *e) {
    if (!e || spt_of(e)->magic != VD_SPT_MAGIC) return;
    o2n_spin_lock(&g_vd.lk);
    spt_unarm(e);
    event_do(e, O2N_VD_EV_CLEAR);
    o2n_spin_unlock(&g_vd.lk);
}

static bool hk_spt_trywait(const void *e) {
    return (((TryWaitFn)(uintptr_t)g_vd.sdk.trywait_system_event)((void *)e) & 0xFFu) != 0u;
}

static void hk_spt_destroy(void *e) {
    if (!e || spt_of(e)->magic != VD_SPT_MAGIC) return;
    o2n_spin_lock(&g_vd.lk);
    spt_unarm(e);
    o2n_spin_unlock(&g_vd.lk);
    ((EventFn)(uintptr_t)g_vd.sdk.destroy_system_event)(e);
    spt_of(e)->magic = 0u;
}

const O2nHookDef g_o2n_vdec_hooks[] = {
    /* Required (27) */
    { "_ZN2nn2gs17TryWaitNativeSyncERKNS0_16NativeSyncHandleE", (uint64_t)(uintptr_t)hk_sync_trywait },
    { "_ZN2nn5codec14StopVp9DecoderEPNS0_14Vp9DecoderTypeE", (uint64_t)(uintptr_t)hk_stop },
    { "_ZN2nn5codec15FlushVp9DecoderEPNS0_14Vp9DecoderTypeE", (uint64_t)(uintptr_t)hk_flush },
    { "_ZN2nn5codec15StartVp9DecoderEPNS0_14Vp9DecoderTypeE", (uint64_t)(uintptr_t)hk_start },
    { "_ZN2nn5codec18FinalizeVp9DecoderEPNS0_14Vp9DecoderTypeE", (uint64_t)(uintptr_t)hk_fin },
    { "_ZN2nn5codec20InitializeVp9DecoderEPNS0_14Vp9DecoderTypeEPvmmttjNS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormatE", (uint64_t)(uintptr_t)hk_init_vp9_work },
    { "_ZN2nn5codec20InitializeVp9DecoderEPNS0_14Vp9DecoderTypeEmttjNS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormatE", (uint64_t)(uintptr_t)hk_init_vp9 },
    { "_ZN2nn5codec24FinalizeDecoderImagePoolEPNS0_25VideoDecoderImagePoolTypeE", (uint64_t)(uintptr_t)hk_pool_fin },
    { "_ZN2nn5codec24RegisterVp9DecoderBufferEPNS0_14Vp9DecoderTypeEjPNS0_25VideoDecoderImagePoolTypeEj", (uint64_t)(uintptr_t)hk_reg },
    { "_ZN2nn5codec25MakeDecodeImagePreferenceEttNS0_24VideoDecoderOutputFormatENS0_9CodecModeE", (uint64_t)(uintptr_t)hk_pref },
    { "_ZN2nn5codec26InitializeDecoderImagePoolEPNS0_25VideoDecoderImagePoolTypeEPvmRKNS0_27VideoDecoderImagePreferenceEjNS0_9CodecModeE", (uint64_t)(uintptr_t)hk_pool_init },
    { "_ZN2nn5codec26ReadDecoderOutputImageNv12EPKNS0_25VideoDecoderImagePoolTypeEjttttPvmmS4_mm", (uint64_t)(uintptr_t)hk_read_nv12 },
    { "_ZN2nn5codec26UnregisterVp9DecoderBufferEPNS0_14Vp9DecoderTypeEj", (uint64_t)(uintptr_t)hk_unreg },
    { "_ZN2nn5codec27SubmitVp9DecoderInputBufferEPmPNS0_14Vp9DecoderTypeEPKvmNS_8TimeSpanEb", (uint64_t)(uintptr_t)hk_submit },
    { "_ZN2nn5codec29AcquireVp9DecoderOutputBufferEPjPNS_2gs16NativeSyncHandleEPNS0_14Vp9DecoderTypeE", (uint64_t)(uintptr_t)hk_acquire },
    { "_ZN2nn5codec29CalculateVp9DecoderWorkBufferEPmS1_mtt", (uint64_t)(uintptr_t)hk_work },
    { "_ZN2nn5codec29ReleaseVp9DecoderOutputBufferEPNS0_14Vp9DecoderTypeEjNS_2gs16NativeSyncHandleE", (uint64_t)(uintptr_t)hk_release },
    { "_ZN2nn5codec31CalculateDecoderImagePoolBufferEPmS1_RKNS0_27VideoDecoderImagePreferenceEj", (uint64_t)(uintptr_t)hk_pool_size },
    { "_ZN2nn5codec33GetVp9DecoderSubmissionReadyEventEPPNS_2os15SystemEventTypeEPNS0_14Vp9DecoderTypeE", (uint64_t)(uintptr_t)hk_event },
    { "_ZN2nn5codec35GetVp9DecoderOutputBufferPropertiesEPtS1_S1_S1_PNS_8TimeSpanEPbPNS0_14Vp9DecoderTypeEj", (uint64_t)(uintptr_t)hk_props },
    { "_ZN2nn5codec5video10InitializeEv", (uint64_t)(uintptr_t)hk_video_init },
    { "_ZN2nn5codec5video8FinalizeEv", (uint64_t)(uintptr_t)hk_video_fin },
    { "_ZN2nn6syncpt3sdk20CancelSyncPointEventEPNS1_18SyncPointEventTypeE", (uint64_t)(uintptr_t)hk_spt_cancel },
    { "_ZN2nn6syncpt3sdk20CreateSyncPointEventEPNS1_18SyncPointEventTypeE", (uint64_t)(uintptr_t)hk_spt_create },
    { "_ZN2nn6syncpt3sdk21DestroySyncPointEventEPNS1_18SyncPointEventTypeE", (uint64_t)(uintptr_t)hk_spt_destroy },
    { "_ZN2nn6syncpt3sdk21RequestSyncPointEventEPNS1_18SyncPointEventTypeERKNS1_15SyncPointHandleE", (uint64_t)(uintptr_t)hk_spt_request },
    { "_ZN2nn6syncpt3sdk25InitializeMultiWaitHolderEPNS_2os19MultiWaitHolderTypeEPNS1_18SyncPointEventTypeE", (uint64_t)(uintptr_t)hk_spt_holder },
    /* Optional (56) */
    { "_ZN2nn2gs14WaitNativeSyncERKNS0_16NativeSyncHandleE", (uint64_t)(uintptr_t)hk_sync_wait },
    { "_ZN2nn2gs19TimedWaitNativeSyncERKNS0_16NativeSyncHandleENS_8TimeSpanE", (uint64_t)(uintptr_t)hk_sync_timedwait },
    { "_ZN2nn5codec14StopAv1DecoderEPNS0_14Av1DecoderTypeE", (uint64_t)(uintptr_t)hk_stop },
    { "_ZN2nn5codec14StopVp8DecoderEPNS0_14Vp8DecoderTypeE", (uint64_t)(uintptr_t)hk_stop },
    { "_ZN2nn5codec15FlushAv1DecoderEPNS0_14Av1DecoderTypeE", (uint64_t)(uintptr_t)hk_flush },
    { "_ZN2nn5codec15FlushVp8DecoderEPNS0_14Vp8DecoderTypeE", (uint64_t)(uintptr_t)hk_flush },
    { "_ZN2nn5codec15StartAv1DecoderEPNS0_14Av1DecoderTypeE", (uint64_t)(uintptr_t)hk_start },
    { "_ZN2nn5codec15StartVp8DecoderEPNS0_14Vp8DecoderTypeE", (uint64_t)(uintptr_t)hk_start },
    { "_ZN2nn5codec15StopH264DecoderEPNS0_15H264DecoderTypeE", (uint64_t)(uintptr_t)hk_stop },
    { "_ZN2nn5codec16FlushH264DecoderEPNS0_15H264DecoderTypeE", (uint64_t)(uintptr_t)hk_flush },
    { "_ZN2nn5codec16StartH264DecoderEPNS0_15H264DecoderTypeE", (uint64_t)(uintptr_t)hk_start },
    { "_ZN2nn5codec18FinalizeAv1DecoderEPNS0_14Av1DecoderTypeE", (uint64_t)(uintptr_t)hk_fin },
    { "_ZN2nn5codec18FinalizeVp8DecoderEPNS0_14Vp8DecoderTypeE", (uint64_t)(uintptr_t)hk_fin },
    { "_ZN2nn5codec19FinalizeH264DecoderEPNS0_15H264DecoderTypeE", (uint64_t)(uintptr_t)hk_fin },
    { "_ZN2nn5codec20InitializeAv1DecoderEPNS0_14Av1DecoderTypeEPvmmttjNS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormatE", (uint64_t)(uintptr_t)hk_init_unsupported },
    { "_ZN2nn5codec20InitializeAv1DecoderEPNS0_14Av1DecoderTypeEmttjNS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormatE", (uint64_t)(uintptr_t)hk_init_unsupported },
    { "_ZN2nn5codec20InitializeVp8DecoderEPNS0_14Vp8DecoderTypeEPvmmttjNS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormatE", (uint64_t)(uintptr_t)hk_init_vp8_work },
    { "_ZN2nn5codec20InitializeVp8DecoderEPNS0_14Vp8DecoderTypeEmttjNS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormatE", (uint64_t)(uintptr_t)hk_init_vp8 },
    { "_ZN2nn5codec21InitializeH264DecoderEPNS0_15H264DecoderTypeEPvmmttjNS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormatENS0_22VideoDecoderOutputModeEPKvm", (uint64_t)(uintptr_t)hk_init_unsupported },
    { "_ZN2nn5codec21InitializeH264DecoderEPNS0_15H264DecoderTypeEPvmmttjNS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormatEPKvm", (uint64_t)(uintptr_t)hk_init_unsupported },
    { "_ZN2nn5codec21InitializeH264DecoderEPNS0_15H264DecoderTypeEmttjNS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormatEPKvm", (uint64_t)(uintptr_t)hk_init_unsupported },
    { "_ZN2nn5codec24RegisterAv1DecoderBufferEPNS0_14Av1DecoderTypeEjPNS0_25VideoDecoderImagePoolTypeEj", (uint64_t)(uintptr_t)hk_reg },
    { "_ZN2nn5codec24RegisterVp8DecoderBufferEPNS0_14Vp8DecoderTypeEjPNS0_25VideoDecoderImagePoolTypeEj", (uint64_t)(uintptr_t)hk_reg },
    { "_ZN2nn5codec25RegisterH264DecoderBufferEPNS0_15H264DecoderTypeEjPNS0_25VideoDecoderImagePoolTypeEj", (uint64_t)(uintptr_t)hk_reg },
    { "_ZN2nn5codec26ReadDecoderOutputImageBgraEPKNS0_25VideoDecoderImagePoolTypeEjttttPvmm", (uint64_t)(uintptr_t)hk_read_bgra },
    { "_ZN2nn5codec26ReadDecoderOutputImageRgbaEPKNS0_25VideoDecoderImagePoolTypeEjttttPvmm", (uint64_t)(uintptr_t)hk_read_rgba },
    { "_ZN2nn5codec26UnregisterAv1DecoderBufferEPNS0_14Av1DecoderTypeEj", (uint64_t)(uintptr_t)hk_unreg },
    { "_ZN2nn5codec26UnregisterVp8DecoderBufferEPNS0_14Vp8DecoderTypeEj", (uint64_t)(uintptr_t)hk_unreg },
    { "_ZN2nn5codec27SubmitAv1DecoderInputBufferEPmPNS0_14Av1DecoderTypeEPKvmNS_8TimeSpanEb", (uint64_t)(uintptr_t)hk_submit },
    { "_ZN2nn5codec27SubmitVp8DecoderInputBufferEPmPNS0_14Vp8DecoderTypeEPKvmNS_8TimeSpanEb", (uint64_t)(uintptr_t)hk_submit },
    { "_ZN2nn5codec27UnregisterH264DecoderBufferEPNS0_15H264DecoderTypeEj", (uint64_t)(uintptr_t)hk_unreg },
    { "_ZN2nn5codec28SubmitH264DecoderInputBufferEPmPNS0_15H264DecoderTypeEPKvmNS_8TimeSpanEb", (uint64_t)(uintptr_t)hk_submit },
    { "_ZN2nn5codec29AcquireAv1DecoderOutputBufferEPjPNS_2gs16NativeSyncHandleEPNS0_14Av1DecoderTypeE", (uint64_t)(uintptr_t)hk_acquire },
    { "_ZN2nn5codec29AcquireVp8DecoderOutputBufferEPjPNS_2gs16NativeSyncHandleEPNS0_14Vp8DecoderTypeE", (uint64_t)(uintptr_t)hk_acquire },
    { "_ZN2nn5codec29CalculateAv1DecoderWorkBufferEPmS1_mtt", (uint64_t)(uintptr_t)hk_work },
    { "_ZN2nn5codec29CalculateVp8DecoderWorkBufferEPmS1_mtt", (uint64_t)(uintptr_t)hk_work },
    { "_ZN2nn5codec29ReadDecoderOutputImageRgbaHdrEPKNS0_25VideoDecoderImagePoolTypeEjttttPvmm", (uint64_t)(uintptr_t)hk_read_hdr },
    { "_ZN2nn5codec29ReleaseAv1DecoderOutputBufferEPNS0_14Av1DecoderTypeEjNS_2gs16NativeSyncHandleE", (uint64_t)(uintptr_t)hk_release },
    { "_ZN2nn5codec29ReleaseVp8DecoderOutputBufferEPNS0_14Vp8DecoderTypeEjNS_2gs16NativeSyncHandleE", (uint64_t)(uintptr_t)hk_release },
    { "_ZN2nn5codec30AcquireH264DecoderOutputBufferEPjPNS_2gs16NativeSyncHandleEPNS0_15H264DecoderTypeE", (uint64_t)(uintptr_t)hk_acquire },
    { "_ZN2nn5codec30CalculateH264DecoderWorkBufferEPmS1_mtt", (uint64_t)(uintptr_t)hk_work },
    { "_ZN2nn5codec30ReleaseH264DecoderOutputBufferEPNS0_15H264DecoderTypeEjNS_2gs16NativeSyncHandleE", (uint64_t)(uintptr_t)hk_release },
    { "_ZN2nn5codec31InitializeDecoderAliasImagePoolEPNS0_25VideoDecoderImagePoolTypeENS_2gs17NativeImageHandleEj", (uint64_t)(uintptr_t)hk_pool_alias },
    { "_ZN2nn5codec33GetAv1DecoderSubmissionReadyEventEPPNS_2os15SystemEventTypeEPNS0_14Av1DecoderTypeE", (uint64_t)(uintptr_t)hk_event },
    { "_ZN2nn5codec33GetVp8DecoderSubmissionReadyEventEPPNS_2os15SystemEventTypeEPNS0_14Vp8DecoderTypeE", (uint64_t)(uintptr_t)hk_event },
    { "_ZN2nn5codec34GetH264DecoderSubmissionReadyEventEPPNS_2os15SystemEventTypeEPNS0_15H264DecoderTypeE", (uint64_t)(uintptr_t)hk_event },
    { "_ZN2nn5codec34ReadDecoderOutputImageRgbaHdrFloatEPKNS0_25VideoDecoderImagePoolTypeEjttttPvmm", (uint64_t)(uintptr_t)hk_read_hdr },
    { "_ZN2nn5codec35GetAv1DecoderOutputBufferPropertiesEPtS1_S1_S1_PNS_8TimeSpanEPbPNS0_14Av1DecoderTypeEj", (uint64_t)(uintptr_t)hk_props },
    { "_ZN2nn5codec35GetVp8DecoderOutputBufferPropertiesEPtS1_S1_S1_PNS_8TimeSpanEPbPNS0_14Vp8DecoderTypeEj", (uint64_t)(uintptr_t)hk_props },
    { "_ZN2nn5codec36GetDecoderImagePoolNativeImageHandleEPKNS0_25VideoDecoderImagePoolTypeEj", (uint64_t)(uintptr_t)hk_pool_native },
    { "_ZN2nn5codec36GetH264DecoderOutputBufferPropertiesEPtS1_S1_S1_PNS_8TimeSpanEPbPNS0_15H264DecoderTypeEj", (uint64_t)(uintptr_t)hk_props },
    { "_ZN2nn5codec36SubmitEncryptedAv1DecoderInputBufferEPmPNS0_14Av1DecoderTypeEPKNS0_18EncryptionPropertyEPKvmNS_8TimeSpanEb", (uint64_t)(uintptr_t)hk_submit_encrypted },
    { "_ZN2nn5codec36SubmitEncryptedVp8DecoderInputBufferEPmPNS0_14Vp8DecoderTypeEPKNS0_18EncryptionPropertyEPKvmNS_8TimeSpanEb", (uint64_t)(uintptr_t)hk_submit_encrypted },
    { "_ZN2nn5codec36SubmitEncryptedVp9DecoderInputBufferEPmPNS0_14Vp9DecoderTypeEPKNS0_18EncryptionPropertyEPKvmNS_8TimeSpanEb", (uint64_t)(uintptr_t)hk_submit_encrypted },
    { "_ZN2nn5codec37SubmitEncryptedH264DecoderInputBufferEPmPNS0_15H264DecoderTypeEPKNS0_18EncryptionPropertyEPKvmNS_8TimeSpanEb", (uint64_t)(uintptr_t)hk_submit_encrypted },
    { "_ZN2nn6syncpt3sdk21TryWaitSyncPointEventEPKNS1_18SyncPointEventTypeE", (uint64_t)(uintptr_t)hk_spt_trywait },
};

const bool g_o2n_vdec_hook_optional[] = {
    false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false,
    true, true, true, true, true, true, true, true, true, true,
    true, true, true, true, true, true, true, true, true, true,
    true, true, true, true, true, true, true, true, true, true,
    true, true, true, true, true, true, true, true, true, true,
    true, true, true, true, true, true, true, true, true, true,
    true, true, true, true, true, true
};

_Static_assert(O2N_ARRAY_SIZE(g_o2n_vdec_hooks) == O2N_ARRAY_SIZE(g_o2n_vdec_hook_optional),
               "vdec hook optional array length mismatch");
const uint32_t g_o2n_vdec_hook_count = O2N_ARRAY_SIZE(g_o2n_vdec_hooks);

const O2nHookSym g_o2n_vdec_syms[] = {
    { "_ZN2nn2os17CreateSystemEventEPNS0_15SystemEventTypeENS0_14EventClearModeEb", offsetof(O2nVdecSdk, create_system_event), false, false },
    { "_ZN2nn2os17SignalSystemEventEPNS0_15SystemEventTypeE", offsetof(O2nVdecSdk, signal_system_event), false, false },
    { "_ZN2nn2os16ClearSystemEventEPNS0_15SystemEventTypeE", offsetof(O2nVdecSdk, clear_system_event), false, false },
    { "_ZN2nn2os18DestroySystemEventEPNS0_15SystemEventTypeE", offsetof(O2nVdecSdk, destroy_system_event), false, false },
    { "_ZN2nn2os25InitializeMultiWaitHolderEPNS0_19MultiWaitHolderTypeEPNS0_15SystemEventTypeE", offsetof(O2nVdecSdk, holder_system_event), false, false },
    { "_ZN2nn2os18TryWaitSystemEventEPNS0_15SystemEventTypeE", offsetof(O2nVdecSdk, trywait_system_event), false, false },
    { "_ZN2nn2os12CreateThreadEPNS0_10ThreadTypeEPFvPvES3_S3_mi", offsetof(O2nVdecSdk, create_thread), false, false },
    { "_ZN2nn2os11StartThreadEPNS0_10ThreadTypeE", offsetof(O2nVdecSdk, start_thread), false, false },
    { "_ZN2nn2os13SetThreadNameEPNS0_10ThreadTypeEPKc", offsetof(O2nVdecSdk, set_thread_name), false, true },
};
const uint32_t g_o2n_vdec_sym_count = O2N_ARRAY_SIZE(g_o2n_vdec_syms);
