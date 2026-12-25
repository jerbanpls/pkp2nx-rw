/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The worker of the nn::codec decoders: one libnx thread that decodes the
   packets of all of them in turn with libvpx, keeps the pictures as NV12, and
   tells the protocol (vdec_core.c). It also makes and frees all their memory,
   which the game's threads ask it for. */

#include <string.h>
#include <switch.h>

#include "o2n/arena.h"
#include "o2n/log.h"
#include "o2n/yuv.h"
#include "vdec_priv.h"
#include "vpx_glue.h"

#define REPORT_PACKETS    600u /* 10 to 20 s of a movie between two reports */
#define PACKET_BUFFER_MIN (64u << 10)

/* libvpx for each decoder, by its place in g_vd.dec. */
static O2nVpxCodec g_codec[VD_MAX_DEC];

static O2nVpxCodec *codec_of(const VdDec *d)
{
    return &g_codec[d - g_vd.dec];
}

/* --- pictures ----------------------------------------------------------------- */

/* A picture that nobody needs, for the caller now: best one with room for `size`
   bytes, then one without memory. NULL: there is none. */
static VdFrame *frame_claim(uint32_t size)
{
    enum { NO_ROOM, EMPTY, FITS };
    VdFrame *f = NULL;
    int best = -1;
    vd_hold();
    for (VdFrame *at = g_vd.frame; at < g_vd.frame + VD_FRAMES && best != FITS; at++) {
        const int is = !at->room.at ? EMPTY : at->room.cap >= size ? FITS : NO_ROOM;
        if (!at->users && is > best) {
            best = is;
            f = at;
        }
    }
    if (f) {
        f->users = 1;
    }
    vd_leave();
    return f;
}

/* The same, with the room. NULL, and a line in the log once: it cannot be had. */
static VdFrame *frame_get(VdDec *d, uint32_t size)
{
    VdFrame *f = frame_claim(size);
    if (f && f->room.cap < size) {
        /* No buffer has it, so no thread of the game reads it. */
        o2n_vpx_free(f->room.at);
        uint8_t *mem = o2n_vpx_block(size);
        vd_hold();
        f->room = (VpxRoom){.at = mem, .cap = mem ? size : 0};
        f->users = mem != NULL;
        vd_leave();
        if (!mem && vpx_first(&d->told, VPX_TOLD_NO_MEMORY)) {
            O2N_ERR("vdec: decoder %u: a picture is dropped, for there is no memory (%u bytes)",
                    vd_number(d), size);
        }
        return mem ? f : NULL;
    }
    if (!f && vpx_first(&d->told, VPX_TOLD_NO_MEMORY)) {
        O2N_ERR("vdec: decoder %u: a picture is dropped, for all %u are in use", vd_number(d),
                VD_FRAMES);
    }
    return f;
}

/* --- libvpx -------------------------------------------------------------------- */

static bool codec_open(const VdDec *d)
{
    const O2nVpxStream stream = {.who = "vdec", .number = vd_number(d),
                                 .vp9 = d->codec == VD_VP9, .w = d->w, .h = d->h};
    const bool open = o2n_vpx_open(codec_of(d), &stream);
    if (open) {
        O2N_INFO("vdec: decoder %u: libvpx %s, %s decoder, %d threads", vd_number(d),
                 vpx_codec_version_str(), g_vd_codec[d->codec], O2N_VPX_THREADS);
    }
    return open;
}

/* Decodes a packet. NULL: no picture that can be shown came of it. */
static const vpx_image_t *codec_decode(VdDec *d, const uint8_t *data, uint64_t size)
{
    const vpx_image_t *im;
    const uint64_t from = vpx_now();
    o2n_vpx_decode(codec_of(d), data, size, &d->told, &im);
    vpx_tally(&d->decoded, vpx_now() - from);
    if (im && im->fmt != VPX_IMG_FMT_I420) {
        if (vpx_first(&d->told, VPX_TOLD_LAYOUT)) {
            O2N_ERR("vdec: decoder %u: libvpx format 0x%x cannot be converted (only 8-bit 4:2:0 can): dropped",
                    vd_number(d), im->fmt);
        }
        im = NULL;
    }
    if (im && (im->d_w > UINT16_MAX || im->d_h > UINT16_MAX)) {
        im = NULL;
    }
    d->no_picture += !im;
    return im;
}

/* Keeps what libvpx decoded as a picture for the game. */
static VdFrame *frame_from(VdDec *d, const vpx_image_t *im)
{
    const int w = (int)im->d_w, h = (int)im->d_h;
    const uint64_t from = vpx_now();
    if ((w != d->w || h != d->h) && vpx_first(&d->told, VPX_TOLD_SIZE)) {
        O2N_INFO("vdec: decoder %u: pictures are %ux%u (made for %ux%u)", vd_number(d), im->d_w,
                 im->d_h, d->w, d->h);
    }
    VdFrame *f = frame_get(d, (uint32_t)o2n_nv12_bytes(w, h).all);
    if (f) {
        o2n_vpx_to_nv12(im, f->room.at, w, h);
        f->w = (uint16_t)w;
        f->h = (uint16_t)h;
        f->colours = o2n_vpx_colours(im, h);
        d->decoded.to_nv12 += vpx_now() - from;
    }
    return f;
}

/* --- packets ---------------------------------------------------------------------- */

/* The pictures of all decoders that have memory. */
static uint32_t frames_there(size_t *bytes)
{
    uint32_t there = 0;
    *bytes = 0;
    vd_hold();
    for (const VdFrame *f = g_vd.frame; f < g_vd.frame + VD_FRAMES; f++) {
        there += f->room.at != NULL;
        *bytes += f->room.cap;
    }
    vd_leave();
    return there;
}

static void report(const VdDec *d, const char *when)
{
    const O2nVpxCodec *c = codec_of(d);
    const VpxTally *t = &d->decoded;
    const VpxMs mean = vpx_mean(t->ns, t->packets), nv12 = vpx_mean(t->to_nv12, t->packets);
    const uint32_t reads = __atomic_load_n(&g_vd.reads, __ATOMIC_RELAXED);
    const uint32_t black = __atomic_load_n(&g_vd.reads_black, __ATOMIC_RELAXED);
    const uint32_t early = d->props_early;
    size_t bytes;
    const uint32_t frames = frames_there(&bytes);
    O2N_INFO_LONG("vdec: %s decoder %u%s: %lu packets: libvpx " VPX_MS " ms a packet (longest "
                  "%lu ms), to NV12 " VPX_MS " ms, %lu gave no picture; %u frame buffers, %lu "
                  "MiB; %u pictures, %lu MiB; the game read %u, %u of them black, and asked "
                  "for the properties too early %u times",
                  g_vd_codec[d->codec], vd_number(d), when, (unsigned long)t->packets, mean.ms,
                  mean.part, (unsigned long)(t->longest / 1000000u), nv12.ms, nv12.part,
                  (unsigned long)d->no_picture, o2n_vpx_blocks(c), (unsigned long)(c->bytes >> 20),
                  frames, (unsigned long)(bytes >> 20), reads, black, early);
}

/* --- packets ---------------------------------------------------------------------- */

/* Hands in what came of a job. True: the decoder's first picture. */
static bool job_done(VdDec *d, const O2nVdJob *job, const VdFrame *f)
{
    const uint16_t pic = f ? (uint16_t)(f - g_vd.frame) : O2N_VD_NO_PIC;
    O2nVdOutcome led;
    vd_hold();
    const uint64_t before = d->core.pictures;
    o2n_vd_done(&d->core, job, pic, f ? f->w : 0, f ? f->h : 0, &led);
    const bool notify = vd_apply(d, &led, false);
    const bool first = !before && d->core.pictures;
    vd_leave();
    if (notify) {
        vpx_ring(&g_vd.notifier);
    }
    return first;
}

/* The next packet of d, if it has one. */
static bool serve_packet(VdDec *d)
{
    O2nVpxCodec *c = codec_of(d);
    O2nVdJob job;
    vd_hold();
    const bool got = d->key && !d->quit && o2n_vd_take(&d->core, &job);
    vd_leave();
    if (!got) {
        return false;
    }
    if (job.reopen) {
        o2n_vpx_close(c); /* another stream, from a key frame on */
    }
    const VdFrame *f = NULL;
    if (job.packet.size && (c->open || codec_open(d))) {
        const vpx_image_t *im = codec_decode(d, d->packet[job.place].at, job.packet.size);
        f = im ? frame_from(d, im) : NULL;
    }
    const uint64_t packets = d->decoded.packets;
    if (job_done(d, &job, f)) {
        O2N_INFO("vdec: %s decoder %u: first picture %ux%u", g_vd_codec[d->codec], vd_number(d),
                 f ? f->w : 0, f ? f->h : 0);
    }
    if (job.packet.eos) {
        O2N_INFO("vdec: %s decoder %u: end of stream after %lu packets", g_vd_codec[d->codec],
                 vd_number(d), (unsigned long)packets);
    }
    if (packets && packets % REPORT_PACKETS == 0) {
        report(d, "");
    }
    return true;
}

/* --- what the game's threads ask for ------------------------------------------------ */

/* A bigger buffer for a place in the packet queue: a quarter more than asked for,
   so that a stream does not have it grow packet by packet. */
static bool grow_packet(VdDec *d, uint32_t place, uint64_t size)
{
    if (place >= O2N_VD_HOLD || d->packet[place].cap >= size) {
        return true;
    }
    uint64_t bytes = (size + size / 4 + 0xfff) & ~0xfffull;
    bytes = bytes > PACKET_BUFFER_MIN ? bytes : PACKET_BUFFER_MIN;
    const VpxRoom made = {.at = o2n_vpx_block(bytes), .cap = (uint32_t)bytes};
    if (made.at) {
        vd_hold();
        const VpxRoom before = d->packet[place];
        d->packet[place] = made;
        vd_leave();
        o2n_vpx_free(before.at);
    }
    return made.at != NULL;
}

/* Memory taken out of the state in the lock, to be freed without it. */
typedef struct {
    void *mem[O2N_VD_HOLD + VD_FRAMES];
    uint32_t n;
} Loose;

static void loosen(Loose *l, VpxRoom *r)
{
    if (r->at) {
        l->mem[l->n++] = r->at;
    }
    *r = (VpxRoom){.at = NULL};
}

static bool any_decoder(void)
{
    const VdDec *d = g_vd.dec;
    while (d < g_vd.dec + VD_MAX_DEC && !d->key) {
        d++;
    }
    return d < g_vd.dec + VD_MAX_DEC;
}

/* All of a finalized decoder, and its place. After the last one the pictures
   go as well, and with them what lies free at the arena's end goes back to the
   system (about 64 MiB of frame buffers for a 1440p movie). */
static void free_decoder(VdDec *d)
{
    Loose loose;
    O2nVdOutcome led;
    loose.n = 0;
    report(d, " finalized");
    o2n_vpx_close(codec_of(d));
    o2n_vpx_free_blocks(codec_of(d));

    /* One hold of the lock: a game thread sees the decoder whole or gone. */
    vd_hold();
    o2n_vd_close(&d->core, &led);
    vd_apply(d, &led, false);
    for (uint32_t i = 0; i < O2N_VD_HOLD; i++) {
        loosen(&loose, &d->packet[i]);
    }
    d->ev_left = O2N_VD_EV_KEEP;
    d->key = 0;
    const uint32_t packets = loose.n;
    const bool last = !any_decoder();
    for (VdFrame *f = g_vd.frame; last && f < g_vd.frame + VD_FRAMES; f++) {
        if (!f->users) { /* a game thread may still read one */
            loosen(&loose, &f->room);
        }
    }
    vd_leave();

    for (uint32_t i = 0; i < loose.n; i++) {
        o2n_vpx_free(loose.mem[i]);
    }
    if (loose.n > packets) {
        o2n_gpu_arena_trim();
    }
}

static bool serve_request(VdDec *d)
{
    const uint32_t want = vpx_asked(&d->ask);
    bool done = true;
    if (!want) {
        return false;
    }
    if (want == VD_REQ_GROW) {
        done = grow_packet(d, d->grow.place, d->grow.size);
    } else {
        free_decoder(d);
    }
    __atomic_store_n(&d->done, done, __ATOMIC_RELEASE);
    vpx_ask_done(&d->ask);
    return true;
}

/* --- the thread ------------------------------------------------------------------------ */

static bool serve_all(void)
{
    bool busy = false;
    for (VdDec *d = g_vd.dec; d < g_vd.dec + VD_MAX_DEC; d++) {
        busy |= serve_request(d) || serve_packet(d);
    }
    return busy;
}

bool vd_worker_start(void)
{
    static O2nVpxThread thread = {
        .who = "vdec", .kind = "nn::codec ", .round = serve_all, .worker = &g_vd.worker};
    return o2n_vpx_thread_start(&thread);
}
