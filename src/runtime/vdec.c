/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* nn::codec's video decoders for the game, in place of the SDK's, which needs
   the Switch 2's decoder service (o2n/vdec.h). Here are the calls of a decoder
   and the table that leads the SDK's functions to them. vdec_event.c has the
   events, vdec_image.c the pictures, vdec_vpx.c the worker that decodes, and
   src/common/vdec_core.c the rules of the protocol. That protocol, and the
   types' magic values and sync handles, are as in nxnative's
   dm/host/hle_codec_video.c (MIT).

   All this runs on the game's threads: no libnx calls but plain SVCs, and
   nothing of newlib but memcpy and memset. Memory is the worker's to make; a
   call that needs some asks it and waits. */

#include <string.h>
#include <switch.h>

#include "o2n/log.h"
#include "o2n/util.h"
#include "vdec_priv.h"

#define PACKET_MAX (16u << 20) /* a 4K key frame is far smaller */

VdState g_vd = {.lk = O2N_SPIN_INIT};
const char *const g_vd_codec[] = {"VP8", "VP9", "H.264", "AV1"};

void o2n_vdec_set_sdk(const O2nVdecSdk *sdk)
{
    g_vd.sdk = *sdk;
}

bool vd_once(int kind)
{
    static uint32_t told;
    const uint32_t bit = 1u << kind;
    return !(__atomic_fetch_or(&told, bit, __ATOMIC_RELAXED) & bit);
}

/* --- the decoder of a type -------------------------------------------------- */

/* The key in the game's DecoderType: the decoder's index + 1, and above it the
   times that its place was used. */
static uint32_t shown(uint32_t key)
{
    return key & 0xff;
}

VdDec *vd_enter(void *type)
{
    const VdTypeHead *h = type;
    if (!h || h->magic != VD_MAGIC || shown(h->key) - 1 >= VD_MAX_DEC) {
        return NULL;
    }
    VdDec *d = &g_vd.dec[shown(h->key) - 1];
    o2n_spin_lock(&g_vd.lk);
    if (d->key != h->key || d->quit) {
        o2n_spin_unlock(&g_vd.lk);
        return NULL;
    }
    return d;
}

void vd_leave(void)
{
    o2n_spin_unlock(&g_vd.lk);
}

/* What a step of the core did: pictures nobody shows any more, buffers that
   were filled, and the submission-ready event. True: wake the notifier. */
bool vd_apply(VdDec *d, const O2nVdFilled *f, const O2nVdDropped *drop, int ev, bool sdk)
{
    bool left = false;
    const uint32_t gone = drop ? drop->n : 0;
    for (uint32_t k = 0; k < gone; k++) {
        const uint32_t p = drop->pic[k];
        uint32_t *const refs = p < VD_MAX_FRAMES ? &g_vd.frm[p].refs : NULL;
        if (refs && *refs) {
            --*refs;
        }
    }
    for (uint32_t k = 0; f && k < f->n; k++) {
        left |= vd_event_filled(d, f->idx[k], sdk);
    }
    return vd_event_dec(d, ev, sdk) || left;
}

/* --- the worker --------------------------------------------------------------- */

void vd_wake_worker(void)
{
    __atomic_add_fetch(&g_vd.work, 1, __ATOMIC_RELEASE);
    svcSignalToAddress(&g_vd.work, SignalType_Signal, 0, -1);
}

/* Has the worker do something for d, and waits. False: it could not. */
static bool ask_worker(VdDec *d, uint32_t what, uint32_t slot, uint64_t size)
{
    uint32_t still, seconds = 0;
    o2n_spin_lock(&d->rq); /* one request at a time */
    d->req_ok = 0;
    d->req_size = size;
    d->req_slot = slot;
    __atomic_store_n(&d->req, what, __ATOMIC_RELEASE);
    vd_wake_worker();
    while ((still = __atomic_load_n(&d->req, __ATOMIC_ACQUIRE))) {
        svcWaitForAddress(&d->req, ArbitrationType_WaitIfEqual, (s32)still, 1000000000);
        if (++seconds == 5) {
            O2N_ERR("vdec: decoder %u: the worker has not answered request %u for 5 s",
                    shown(d->key), what);
        }
    }
    const bool done = __atomic_load_n(&d->req_ok, __ATOMIC_ACQUIRE);
    o2n_spin_unlock(&d->rq);
    return done;
}

/* --- from Initialize to Finalize ------------------------------------------------ */

static uint32_t vd_nothing(void)
{
    return 0;
}

/* The runtime's decoder keeps nothing in the game's work buffer. */
static uint32_t vd_work_buffer(uint64_t *size, uint64_t *align)
{
    *size = 0x1000;
    *align = 0x1000;
    return 0;
}

/* A free place for a decoder, taken; NULL: there is none. */
static VdDec *claim(void *type, int codec, uint16_t w, uint16_t h)
{
    VdDec *d = NULL;
    o2n_spin_lock(&g_vd.lk);
    for (uint32_t k = 0; k < VD_MAX_DEC && !d; k++) {
        VdDec *at = &g_vd.dec[k];
        if (at->key || __atomic_load_n(&at->req, __ATOMIC_ACQUIRE)) {
            continue;
        }
        d = at;
        d->gen++;
        d->key = (k + 1) | (d->gen & 0xffffff) << 8;
        d->codec = codec;
        d->w = w;
        d->h = h;
        d->type = type;
        d->event = (uint8_t *)type + VD_EVENT_OFF;
        d->ev_pend = d->quit = false;
        d->dec_n = d->dec_ns = d->dec_max = d->cvt_ns = d->nopic = 0;
        d->props_early = d->once = 0;
        o2n_vd_init(&d->c);
    }
    o2n_spin_unlock(&g_vd.lk);
    return d;
}

static uint32_t make(void *t, int codec, uint16_t w, uint16_t h, uint32_t in, uint32_t out)
{
    if (!t) {
        return O2N_VD_RC_BAD_ARG;
    }
    if (!__atomic_load_n(&g_vd.worker_up, __ATOMIC_ACQUIRE)) {
        if (vd_once(VD_ONCE_NO_WORKER)) {
            O2N_ERR("vdec: the decoder's worker is not running: no %s decoder",
                    g_vd_codec[codec]);
        }
        return O2N_VD_RC_BAD_ARG;
    }
    if (!vd_events_up()) {
        return O2N_VD_RC_BAD_ARG;
    }
    VdDec *d = claim(t, codec, w, h);
    if (!d) {
        O2N_ERR("vdec: more than %u video decoders at once: no %s decoder", VD_MAX_DEC,
                g_vd_codec[codec]);
        return O2N_VD_RC_BAD_ARG;
    }
    const uint32_t key = d->key;
    memset(t, 0, VD_EVENT_OFF + 0x30);
    const bool made = vd_event_make(d->event, "a decoder's submission-ready event");
    o2n_spin_lock(&g_vd.lk);
    if (!made) {
        d->key = 0; /* the place is free again */
    } else {
        *(VdTypeHead *)t = (VdTypeHead){.magic = VD_MAGIC, .key = key};
        /* Set from the start, as the SDK's; a game may clear it before Start. */
        vd_event_set(d->event, O2N_VD_EV_SIGNAL);
    }
    o2n_spin_unlock(&g_vd.lk);
    if (!made) {
        return O2N_VD_RC_BAD_ARG;
    }
    O2N_INFO("vdec: decoder %u is for %s, %ux%u, input format %u, output format %u (decoded with "
             "libvpx, by the runtime's worker)",
             shown(key), g_vd_codec[codec], w, h, in, out);
    return 0;
}

/* Initialize...Decoder, with a work buffer of the game's or without. */
#define INITIALIZE(name, codec)                                                                \
    static uint32_t name##_work(void *t, void *work, uint64_t work_size, uint64_t stream_size, \
                                uint16_t w, uint16_t h, uint32_t refs, uint32_t in,            \
                                uint32_t out)                                                  \
    {                                                                                          \
        return make(t, codec, w, h, in, out);                                                  \
    }                                                                                          \
    static uint32_t name(void *t, uint64_t stream_size, uint16_t w, uint16_t h, uint32_t refs, \
                         uint32_t in, uint32_t out)                                            \
    {                                                                                          \
        return make(t, codec, w, h, in, out);                                                  \
    }
INITIALIZE(vd_init_vp8, VD_VP8)
INITIALIZE(vd_init_vp9, VD_VP9)

static uint32_t vd_init_unsupported(void)
{
    if (vd_once(VD_ONCE_UNSUPPORTED)) {
        O2N_ERR("vdec: the game wants to play an H.264 or AV1 movie; it cannot, as the runtime "
                "decodes only VP8 and VP9");
    }
    return O2N_VD_RC_BAD_ARG;
}

static uint32_t vd_finalize(void *t)
{
    VdDec *d = vd_enter(t);
    if (!d) {
        return 0;
    }
    void *event = d->event;
    d->quit = true;
    vd_event_dec_gone(d);
    vd_leave();
    /* The worker frees what it made, and the place. */
    ask_worker(d, VD_REQ_FREE, 0, 0);
    ((void (*)(void *))g_vd.sdk.destroy_system_event)(event);
    ((VdTypeHead *)t)->magic = 0;
    return 0;
}

static uint32_t vd_start(void *t)
{
    VdDec *d = vd_enter(t);
    if (!d) {
        return O2N_VD_RC_BAD_ARG;
    }
    vd_event_dec(d, o2n_vd_start(&d->c), true);
    vd_leave();
    return 0;
}

/* Stop, and Flush: the movie ends, or jumps. */
static uint32_t vd_reset(void *t)
{
    VdDec *d = vd_enter(t);
    if (d) {
        O2nVdDropped drop = {.n = 0};
        const int ev = o2n_vd_reset(&d->c, &drop);
        vd_apply(d, NULL, &drop, ev, true);
        vd_leave();
        vd_wake_worker();
    }
    return 0;
}

static uint32_t vd_ready_event(void **event, void *t)
{
    VdDec *d = vd_enter(t);
    if (!d) {
        *event = NULL;
        return O2N_VD_RC_BAD_ARG;
    }
    *event = d->event;
    vd_leave();
    return 0;
}

/* --- buffers -------------------------------------------------------------------- */

static uint32_t vd_register(void *t, uint32_t i, void *pool, uint32_t image)
{
    VdDec *d = vd_enter(t);
    if (!d) {
        return O2N_VD_RC_BAD_ARG;
    }
    O2nVdFilled filled = {.n = 0};
    O2nVdDropped drop = {.n = 0};
    int ev = O2N_VD_EV_KEEP;
    bool full = false;
    const uint32_t rc =
        o2n_vd_register(&d->c, i, vd_pool_of(pool), image, &full, &filled, &drop, &ev);
    vd_apply(d, &filled, &drop, ev, true);
    vd_leave();
    vd_wake_worker(); /* a picture that waited for a buffer may be in it now */
    if (rc) {
        O2N_ERR("vdec: Register…DecoderBuffer: index %u is out of range (%u buffers)", i,
                O2N_VD_BUFS);
    } else if (full && vd_once(VD_ONCE_FIFO)) {
        O2N_ERR("vdec: Register…DecoderBuffer %u: %u buffers are acquirable already; this one "
                "is not",
                i, O2N_VD_FIFO);
    }
    return rc;
}

static uint32_t vd_unregister(void *t, uint32_t i)
{
    VdDec *d = vd_enter(t);
    if (!d) {
        return O2N_VD_RC_BAD_ARG;
    }
    O2nVdDropped drop = {.n = 0};
    const uint32_t rc = o2n_vd_unregister(&d->c, i, &drop);
    vd_apply(d, NULL, &drop, O2N_VD_EV_KEEP, true);
    vd_leave();
    vd_wake_worker();
    return rc;
}

static uint32_t vd_acquire(uint32_t *index, VdSync *sync, void *t)
{
    VdDec *d = vd_enter(t);
    if (!d) {
        return O2N_VD_RC_BAD_ARG;
    }
    uint32_t i = 0, gen = 0;
    const uint32_t rc = o2n_vd_acquire(&d->c, &i, &gen);
    if (!rc) {
        *index = i;
        *sync = (VdSync){{VD_SYNC_MAGIC, d->key, i, gen}};
    }
    vd_leave();
    return rc;
}

static uint32_t vd_release(void *t, uint32_t i, VdSync sync)
{
    uint32_t rc = O2N_VD_RC_BAD_ARG;
    VdDec *d = vd_enter(t);
    if (d) {
        O2nVdFilled filled = {.n = 0};
        O2nVdDropped drop = {.n = 0};
        int ev = O2N_VD_EV_KEEP;
        rc = o2n_vd_release(&d->c, i, &filled, &drop, &ev);
        vd_apply(d, &filled, &drop, ev, true);
        vd_leave();
        vd_wake_worker();
    }
    if (rc) {
        O2N_ERR("vdec: Release…DecoderOutputBuffer: buffer %u is not registered", i);
    }
    return rc;
}

/* The size of the picture in buffer i, twice (whole, and what to show of it),
   its time, and whether the stream ends with it. */
static uint32_t vd_properties(uint16_t *w, uint16_t *h, uint16_t *show_w, uint16_t *show_h,
                              int64_t *ts, bool *eos, void *t, uint32_t i)
{
    VdDec *d = vd_enter(t);
    if (!d) {
        return O2N_VD_RC_BAD_ARG;
    }
    uint16_t pw = 0, ph = 0;
    int64_t time = 0;
    bool last = false;
    const uint32_t key = d->key, rc = o2n_vd_props(&d->c, i, &pw, &ph, &time, &last);
    const bool early = rc == O2N_VD_RC_NONE && ++d->props_early == 1;
    vd_leave();
    if (!rc) {
        *w = *show_w = pw;
        *h = *show_h = ph;
        *ts = time;
        *eos = last;
    }
    if (early) {
        O2N_ERR("vdec: decoder %u: picture properties asked for buffer %u before its picture "
                "came (result 3604); a movie player may then read a frame it never got",
                shown(key), i);
    }
    return rc;
}

/* --- packets -------------------------------------------------------------------- */

/* Copies a packet into the decoder's queue and returns, as the SDK's call.
   Busy is an answer that players know: they come again later. */
static uint32_t vd_submit(uint64_t *number, void *t, const void *data, uint64_t size, int64_t ts,
                          bool eos)
{
    if (size > PACKET_MAX || (size && !data)) {
        O2N_ERR("vdec: a packet of %lu bytes: refused", (unsigned long)size);
        return O2N_VD_RC_BAD_ARG;
    }
    /* The place in the queue may need a bigger buffer, and the queue may have
       moved on when it is there. */
    for (int tries = 0; tries < 4; tries++) {
        VdDec *d = vd_enter(t);
        if (!d) {
            return O2N_VD_RC_BAD_ARG;
        }
        const uint32_t name = shown(d->key), next = (d->c.qhead + d->c.qcount) % O2N_VD_HOLD;
        if (size && o2n_vd_pending(&d->c) < O2N_VD_HOLD && d->in_cap[next] < size) {
            vd_leave();
            if (ask_worker(d, VD_REQ_GROW, next, size)) {
                continue;
            }
            O2N_ERR("vdec: decoder %u: no memory for a packet of %lu bytes: refused", name,
                    (unsigned long)size);
            return O2N_VD_RC_BUSY;
        }
        uint32_t slot = 0;
        int ev = O2N_VD_EV_KEEP;
        const uint32_t rc = o2n_vd_submit(&d->c, size, ts, eos, &slot, &ev);
        if (!rc) {
            if (size) {
                memcpy(d->in[slot], data, size);
            }
            *number = d->c.submits;
        }
        vd_event_dec(d, ev, true);
        const uint32_t refused = d->c.refused, held = d->c.nheld;
        const uint32_t queued = d->c.qcount + d->c.busy;
        vd_leave();
        if (!rc) {
            vd_wake_worker();
        } else if (refused <= 4) {
            O2N_INFO("vdec: decoder %u: busy (result 3603): a packet refused with %u pictures "
                     "waiting for a buffer and %u packets to decode",
                     name, held, queued);
        }
        return rc;
    }
    O2N_ERR("vdec: a packet of %lu bytes found no room after 4 tries: refused",
            (unsigned long)size);
    return O2N_VD_RC_BUSY;
}

static uint32_t vd_submit_encrypted(void)
{
    if (vd_once(VD_ONCE_ENCRYPTED)) {
        O2N_ERR("vdec: an encrypted input buffer: protected streams are not served");
    }
    return O2N_VD_RC_BAD_ARG;
}

/* --- the SDK's functions ----------------------------------------------------------- */

/* Each of a decoder's functions there is once a codec, with the codec in its
   name and in the name of the type that it takes. n and n4 are the lengths of
   the mangled name with a codec of three letters and with H264; args is what
   comes before the type, tail what comes after it. */
#define OF3(X, c, n, verb, noun, args, tail, fn, optional) \
    X("_ZN2nn5codec" #n verb c "Decoder" noun args "14" c "DecoderTypeE" tail, fn, optional)
#define OF4(X, n4, verb, noun, args, tail, fn) \
    X("_ZN2nn5codec" #n4 verb "H264Decoder" noun args "15H264DecoderTypeE" tail, fn, true)
#define EACH(X, n, n4, verb, noun, args, tail, fn)            \
    OF3(X, "Vp9", n, verb, noun, args, tail, fn, false)       \
    OF3(X, "Vp8", n, verb, noun, args, tail, fn, true)        \
    OF3(X, "Av1", n, verb, noun, args, tail, fn, true)        \
    OF4(X, n4, verb, noun, args, tail, fn)

#define TYPE "EPNS0_"
#define FORMATS "NS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormatE"
#define WITH_WORK "Pvmmttj" FORMATS
#define NO_WORK "mttj" FORMATS
#define PACKET "PKvmNS_8TimeSpanEb"
#define ENCRYPTED "PKNS0_18EncryptionPropertyE" PACKET
#define NATIVE_SYNC "16NativeSyncHandleE"
#define SPT(n, name, args) "_ZN2nn6syncpt3sdk" #n name "E" args "NS1_18SyncPointEventTypeE"

/* X(name, function, optional): the runtime's decoder is used when the game has
   all those that are not optional (VP9's, and what each player needs). */
#define FUNCTIONS(X)                                                                          \
    X("_ZN2nn5codec5video10InitializeEv", vd_nothing, false)                                  \
    X("_ZN2nn5codec5video8FinalizeEv", vd_nothing, false)                                     \
    X("_ZN2nn5codec29CalculateVp9DecoderWorkBufferEPmS1_mtt", vd_work_buffer, false)          \
    X("_ZN2nn5codec29CalculateVp8DecoderWorkBufferEPmS1_mtt", vd_work_buffer, true)           \
    X("_ZN2nn5codec29CalculateAv1DecoderWorkBufferEPmS1_mtt", vd_work_buffer, true)           \
    X("_ZN2nn5codec30CalculateH264DecoderWorkBufferEPmS1_mtt", vd_work_buffer, true)          \
    OF3(X, "Vp9", 20, "Initialize", "", TYPE, WITH_WORK, vd_init_vp9_work, false)             \
    OF3(X, "Vp9", 20, "Initialize", "", TYPE, NO_WORK, vd_init_vp9, false)                    \
    OF3(X, "Vp8", 20, "Initialize", "", TYPE, WITH_WORK, vd_init_vp8_work, true)              \
    OF3(X, "Vp8", 20, "Initialize", "", TYPE, NO_WORK, vd_init_vp8, true)                     \
    OF3(X, "Av1", 20, "Initialize", "", TYPE, WITH_WORK, vd_init_unsupported, true)           \
    OF3(X, "Av1", 20, "Initialize", "", TYPE, NO_WORK, vd_init_unsupported, true)             \
    OF4(X, 21, "Initialize", "", TYPE, WITH_WORK "NS0_22VideoDecoderOutputModeEPKvm",         \
        vd_init_unsupported)                                                                  \
    OF4(X, 21, "Initialize", "", TYPE, WITH_WORK "PKvm", vd_init_unsupported)                 \
    OF4(X, 21, "Initialize", "", TYPE, NO_WORK "PKvm", vd_init_unsupported)                   \
    EACH(X, 18, 19, "Finalize", "", TYPE, "", vd_finalize)                                    \
    EACH(X, 15, 16, "Start", "", TYPE, "", vd_start)                                          \
    EACH(X, 14, 15, "Stop", "", TYPE, "", vd_reset)                                           \
    EACH(X, 15, 16, "Flush", "", TYPE, "", vd_reset)                                          \
    EACH(X, 33, 34, "Get", "SubmissionReadyEvent", "EPPNS_2os15SystemEventTypeEPNS0_", "",    \
         vd_ready_event)                                                                      \
    EACH(X, 24, 25, "Register", "Buffer", TYPE, "jPNS0_25VideoDecoderImagePoolTypeEj",        \
         vd_register)                                                                         \
    EACH(X, 26, 27, "Unregister", "Buffer", TYPE, "j", vd_unregister)                         \
    EACH(X, 27, 28, "Submit", "InputBuffer", "EPmPNS0_", PACKET, vd_submit)                   \
    OF3(X, "Vp9", 36, "SubmitEncrypted", "InputBuffer", "EPmPNS0_", ENCRYPTED,                \
        vd_submit_encrypted, true)                                                            \
    OF3(X, "Vp8", 36, "SubmitEncrypted", "InputBuffer", "EPmPNS0_", ENCRYPTED,                \
        vd_submit_encrypted, true)                                                            \
    OF3(X, "Av1", 36, "SubmitEncrypted", "InputBuffer", "EPmPNS0_", ENCRYPTED,                \
        vd_submit_encrypted, true)                                                            \
    OF4(X, 37, "SubmitEncrypted", "InputBuffer", "EPmPNS0_", ENCRYPTED, vd_submit_encrypted)  \
    EACH(X, 29, 30, "Acquire", "OutputBuffer", "EPjPNS_2gs" NATIVE_SYNC "PNS0_", "",          \
         vd_acquire)                                                                          \
    EACH(X, 29, 30, "Release", "OutputBuffer", TYPE, "jNS_2gs" NATIVE_SYNC, vd_release)       \
    EACH(X, 35, 36, "Get", "OutputBufferProperties", "EPtS1_S1_S1_PNS_8TimeSpanEPbPNS0_",     \
         "j", vd_properties)                                                                  \
    X("_ZN2nn5codec25MakeDecodeImagePreferenceEttNS0_24VideoDecoderOutputFormatENS0_9Codec"   \
      "ModeE", vd_pref, false)                                                                \
    X("_ZN2nn5codec31CalculateDecoderImagePoolBufferEPmS1_RKNS0_27VideoDecoderImagePrefere"   \
      "nceEj", vd_pool_size, false)                                                           \
    X("_ZN2nn5codec26InitializeDecoderImagePoolEPNS0_25VideoDecoderImagePoolTypeEPvmRKNS0_"   \
      "27VideoDecoderImagePreferenceEjNS0_9CodecModeE", vd_pool_init, false)                  \
    X("_ZN2nn5codec24FinalizeDecoderImagePoolEPNS0_25VideoDecoderImagePoolTypeE",             \
      vd_pool_fin, false)                                                                     \
    X("_ZN2nn5codec31InitializeDecoderAliasImagePoolEPNS0_25VideoDecoderImagePoolTypeENS_2"   \
      "gs17NativeImageHandleEj", vd_pool_alias, true)                                         \
    X("_ZN2nn5codec36GetDecoderImagePoolNativeImageHandleEPKNS0_25VideoDecoderImagePoolTyp"   \
      "eEj", vd_pool_native, true)                                                            \
    X("_ZN2nn5codec26ReadDecoderOutputImageNv12EPKNS0_25VideoDecoderImagePoolTypeEjttttPvm"   \
      "mS4_mm", vd_read_nv12, false)                                                          \
    X("_ZN2nn5codec26ReadDecoderOutputImageRgbaEPKNS0_25VideoDecoderImagePoolTypeEjttttPvm"   \
      "m", vd_read_rgba, true)                                                                \
    X("_ZN2nn5codec26ReadDecoderOutputImageBgraEPKNS0_25VideoDecoderImagePoolTypeEjttttPvm"   \
      "m", vd_read_bgra, true)                                                                \
    X("_ZN2nn5codec29ReadDecoderOutputImageRgbaHdrEPKNS0_25VideoDecoderImagePoolTypeEjtttt"   \
      "Pvmm", vd_read_hdr, true)                                                              \
    X("_ZN2nn5codec34ReadDecoderOutputImageRgbaHdrFloatEPKNS0_25VideoDecoderImagePoolTypeE"   \
      "jttttPvmm", vd_read_hdr, true)                                                         \
    X("_ZN2nn2gs17TryWaitNativeSyncERKNS0_" NATIVE_SYNC, vd_sync_trywait, false)              \
    X("_ZN2nn2gs14WaitNativeSyncERKNS0_" NATIVE_SYNC, vd_sync_wait, true)                     \
    X("_ZN2nn2gs19TimedWaitNativeSyncERKNS0_" NATIVE_SYNC "NS_8TimeSpanE", vd_sync_timedwait, \
      true)                                                                                   \
    X(SPT(20, "CreateSyncPointEvent", "P"), vd_spt_create, false)                             \
    X(SPT(21, "DestroySyncPointEvent", "P"), vd_spt_destroy, false)                           \
    X(SPT(21, "RequestSyncPointEvent", "P") "RKNS1_15SyncPointHandleE", vd_spt_request,       \
      false)                                                                                  \
    X(SPT(20, "CancelSyncPointEvent", "P"), vd_spt_cancel, false)                             \
    X(SPT(21, "TryWaitSyncPointEvent", "PK"), vd_spt_trywait, true)                           \
    X(SPT(25, "InitializeMultiWaitHolder", "PNS_2os19MultiWaitHolderTypeEP"), vd_spt_holder,  \
      false)

#define HOOK(name, fn, optional) {name, (uint64_t)(uintptr_t)&fn},
#define OPTIONAL(name, fn, optional) optional,

const O2nHookDef g_o2n_vdec_hooks[] = {FUNCTIONS(HOOK)};
const bool g_o2n_vdec_hook_optional[] = {FUNCTIONS(OPTIONAL)};
const uint32_t g_o2n_vdec_hook_count = O2N_ARRAY_SIZE(g_o2n_vdec_hooks);

/* What the runtime's decoder calls of the SDK. */
#define EVENT_TYPE "15SystemEventTypeE"
#define CALLS(name, field, optional) {name, offsetof(O2nVdecSdk, field), false, optional}

const O2nHookSym g_o2n_vdec_syms[] = {
    CALLS("_ZN2nn2os17CreateSystemEventEPNS0_" EVENT_TYPE "NS0_14EventClearModeEb",
          create_system_event, false),
    CALLS("_ZN2nn2os17SignalSystemEventEPNS0_" EVENT_TYPE, signal_system_event, false),
    CALLS("_ZN2nn2os16ClearSystemEventEPNS0_" EVENT_TYPE, clear_system_event, false),
    CALLS("_ZN2nn2os18TryWaitSystemEventEPNS0_" EVENT_TYPE, trywait_system_event, false),
    CALLS("_ZN2nn2os18DestroySystemEventEPNS0_" EVENT_TYPE, destroy_system_event, false),
    CALLS("_ZN2nn2os25InitializeMultiWaitHolderEPNS0_19MultiWaitHolderTypeEPNS0_" EVENT_TYPE,
          holder_system_event, false),
    CALLS("_ZN2nn2os12CreateThreadEPNS0_10ThreadTypeEPFvPvES3_S3_mi", create_thread, false),
    CALLS("_ZN2nn2os11StartThreadEPNS0_10ThreadTypeE", start_thread, false),
    CALLS("_ZN2nn2os13SetThreadNameEPNS0_10ThreadTypeEPKc", set_thread_name, true),
};
const uint32_t g_o2n_vdec_sym_count = O2N_ARRAY_SIZE(g_o2n_vdec_syms);
