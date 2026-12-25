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

   g_vd.lk covers the state (vd_enter, vd_leave). The worker is asked only
   without it. */

#include <string.h>
#include <switch.h>

#include "o2n/log.h"
#include "o2n/util.h"
#include "vdec_priv.h"

#define PACKET_MAX   (16ull << 20) /* no real packet comes near it */
#define SUBMIT_TRIES 4
#define ANSWER_LATE  5 /* s without an answer, after which it is worth a line */
#define FORGET_SAID  8 /* lines about a Stop or Flush */
#define REFUSED_SAID 4 /* players run into a full queue all the time */

_Static_assert(VD_MAX_DEC < 0xff, "a key's low byte is the place, from 1");

struct VdState g_vd = {.lk = O2N_SPIN_INIT};

const char *const g_vd_codec[] = {
    [VD_VP8] = "VP8", [VD_VP9] = "VP9", [VD_H264] = "H.264", [VD_AV1] = "AV1"};

/* --- for all vdec files --------------------------------------------------------- */

bool vd_once(int kind)
{
    static uint32_t said;
    const uint32_t bit = 1u << kind;
    return !(__atomic_fetch_or(&said, bit, __ATOMIC_RELAXED) & bit);
}

/* Most calls have two results. */
static uint32_t accepted(bool yes)
{
    return yes ? 0 : O2N_VD_RC_BAD_ARG;
}

uint32_t vd_refuse(int kind, const char *text)
{
    if (vd_once(kind)) {
        O2N_ERR("vdec: %s", text);
    }
    return accepted(false);
}

VdDec *vd_enter(const VdType *type)
{
    /* The game's memory: it only says where to look. */
    const VdMark mark = type ? type->mark : (VdMark){0};
    const uint32_t place = (mark.key & 0xff) - 1;
    if (mark.magic != VD_MAGIC || place >= VD_MAX_DEC) {
        return NULL;
    }
    VdDec *d = &g_vd.dec[place];
    vd_hold();
    if (d->key == mark.key && !d->quit) {
        return d;
    }
    vd_leave();
    return NULL;
}

bool vd_apply(VdDec *d, const O2nVdOutcome *o, bool sdk)
{
    for (uint32_t k = 0; k < o->ndropped; k++) {
        VdFrame *f = &g_vd.frame[o->dropped[k]];
        f->users -= f->users != 0;
    }
    bool left = false; /* something for the notifier */
    for (uint32_t k = 0; k < o->nfilled; k++) {
        left |= vd_event_filled(d, o->filled[k], sdk);
    }
    left |= vd_event_dec(d, o->ev, sdk);
    return left;
}

/* The end of a call that moved buffers: what the core reported is done, and the
   worker looks whether it can go on. The call is on a thread of the game, which
   sets events itself: nothing for the notifier. */
static void finish(VdDec *d, const O2nVdOutcome *o)
{
    vd_apply(d, o, true);
    vd_leave();
    vpx_ring(&g_vd.worker.work);
}

/* --- requests to the worker ------------------------------------------------------- */

/* Has the worker do `want`, for a packet's place that is to have `size` bytes if
   it is VD_REQ_GROW, and says how it went. It waits however long that takes: to
   go on alone would free or use memory the worker is still in. */
static bool ask_worker(VdDec *d, uint32_t want, uint32_t place, uint64_t size)
{
    o2n_spin_lock(&d->ask.turn);
    d->grow.place = place;
    d->grow.size = size;
    vpx_ask(&d->ask, want, &g_vd.worker);
    for (uint32_t waits = 1; vpx_asked(&d->ask); waits++) {
        vpx_ask_wait(&d->ask, want);
        if (waits == ANSWER_LATE) {
            O2N_ERR("vdec: decoder %u: the worker has not answered request %u for %u s",
                    vd_number(d), want, ANSWER_LATE);
        }
    }
    const bool done = __atomic_load_n(&d->done, __ATOMIC_ACQUIRE);
    o2n_spin_unlock(&d->ask.turn);
    return done;
}

/* --- a decoder's life --------------------------------------------------------------- */

/* The first free place, taken for a decoder; NULL: all are in use. */
static VdDec *place_take(VdType *type, int codec, uint16_t w, uint16_t h)
{
    vd_hold();
    VdDec *d = g_vd.dec;
    /* The worker clears the key first and answers the request after it: until
       then the place is still being used. */
    while (d < &g_vd.dec[VD_MAX_DEC] && (d->key || vpx_asked(&d->ask))) {
        d++;
    }
    if (d == &g_vd.dec[VD_MAX_DEC]) {
        vd_leave();
        return NULL;
    }
    d->uses++;
    d->key = vd_number(d) | (d->uses & 0xffffff) << 8;
    d->codec = codec;
    d->w = w;
    d->h = h;
    d->event = type->event;
    d->ev_left = O2N_VD_EV_KEEP;
    d->quit = false;
    d->decoded = (VpxTally){0};
    d->no_picture = 0;
    d->told = d->props_early = 0;
    o2n_vd_init(&d->core);
    vd_leave();
    return d;
}

/* The decoder's event is made, by a call into the SDK and so without the lock;
   nobody finds the decoder meanwhile. Then the type gets its mark. */
static bool publish(VdType *type, VdDec *d)
{
    memset(type, 0, sizeof(*type));
    const bool made = vd_event_make(type->event, "a decoder's submission-ready event");
    vd_hold();
    if (made) {
        type->mark = (VdMark){.magic = VD_MAGIC, .key = d->key};
        /* Set from the start, as the SDK's is; some games clear it before Start. */
        vd_event_set(type->event, O2N_VD_EV_SIGNAL);
    } else {
        d->key = 0;
    }
    vd_leave();
    return made;
}

/* A place, if a decoder can be had now; else NULL and a line in the log. */
static VdDec *place_for(VdType *type, int codec, uint16_t w, uint16_t h)
{
    if (!vpx_worker_runs(&g_vd.worker)) {
        if (vd_once(VD_ONCE_NO_WORKER)) {
            O2N_ERR("vdec: the decoder's worker is not running: no %s decoder", g_vd_codec[codec]);
        }
        return NULL;
    }
    if (!vd_events_up()) {
        return NULL;
    }
    VdDec *d = place_take(type, codec, w, h);
    if (!d) {
        O2N_ERR("vdec: %u decoders are in use, there is no place for a %s one", VD_MAX_DEC,
                g_vd_codec[codec]);
    }
    return d;
}

static uint32_t initialize(VdType *type, int codec, uint16_t w, uint16_t h, uint32_t in_format,
                           uint32_t out_format)
{
    VdDec *d = type ? place_for(type, codec, w, h) : NULL;
    const bool made = d && publish(type, d);
    if (made) {
        O2N_INFO("vdec: decoder %u is for %s, %ux%u, input format %u, output format %u "
                 "(decoded with libvpx, by the runtime's worker)",
                 vd_number(d), g_vd_codec[codec], w, h, in_format, out_format);
    }
    return accepted(made);
}

/* The SDK has each with and without a work buffer, which is not needed here. */
static uint32_t initialize_vp8(VdType *type, uint64_t stream_size, uint16_t w, uint16_t h,
                               uint32_t refs, uint32_t in_format, uint32_t out_format)
{
    return initialize(type, VD_VP8, w, h, in_format, out_format);
}

static uint32_t initialize_vp9(VdType *type, uint64_t stream_size, uint16_t w, uint16_t h,
                               uint32_t refs, uint32_t in_format, uint32_t out_format)
{
    return initialize(type, VD_VP9, w, h, in_format, out_format);
}

static uint32_t initialize_vp8_work(VdType *type, void *work, uint64_t work_size,
                                    uint64_t stream_size, uint16_t w, uint16_t h, uint32_t refs,
                                    uint32_t in_format, uint32_t out_format)
{
    return initialize(type, VD_VP8, w, h, in_format, out_format);
}

static uint32_t initialize_vp9_work(VdType *type, void *work, uint64_t work_size,
                                    uint64_t stream_size, uint16_t w, uint16_t h, uint32_t refs,
                                    uint32_t in_format, uint32_t out_format)
{
    return initialize(type, VD_VP9, w, h, in_format, out_format);
}

static uint32_t initialize_unsupported(void)
{
    return vd_refuse(VD_ONCE_UNSUPPORTED,
                     "the game wants to play an H.264 or AV1 movie; it cannot, as the runtime "
                     "decodes only VP8 and VP9");
}

static uint32_t finalize(VdType *type)
{
    VdDec *d = vd_enter(type);
    if (!d) {
        return 0;
    }
    d->quit = true; /* found by nobody from here on; then those who wait are let go */
    vd_event_dec_gone(d);
    vd_leave();

    ask_worker(d, VD_REQ_FREE, 0, 0);
    /* The place may be another decoder's now. The event is the game's memory, and
       neither the worker nor the notifier uses it any more. */
    ((void (*)(void *))(uintptr_t)g_vd.sdk[VD_SDK_destroy_system_event])(type->event);
    type->mark.magic = 0;
    return 0;
}

static uint32_t start(VdType *type)
{
    VdDec *d = vd_enter(type);
    if (d) {
        vd_event_dec(d, o2n_vd_wants_more(&d->core) ? O2N_VD_EV_SIGNAL : O2N_VD_EV_KEEP, true);
        vd_leave();
    }
    return accepted(d);
}

/* Stop and Flush: what waits is forgotten, the buffers stay registered. */
static uint32_t forget(VdType *type)
{
    static uint32_t said;
    VdDec *d = vd_enter(type);
    if (d) {
        O2nVdOutcome led;
        o2n_vd_reset(&d->core, &led);
        const uint32_t out = o2n_vd_awaited(&d->core);
        finish(d, &led);
        if (out && __atomic_fetch_add(&said, 1, __ATOMIC_RELAXED) < FORGET_SAID) {
            O2N_INFO("vdec: decoder %u: Stop or Flush while the game has %u buffer(s) whose "
                     "picture has not come; their handles stay unreached",
                     vd_number(d), out);
        }
    }
    return 0;
}

static uint32_t ready_event(void **event, VdType *type)
{
    VdDec *d = vd_enter(type);
    *event = d ? type->event : NULL;
    if (d) {
        vd_leave();
    }
    return accepted(d);
}

/* --- packets --------------------------------------------------------------------- */

/* Enters the decoder, with memory for a packet of `size` bytes at the place it
   will get, or with a full queue. Else the result for the game. */
static uint32_t enter_to_submit(const VdType *type, uint64_t size, VdDec **entered)
{
    for (int tries = 0; tries < SUBMIT_TRIES; tries++) {
        VdDec *d = *entered = vd_enter(type);
        const int32_t place = d ? o2n_vd_next_place(&d->core) : -1;
        if (place < 0 || d->packet[place].cap >= size) {
            return accepted(d);
        }
        /* Memory is the worker's to make, and it needs the lock. The queue may
           move on meanwhile and the packet's place be another: look again. */
        vd_leave();
        if (!ask_worker(d, VD_REQ_GROW, (uint32_t)place, size)) {
            O2N_ERR("vdec: decoder %u: no memory for a packet of %lu bytes: refused",
                    vd_number(d), size);
            return O2N_VD_RC_BUSY; /* there may be some at the next try */
        }
    }
    O2N_ERR("vdec: a packet of %lu bytes found no room after %u tries: refused", size,
            SUBMIT_TRIES);
    return O2N_VD_RC_BUSY; /* the game submits it again */
}

static uint32_t submit(uint64_t *count, VdType *type, const void *data, uint64_t size,
                       int64_t time, bool eos)
{
    if (size > PACKET_MAX || (!data && size)) {
        O2N_ERR("vdec: a packet of %lu bytes: refused", size);
        return accepted(false);
    }
    VdDec *d;
    const uint32_t refusal = enter_to_submit(type, size, &d);
    if (refusal) {
        return refusal;
    }
    O2nVdCore *c = &d->core;
    const int32_t place = o2n_vd_next_place(c);
    const bool taken = o2n_vd_submit(c, (O2nVdPacket){.size = size, .ts = time, .eos = eos});
    if (taken) {
        /* In the lock, for the worker may take the packet right after it. */
        if (size) {
            memcpy(d->packet[place].at, data, size);
        }
        *count = c->submits;
    }
    vd_event_dec(d, o2n_vd_wants_more(c) ? O2N_VD_EV_SIGNAL : O2N_VD_EV_CLEAR, true);
    const uint32_t refused = c->refused, pictures = c->nheld;
    const uint32_t packets = o2n_vd_pending(c) - pictures;
    vd_leave();

    if (taken) {
        vpx_ring(&g_vd.worker.work);
    } else if (refused <= REFUSED_SAID) {
        O2N_INFO("vdec: decoder %u: the queue is full, so a packet is refused until later; "
                 "%u pictures and %u packets are waiting",
                 vd_number(d), pictures, packets);
    }
    return taken ? 0 : O2N_VD_RC_BUSY;
}

static uint32_t submit_encrypted(void)
{
    return vd_refuse(VD_ONCE_ENCRYPTED, "the game submits encrypted packets, which the runtime "
                                        "cannot decode: refused");
}

/* --- output buffers ----------------------------------------------------------------- */

static uint32_t register_buffer(VdType *type, uint32_t i, const void *pool, uint32_t image)
{
    VdDec *d = vd_enter(type);
    bool known = false;
    if (d) {
        O2nVdOutcome led;
        known = o2n_vd_register(&d->core, i, vd_pool_of(pool), image, &led);
        finish(d, &led);
        if (!known) {
            O2N_ERR("vdec: decoder %u: the game registers buffer %u, but there are only %u",
                    vd_number(d), i, O2N_VD_BUFS);
        } else if (led.not_offered && vd_once(VD_ONCE_FIFO)) {
            O2N_ERR("vdec: Register…DecoderBuffer %u: %u buffers are acquirable already; this "
                    "one is not",
                    i, O2N_VD_FIFO);
        }
    }
    return accepted(known);
}

static uint32_t unregister_buffer(VdType *type, uint32_t i)
{
    VdDec *d = vd_enter(type);
    bool known = false;
    if (d) {
        O2nVdOutcome led;
        known = o2n_vd_unregister(&d->core, i, &led);
        vd_event_buffer_gone(d, i);
        finish(d, &led);
    }
    return accepted(known);
}

static uint32_t acquire_output(uint32_t *index, VdSync *sync, VdType *type)
{
    VdDec *d = vd_enter(type);
    O2nVdTicket ticket;
    const bool any = d && o2n_vd_acquire(&d->core, &ticket);
    if (any) {
        *index = ticket.buf;
        *sync = (VdSync){.magic = VD_SYNC_MAGIC, .key = d->key, .ticket = ticket};
    }
    if (d) {
        vd_leave();
    }
    return d && !any ? O2N_VD_RC_NONE : accepted(any);
}

/* The handle says when the game is done reading; here a picture was copied out
   by then, so there is nothing to wait for. */
static uint32_t release_output(VdType *type, uint32_t i, VdSync sync)
{
    VdDec *d = vd_enter(type);
    bool known = false;
    if (d) {
        O2nVdOutcome led;
        known = o2n_vd_release(&d->core, i, &led);
        finish(d, &led);
    }
    if (!known) {
        O2N_ERR("vdec: the game releases output buffer %u, which is not registered", i);
    }
    return accepted(known);
}

/* The picture's size comes twice: all of it, and what of it to show. */
static uint32_t output_properties(uint16_t *w, uint16_t *h, uint16_t *show_w, uint16_t *show_h,
                                  int64_t *time, bool *eos, VdType *type, uint32_t i)
{
    VdDec *d = vd_enter(type);
    const O2nVdPicture *p = d ? o2n_vd_picture(&d->core, i) : NULL;
    const bool early = d && !p && i < O2N_VD_BUFS;
    const bool first_early = early && ++d->props_early == 1;
    if (p) {
        *w = *show_w = p->w;
        *h = *show_h = p->h;
        *time = p->ts;
        *eos = p->eos;
    }
    if (d) {
        vd_leave();
    }
    if (first_early) {
        O2N_ERR("vdec: decoder %u: the game asks for the properties of buffer %u before its "
                "picture came; it is told to ask later (said once, then only counted)",
                vd_number(d), i);
    }
    return early ? O2N_VD_RC_NONE : accepted(p);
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
static const O2nHookDef k_hooks[] = {HOOKS(AS_HOOK)};
static const bool k_may_lack[] = {HOOKS(AS_OPTIONAL)};
_Static_assert(O2N_ARRAY_SIZE(k_hooks) <= O2N_HOOK_TABLE_MAX, "boot takes no more");

/* The SDK's functions that are called here: all in nn::os. */
#define OS(rest, field, ...) \
    {.name = "_ZN2nn2os" rest, .off = VD_SDK_##field * sizeof(uint64_t), ##__VA_ARGS__},
static const O2nHookSym k_needs[] = {
    OS("17CreateSystemEventEPNS0_15SystemEventTypeENS0_14EventClearModeEb", create_system_event)
    OS("17SignalSystemEventEPNS0_15SystemEventTypeE", signal_system_event)
    OS("16ClearSystemEventEPNS0_15SystemEventTypeE", clear_system_event)
    OS("18TryWaitSystemEventEPNS0_15SystemEventTypeE", trywait_system_event)
    OS("18DestroySystemEventEPNS0_15SystemEventTypeE", destroy_system_event)
    OS("25InitializeMultiWaitHolderEPNS0_19MultiWaitHolderTypeEPNS0_15SystemEventTypeE", holder_system_event)
    OS("12CreateThreadEPNS0_10ThreadTypeEPFvPvES3_S3_mi", create_thread)
    OS("11StartThreadEPNS0_10ThreadTypeE", start_thread)
    OS("13SetThreadNameEPNS0_10ThreadTypeEPKc", set_thread_name, .optional = true)
};
/* clang-format on */

const O2nPlayer g_o2n_vdec_player = {
    .hooks = k_hooks,
    .may_lack = k_may_lack,
    .hook_count = O2N_ARRAY_SIZE(k_hooks),
    .needs = k_needs,
    .need_count = O2N_ARRAY_SIZE(k_needs),
    .sdk = g_vd.sdk,
    .start = vd_worker_start,
};
