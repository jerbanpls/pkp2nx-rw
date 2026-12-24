/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* nn::codec's video decoders for the game, without the SDK's, which need the
   Switch 2's decoder service.

   A player registers output buffers and submits packets; it fetches a buffer
   before its picture is there, waits for the sync handle that came with it,
   reads the picture and releases the buffer. "No room" and "nothing yet" are
   results it lives with, and an event says when to submit again.
   That protocol, and the types' magic values and sync handles, are as in
   nxnative's dm/host/hle_codec_video.c (MIT).

   Here are the calls and the state. The rules of the queues are in
   vdec_core.c, events and handles in vdec_event.c, pictures in vdec_image.c;
   the thread in vdec_vpx.c decodes, and it alone makes and frees memory: these
   calls run on the game's threads, with small stacks and without the C
   library's heap.

   g_vd.lk covers the state, and nothing is logged and no system call made with
   it held. A decoder's rq is taken only without lk. */

#include <string.h>
#include <switch.h>

#include "o2n/log.h"
#include "o2n/util.h"
#include "vdec_priv.h"

#define PACKET_MAX   (16ull << 20) /* no real packet comes near it */
#define SUBMIT_TRIES 4
#define ANSWER_NS    1000000000ll /* one wait for the worker, */
#define ANSWER_LATE  5            /* and after how many it is worth a line */
#define REFUSED_SAID 4            /* players run into a full queue all the time */

#define TYPE_BYTES 0x38u /* what is ours of a DecoderType: head and event */
_Static_assert(sizeof(VdTypeHead) <= VD_EVENT_OFF && VD_EVENT_OFF + 0x30 == TYPE_BYTES,
               "the SDK's event lies behind the head");
_Static_assert(VD_MAX_DEC < 0xff, "a key's low byte is the place, from 1");

VdState g_vd = {.lk = O2N_SPIN_INIT};

const char *const g_vd_codec[] = {
    [VD_VP8] = "VP8", [VD_VP9] = "VP9", [VD_H264] = "H.264", [VD_AV1] = "AV1"};

void o2n_vdec_set_sdk(const O2nVdecSdk *sdk)
{
    g_vd.sdk = *sdk;
}

/* --- for all vdec files --------------------------------------------------------- */

bool vd_once(int kind)
{
    static uint32_t said;
    const uint32_t bit = 1u << kind;
    return !(__atomic_fetch_or(&said, bit, __ATOMIC_RELAXED) & bit);
}

void vd_wake_worker(void)
{
    /* The count first: a worker about to sleep then sees that it changed. */
    __atomic_add_fetch(&g_vd.work, 1, __ATOMIC_RELEASE);
    svcSignalToAddress(&g_vd.work, SignalType_Signal, 0, -1);
}

VdDec *vd_enter(void *type)
{
    /* The game's memory: it only says where to look. */
    const VdTypeHead head = type ? *(const VdTypeHead *)type : (VdTypeHead){0};
    const uint32_t place = (head.key & 0xff) - 1;
    if (head.magic != VD_MAGIC || place >= VD_MAX_DEC) {
        return NULL;
    }
    VdDec *d = &g_vd.dec[place];
    o2n_spin_lock(&g_vd.lk);
    if (d->key == head.key && !d->quit) {
        return d;
    }
    vd_leave();
    return NULL;
}

void vd_leave(void)
{
    o2n_spin_unlock(&g_vd.lk);
}

bool vd_apply(VdDec *d, const O2nVdFilled *f, const O2nVdDropped *drop, int ev, bool sdk)
{
    for (uint32_t k = 0; drop && k < drop->n; k++) {
        /* A buffer that holds only the end of the stream has no picture. */
        if (drop->pic[k] < VD_MAX_FRAMES && g_vd.frm[drop->pic[k]].refs) {
            g_vd.frm[drop->pic[k]].refs--;
        }
    }
    bool left = false; /* something for the notifier */
    for (uint32_t k = 0; f && k < f->n; k++) {
        left |= vd_event_filled(d, f->idx[k], sdk);
    }
    left |= vd_event_dec(d, ev, sdk);
    return left;
}

/* The end of a call that moved buffers or packets: what the core reported is
   done, lk given back, and the worker looks whether it can go on. The call is on
   a thread of the game, which sets events itself: nothing for the notifier. */
static void finish(VdDec *d, const O2nVdFilled *filled, const O2nVdDropped *dropped, int ev)
{
    vd_apply(d, filled, dropped, ev, true);
    vd_leave();
    vd_wake_worker();
}

/* A decoder's number in the log. */
static uint32_t number(const VdDec *d)
{
    return (uint32_t)(d - g_vd.dec) + 1;
}

/* --- requests to the worker ------------------------------------------------------- */

/* Has the worker do what (VD_REQ_*) and says how it went. It waits however long
   that takes: to go on alone would free or use memory the worker is still in. */
static bool ask_worker(VdDec *d, uint32_t what, uint32_t slot, uint64_t size)
{
    o2n_spin_lock(&d->rq);
    d->req_ok = 0;
    d->req_size = size;
    d->req_slot = slot;
    __atomic_store_n(&d->req, what, __ATOMIC_RELEASE);
    vd_wake_worker();

    uint32_t waits = 0, open;
    while ((open = __atomic_load_n(&d->req, __ATOMIC_ACQUIRE)) != VD_REQ_NONE) {
        svcWaitForAddress(&d->req, ArbitrationType_WaitIfEqual, open, ANSWER_NS);
        if (++waits == ANSWER_LATE) {
            O2N_ERR("vdec: decoder %u: the worker has not answered request %u for 5 s",
                    number(d), what);
        }
    }
    /* Before rq is free: the next request writes over it. */
    const bool done = __atomic_load_n(&d->req_ok, __ATOMIC_ACQUIRE) != 0;
    o2n_spin_unlock(&d->rq);
    return done;
}

/* --- a decoder's life --------------------------------------------------------------- */

/* The first free place, taken for a decoder; NULL: all are in use. */
static VdDec *place_take(void *type, int codec, uint16_t w, uint16_t h)
{
    o2n_spin_lock(&g_vd.lk);
    VdDec *d = g_vd.dec;
    /* The worker clears the key first and answers the request after it: until
       then the place is still being used. */
    while (d < &g_vd.dec[VD_MAX_DEC] &&
           (d->key || __atomic_load_n(&d->req, __ATOMIC_ACQUIRE) != VD_REQ_NONE)) {
        d++;
    }
    if (d == &g_vd.dec[VD_MAX_DEC]) {
        vd_leave();
        return NULL;
    }
    d->gen++; /* so that an old DecoderType or sync handle does not fit */
    d->key = number(d) | (d->gen & 0xffffff) << 8;
    d->codec = codec;
    d->w = w;
    d->h = h;
    d->type = type;
    d->event = (uint8_t *)type + VD_EVENT_OFF;
    d->ev_pend = false;
    d->quit = false;
    d->dec_n = d->dec_ns = d->dec_max = d->cvt_ns = d->nopic = 0;
    d->once = d->props_early = 0;
    o2n_vd_init(&d->c);
    vd_leave();
    return d;
}

static uint32_t initialize(void *type, int codec, uint16_t w, uint16_t h, uint32_t in_format,
                           uint32_t out_format)
{
    if (!type) {
        return O2N_VD_RC_BAD_ARG;
    }
    if (!__atomic_load_n(&g_vd.worker_up, __ATOMIC_ACQUIRE)) {
        if (vd_once(VD_ONCE_NO_WORKER)) {
            O2N_ERR("vdec: the decoder's worker is not running: no %s decoder", g_vd_codec[codec]);
        }
        return O2N_VD_RC_BAD_ARG;
    }
    if (!vd_events_up()) {
        return O2N_VD_RC_BAD_ARG;
    }
    VdDec *d = place_take(type, codec, w, h);
    if (!d) {
        O2N_ERR("vdec: more than %u video decoders at once: no %s decoder", VD_MAX_DEC,
                g_vd_codec[codec]);
        return O2N_VD_RC_BAD_ARG;
    }

    /* Making the event is a call into the SDK, so without lk. Nobody finds the
       decoder meanwhile: its key is not in the type yet. */
    memset(type, 0, TYPE_BYTES);
    const bool made = vd_event_make(d->event, "a decoder's submission-ready event");

    o2n_spin_lock(&g_vd.lk);
    if (made) {
        *(VdTypeHead *)type = (VdTypeHead){.magic = VD_MAGIC, .key = d->key};
        /* Set from the start, as the SDK's is; some games clear it before Start. */
        vd_event_set(d->event, O2N_VD_EV_SIGNAL);
    } else {
        d->key = 0;
    }
    vd_leave();
    if (!made) {
        return O2N_VD_RC_BAD_ARG;
    }
    O2N_INFO("vdec: decoder %u is for %s, %ux%u, input format %u, output format %u "
             "(decoded with libvpx, by the runtime's worker)",
             number(d), g_vd_codec[codec], w, h, in_format, out_format);
    return 0;
}

/* The SDK has each with and without a work buffer, which is not needed here. */
static uint32_t initialize_vp8(void *type, uint64_t stream_size, uint16_t w, uint16_t h,
                               uint32_t refs, uint32_t in_format, uint32_t out_format)
{
    return initialize(type, VD_VP8, w, h, in_format, out_format);
}

static uint32_t initialize_vp9(void *type, uint64_t stream_size, uint16_t w, uint16_t h,
                               uint32_t refs, uint32_t in_format, uint32_t out_format)
{
    return initialize(type, VD_VP9, w, h, in_format, out_format);
}

static uint32_t initialize_vp8_work(void *type, void *work, uint64_t work_size,
                                    uint64_t stream_size, uint16_t w, uint16_t h, uint32_t refs,
                                    uint32_t in_format, uint32_t out_format)
{
    return initialize(type, VD_VP8, w, h, in_format, out_format);
}

static uint32_t initialize_vp9_work(void *type, void *work, uint64_t work_size,
                                    uint64_t stream_size, uint16_t w, uint16_t h, uint32_t refs,
                                    uint32_t in_format, uint32_t out_format)
{
    return initialize(type, VD_VP9, w, h, in_format, out_format);
}

static uint32_t initialize_unsupported(void)
{
    if (vd_once(VD_ONCE_UNSUPPORTED)) {
        O2N_ERR("vdec: the game wants to play an H.264 or AV1 movie; it cannot, as the runtime "
                "decodes only VP8 and VP9");
    }
    return O2N_VD_RC_BAD_ARG;
}

static uint32_t finalize(void *type)
{
    VdDec *d = vd_enter(type);
    if (!d) {
        return 0;
    }
    void *event = d->event;
    d->quit = true; /* found by nobody from here on; then those who wait are let go */
    vd_event_dec_gone(d);
    vd_leave();

    ask_worker(d, VD_REQ_FREE, 0, 0);
    /* The place may be another decoder's now. The event is the game's memory, and
       neither the worker nor the notifier uses it any more. */
    ((void (*)(void *))(uintptr_t)g_vd.sdk.destroy_system_event)(event);
    ((VdTypeHead *)type)->magic = 0;
    return 0;
}

static uint32_t start(void *type)
{
    VdDec *d = vd_enter(type);
    if (!d) {
        return O2N_VD_RC_BAD_ARG;
    }
    vd_event_dec(d, o2n_vd_start(&d->c), true);
    vd_leave();
    return 0;
}

/* Stop and Flush: what waits is forgotten, the buffers stay registered. */
static uint32_t forget(void *type)
{
    VdDec *d = vd_enter(type);
    if (d) {
        O2nVdDropped dropped;
        dropped.n = 0;
        const int ev = o2n_vd_reset(&d->c, &dropped);
        finish(d, NULL, &dropped, ev);
    }
    return 0;
}

static uint32_t ready_event(void **event, void *type)
{
    VdDec *d = vd_enter(type);
    *event = NULL;
    if (!d) {
        return O2N_VD_RC_BAD_ARG;
    }
    *event = d->event;
    vd_leave();
    return 0;
}

/* --- packets --------------------------------------------------------------------- */

static uint32_t submit(uint64_t *count, void *type, const void *data, uint64_t size,
                       int64_t time, bool eos)
{
    if (size > PACKET_MAX || (!data && size)) {
        O2N_ERR("vdec: a packet of %lu bytes: refused", size);
        return O2N_VD_RC_BAD_ARG;
    }
    for (int tries = 0; tries < SUBMIT_TRIES; tries++) {
        VdDec *d = vd_enter(type);
        if (!d) {
            return O2N_VD_RC_BAD_ARG;
        }
        O2nVdCore *c = &d->c;
        const uint32_t place = (c->qhead + c->qcount) % O2N_VD_HOLD;
        if (d->in_cap[place] < size && o2n_vd_pending(c) < O2N_VD_HOLD) {
            /* Memory is the worker's to make, and it needs lk. The queue may move
               on meanwhile and the packet's place be another: look again. */
            vd_leave();
            if (ask_worker(d, VD_REQ_GROW, place, size)) {
                continue;
            }
            O2N_ERR("vdec: decoder %u: no memory for a packet of %lu bytes: refused", number(d),
                    size);
            return O2N_VD_RC_BUSY;
        }

        uint32_t slot = 0;
        int ev = O2N_VD_EV_KEEP;
        const uint32_t rc = o2n_vd_submit(c, size, time, eos, &slot, &ev);
        if (!rc) {
            /* Under lk, for the worker may take the packet as soon as that is free. */
            if (size) {
                memcpy(d->in[slot], data, size);
            }
            *count = c->submits;
        }
        vd_event_dec(d, ev, true);
        const uint32_t refused = c->refused, pictures = c->nheld, packets = c->qcount + c->busy;
        vd_leave();

        if (!rc) {
            vd_wake_worker();
        } else if (rc == O2N_VD_RC_BUSY && refused <= REFUSED_SAID) {
            O2N_INFO("vdec: decoder %u: busy (result 3603): a packet refused with %u pictures "
                     "waiting for a buffer and %u packets to decode",
                     number(d), pictures, packets);
        }
        return rc;
    }
    O2N_ERR("vdec: a packet of %lu bytes found no room after %u tries: refused", size,
            SUBMIT_TRIES);
    return O2N_VD_RC_BUSY;
}

static uint32_t submit_encrypted(void)
{
    if (vd_once(VD_ONCE_ENCRYPTED)) {
        O2N_ERR("vdec: an encrypted input buffer: protected streams are not served");
    }
    return O2N_VD_RC_BAD_ARG;
}

/* --- output buffers ----------------------------------------------------------------- */

static uint32_t register_buffer(void *type, uint32_t i, const void *pool, uint32_t image)
{
    VdDec *d = vd_enter(type);
    if (!d) {
        return O2N_VD_RC_BAD_ARG;
    }
    O2nVdFilled filled;
    O2nVdDropped dropped;
    filled.n = dropped.n = 0; /* the rest is not read, and it is large */
    int ev = O2N_VD_EV_KEEP;
    bool full = false;
    const uint32_t rc =
        o2n_vd_register(&d->c, i, vd_pool_of(pool), image, &full, &filled, &dropped, &ev);
    finish(d, &filled, &dropped, ev);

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

static uint32_t unregister_buffer(void *type, uint32_t i)
{
    VdDec *d = vd_enter(type);
    if (!d) {
        return O2N_VD_RC_BAD_ARG;
    }
    O2nVdDropped dropped;
    dropped.n = 0;
    const uint32_t rc = o2n_vd_unregister(&d->c, i, &dropped);
    finish(d, NULL, &dropped, O2N_VD_EV_KEEP);
    return rc;
}

static uint32_t acquire_output(uint32_t *index, VdSync *sync, void *type)
{
    VdDec *d = vd_enter(type);
    if (!d) {
        return O2N_VD_RC_BAD_ARG;
    }
    uint32_t i, gen;
    const uint32_t rc = o2n_vd_acquire(&d->c, &i, &gen);
    if (!rc) {
        *index = i;
        *sync = (VdSync){{VD_SYNC_MAGIC, d->key, i, gen}};
    }
    vd_leave();
    return rc;
}

/* The handle says when the game is done reading; here a picture was copied out
   by then, so there is nothing to wait for. */
static uint32_t release_output(void *type, uint32_t i, VdSync sync)
{
    uint32_t rc = O2N_VD_RC_BAD_ARG;
    VdDec *d = vd_enter(type);
    if (d) {
        O2nVdFilled filled;
        O2nVdDropped dropped;
        filled.n = dropped.n = 0;
        int ev = O2N_VD_EV_KEEP;
        rc = o2n_vd_release(&d->c, i, &filled, &dropped, &ev);
        finish(d, &filled, &dropped, ev);
    }
    if (rc) {
        O2N_ERR("vdec: Release…DecoderOutputBuffer: buffer %u is not registered", i);
    }
    return rc;
}

/* The picture's size comes twice: all of it, and what of it to show. */
static uint32_t output_properties(uint16_t *w, uint16_t *h, uint16_t *show_w, uint16_t *show_h,
                                  int64_t *time, bool *eos, void *type, uint32_t i)
{
    VdDec *d = vd_enter(type);
    if (!d) {
        return O2N_VD_RC_BAD_ARG;
    }
    const uint32_t rc = o2n_vd_props(&d->c, i, w, h, time, eos);
    if (!rc) {
        *show_w = *w;
        *show_h = *h;
    }
    const bool first_early = rc == O2N_VD_RC_NONE && ++d->props_early == 1;
    vd_leave();
    if (first_early) {
        O2N_ERR("vdec: decoder %u: picture properties asked for buffer %u before its picture "
                "came (result 3604); a movie player may then read a frame it never got",
                number(d), i);
    }
    return rc;
}

/* --- what needs no decoder ------------------------------------------------------------ */

static uint32_t nothing(void)
{
    return 0;
}

/* A page, as a size any game can take: nothing is kept in it. */
static uint32_t work_buffer(uint64_t *size, uint64_t *align)
{
    *size = 0x1000;
    *align = 0x1000;
    return 0;
}

/* --- the tables ---------------------------------------------------------------------- */

/* A function that each codec has, as F(needed, name, function). The names differ
   in the codec and, as H264's is a letter longer, in the lengths before it: len
   and len_h264 for the function's, 14 and 15 for the type's.
   Without VP9's the SDK's decoder stays; the others not every game has. AV1's and
   H264's never find a decoder, but a function the game calls must be here. */
#define FOR_CODEC(F, needed, len, codec, type_len, before, after, args, args2, fn)       \
    F(needed, "_ZN2nn5codec" #len before codec "Decoder" after "E" args                  \
              "PNS0_" #type_len codec "DecoderTypeE" args2, fn)
#define FOR_EACH_CODEC(F, vp9_needed, len, len_h264, before, after, args, args2, fn)     \
    FOR_CODEC(F, vp9_needed, len, "Vp9", 14, before, after, args, args2, fn)             \
    FOR_CODEC(F, false, len, "Vp8", 14, before, after, args, args2, fn)                  \
    FOR_CODEC(F, false, len, "Av1", 14, before, after, args, args2, fn)                  \
    FOR_CODEC(F, false, len_h264, "H264", 15, before, after, args, args2, fn)

#define FORMATS "NS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormatE"

/* clang-format off */
#define HOOKS(F)                                                                         \
    F(true, "_ZN2nn5codec5video10InitializeEv", nothing)                                 \
    F(true, "_ZN2nn5codec5video8FinalizeEv", nothing)                                    \
    F(true, "_ZN2nn5codec29CalculateVp9DecoderWorkBufferEPmS1_mtt", work_buffer)         \
    F(false, "_ZN2nn5codec29CalculateVp8DecoderWorkBufferEPmS1_mtt", work_buffer)        \
    F(false, "_ZN2nn5codec29CalculateAv1DecoderWorkBufferEPmS1_mtt", work_buffer)        \
    F(false, "_ZN2nn5codec30CalculateH264DecoderWorkBufferEPmS1_mtt", work_buffer)       \
    FOR_CODEC(F, true, 20, "Vp9", 14, "Initialize", "", "", "Pvmmttj" FORMATS, initialize_vp9_work) \
    FOR_CODEC(F, true, 20, "Vp9", 14, "Initialize", "", "", "mttj" FORMATS, initialize_vp9) \
    FOR_CODEC(F, false, 20, "Vp8", 14, "Initialize", "", "", "Pvmmttj" FORMATS, initialize_vp8_work) \
    FOR_CODEC(F, false, 20, "Vp8", 14, "Initialize", "", "", "mttj" FORMATS, initialize_vp8) \
    FOR_CODEC(F, false, 20, "Av1", 14, "Initialize", "", "", "Pvmmttj" FORMATS, initialize_unsupported) \
    FOR_CODEC(F, false, 20, "Av1", 14, "Initialize", "", "", "mttj" FORMATS, initialize_unsupported) \
    FOR_CODEC(F, false, 21, "H264", 15, "Initialize", "", "",                            \
              "Pvmmttj" FORMATS "NS0_22VideoDecoderOutputModeEPKvm", initialize_unsupported) \
    FOR_CODEC(F, false, 21, "H264", 15, "Initialize", "", "", "Pvmmttj" FORMATS "PKvm", initialize_unsupported) \
    FOR_CODEC(F, false, 21, "H264", 15, "Initialize", "", "", "mttj" FORMATS "PKvm", initialize_unsupported) \
    FOR_EACH_CODEC(F, true, 18, 19, "Finalize", "", "", "", finalize)                    \
    FOR_EACH_CODEC(F, true, 15, 16, "Start", "", "", "", start)                          \
    FOR_EACH_CODEC(F, true, 14, 15, "Stop", "", "", "", forget)                          \
    FOR_EACH_CODEC(F, true, 15, 16, "Flush", "", "", "", forget)                         \
    FOR_EACH_CODEC(F, true, 33, 34, "Get", "SubmissionReadyEvent", "PPNS_2os15SystemEventTypeE", "", ready_event) \
    FOR_EACH_CODEC(F, true, 24, 25, "Register", "Buffer", "", "jPNS0_25VideoDecoderImagePoolTypeEj", register_buffer) \
    FOR_EACH_CODEC(F, true, 26, 27, "Unregister", "Buffer", "", "j", unregister_buffer)  \
    FOR_EACH_CODEC(F, true, 27, 28, "Submit", "InputBuffer", "Pm", "PKvmNS_8TimeSpanEb", submit) \
    FOR_EACH_CODEC(F, false, 36, 37, "SubmitEncrypted", "InputBuffer", "Pm",             \
                   "PKNS0_18EncryptionPropertyEPKvmNS_8TimeSpanEb", submit_encrypted)    \
    FOR_EACH_CODEC(F, true, 29, 30, "Acquire", "OutputBuffer", "PjPNS_2gs16NativeSyncHandleE", "", acquire_output) \
    FOR_EACH_CODEC(F, true, 29, 30, "Release", "OutputBuffer", "", "jNS_2gs16NativeSyncHandleE", release_output) \
    FOR_EACH_CODEC(F, true, 35, 36, "Get", "OutputBufferProperties", "PtS1_S1_S1_PNS_8TimeSpanEPb", "j", output_properties) \
    F(true, "_ZN2nn5codec25MakeDecodeImagePreferenceEttNS0_24VideoDecoderOutputFormatENS0_9CodecModeE", vd_pref) \
    F(true, "_ZN2nn5codec31CalculateDecoderImagePoolBufferEPmS1_RKNS0_27VideoDecoderImagePreferenceEj", vd_pool_size) \
    F(true, "_ZN2nn5codec26InitializeDecoderImagePoolEPNS0_25VideoDecoderImagePoolTypeEPvmRKNS0_27VideoDecoderImagePreferenceEjNS0_9CodecModeE", vd_pool_init) \
    F(true, "_ZN2nn5codec24FinalizeDecoderImagePoolEPNS0_25VideoDecoderImagePoolTypeE", vd_pool_fin) \
    F(false, "_ZN2nn5codec31InitializeDecoderAliasImagePoolEPNS0_25VideoDecoderImagePoolTypeENS_2gs17NativeImageHandleEj", vd_pool_alias) \
    F(false, "_ZN2nn5codec36GetDecoderImagePoolNativeImageHandleEPKNS0_25VideoDecoderImagePoolTypeEj", vd_pool_native) \
    F(true, "_ZN2nn5codec26ReadDecoderOutputImageNv12EPKNS0_25VideoDecoderImagePoolTypeEjttttPvmmS4_mm", vd_read_nv12) \
    F(false, "_ZN2nn5codec26ReadDecoderOutputImageRgbaEPKNS0_25VideoDecoderImagePoolTypeEjttttPvmm", vd_read_rgba) \
    F(false, "_ZN2nn5codec26ReadDecoderOutputImageBgraEPKNS0_25VideoDecoderImagePoolTypeEjttttPvmm", vd_read_bgra) \
    F(false, "_ZN2nn5codec29ReadDecoderOutputImageRgbaHdrEPKNS0_25VideoDecoderImagePoolTypeEjttttPvmm", vd_read_hdr) \
    F(false, "_ZN2nn5codec34ReadDecoderOutputImageRgbaHdrFloatEPKNS0_25VideoDecoderImagePoolTypeEjttttPvmm", vd_read_hdr) \
    F(true, "_ZN2nn2gs17TryWaitNativeSyncERKNS0_16NativeSyncHandleE", vd_sync_trywait)   \
    F(false, "_ZN2nn2gs14WaitNativeSyncERKNS0_16NativeSyncHandleE", vd_sync_wait)        \
    F(false, "_ZN2nn2gs19TimedWaitNativeSyncERKNS0_16NativeSyncHandleENS_8TimeSpanE", vd_sync_timedwait) \
    F(true, "_ZN2nn6syncpt3sdk20CreateSyncPointEventEPNS1_18SyncPointEventTypeE", vd_spt_create) \
    F(true, "_ZN2nn6syncpt3sdk21DestroySyncPointEventEPNS1_18SyncPointEventTypeE", vd_spt_destroy) \
    F(true, "_ZN2nn6syncpt3sdk21RequestSyncPointEventEPNS1_18SyncPointEventTypeERKNS1_15SyncPointHandleE", vd_spt_request) \
    F(true, "_ZN2nn6syncpt3sdk20CancelSyncPointEventEPNS1_18SyncPointEventTypeE", vd_spt_cancel) \
    F(false, "_ZN2nn6syncpt3sdk21TryWaitSyncPointEventEPKNS1_18SyncPointEventTypeE", vd_spt_trywait) \
    F(true, "_ZN2nn6syncpt3sdk25InitializeMultiWaitHolderEPNS_2os19MultiWaitHolderTypeEPNS1_18SyncPointEventTypeE", vd_spt_holder)

/* One list for both, so that they cannot come apart. */
#define AS_HOOK(needed, name, fn)     {name, (uint64_t)(uintptr_t)(fn)},
#define AS_OPTIONAL(needed, name, fn) !(needed),
const O2nHookDef g_o2n_vdec_hooks[] = {HOOKS(AS_HOOK)};
const bool g_o2n_vdec_hook_optional[] = {HOOKS(AS_OPTIONAL)};
const uint32_t g_o2n_vdec_hook_count = O2N_ARRAY_SIZE(g_o2n_vdec_hooks);
_Static_assert(O2N_ARRAY_SIZE(g_o2n_vdec_hooks) <= O2N_HOOK_TABLE_MAX, "boot takes no more");

#define SDK(field) offsetof(O2nVdecSdk, field)
const O2nHookSym g_o2n_vdec_syms[] = {
    {"_ZN2nn2os17CreateSystemEventEPNS0_15SystemEventTypeENS0_14EventClearModeEb", SDK(create_system_event), false, false},
    {"_ZN2nn2os17SignalSystemEventEPNS0_15SystemEventTypeE", SDK(signal_system_event), false, false},
    {"_ZN2nn2os16ClearSystemEventEPNS0_15SystemEventTypeE", SDK(clear_system_event), false, false},
    {"_ZN2nn2os18TryWaitSystemEventEPNS0_15SystemEventTypeE", SDK(trywait_system_event), false, false},
    {"_ZN2nn2os18DestroySystemEventEPNS0_15SystemEventTypeE", SDK(destroy_system_event), false, false},
    {"_ZN2nn2os25InitializeMultiWaitHolderEPNS0_19MultiWaitHolderTypeEPNS0_15SystemEventTypeE", SDK(holder_system_event), false, false},
    {"_ZN2nn2os12CreateThreadEPNS0_10ThreadTypeEPFvPvES3_S3_mi", SDK(create_thread), false, false},
    {"_ZN2nn2os11StartThreadEPNS0_10ThreadTypeE", SDK(start_thread), false, false},
    {"_ZN2nn2os13SetThreadNameEPNS0_10ThreadTypeEPKc", SDK(set_thread_name), false, true},
};
/* clang-format on */
const uint32_t g_o2n_vdec_sym_count = O2N_ARRAY_SIZE(g_o2n_vdec_syms);
