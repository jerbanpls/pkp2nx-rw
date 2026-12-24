/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The worker of the nn::codec decoders: one libnx thread that decodes the
   packets of all of them in turn with libvpx, keeps the pictures as NV12, and
   tells the protocol (vdec_core.c). It also makes and frees all their memory,
   which the game's threads ask it for. */

#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#include "o2n/arena.h"
#include "o2n/log.h"
#include "o2n/yuv.h"
#include "vdec_priv.h"
#include "vpx/vp8dx.h"
#include "vpx/vpx_decoder.h"
#include "vpx_glue.h"

#define WORKER_STACK (1u << 20)
#define WORKER_PRIORITY 0x2C /* a game thread's default */
#define WORKER_CORES 0x7
#define REPORT_PACKETS 600
#define PACKET_BUFFER_MIN (64u << 10)

/* What only the worker has of a decoder; the place in g_vd.dec is its number. */
static struct {
    vpx_codec_ctx_t vpx;
    bool open;
    O2nVpxFbSet buffers; /* libvpx's frame buffers */
} g_own[VD_MAX_DEC];

/* Logged once a decoder. */
enum { ONCE_DECODE = 1, ONCE_FORMAT = 2, ONCE_NO_MEMORY = 4, ONCE_SIZE = 8 };

static bool once(VdDec *d, uint32_t bit)
{
    const bool first = !(d->once & bit);
    d->once |= bit;
    return first;
}

static uint32_t number(const VdDec *d)
{
    return d->key & 0xff;
}

static uint32_t place(const VdDec *d)
{
    return (uint32_t)(d - g_vd.dec);
}

static uint64_t now_ns(void)
{
    return armTicksToNs(armGetSystemTick());
}

static void *block_make(size_t size)
{
    void *p = o2n_gpu_arena_alloc(64, size);
    return p ? p : malloc(size);
}

static void block_free(void *p)
{
    if (p && o2n_gpu_arena_owns(p)) {
        o2n_gpu_arena_free(p);
    } else {
        free(p);
    }
}

/* --- pictures ----------------------------------------------------------------- */

/* A picture that nobody shows, with room for `size` bytes and a reference for
   the caller: best one that has the room, then one without memory. */
static VdFrame *frame_get(VdDec *d, uint32_t size)
{
    enum { NO_ROOM, EMPTY, FITS };
    VdFrame *f = NULL;
    int best = -1;
    o2n_spin_lock(&g_vd.lk);
    for (uint32_t k = 0; k < VD_MAX_FRAMES && best != FITS; k++) {
        VdFrame *at = &g_vd.frm[k];
        const int is = !at->mem ? EMPTY : at->cap >= size ? FITS : NO_ROOM;
        if (!at->refs && is > best) {
            best = is;
            f = at;
        }
    }
    if (f) {
        f->refs = 1;
    }
    o2n_spin_unlock(&g_vd.lk);
    if (!f) {
        if (once(d, ONCE_NO_MEMORY)) {
            O2N_ERR("vdec: decoder %u: all %u pictures are in use: a picture is dropped",
                    number(d), VD_MAX_FRAMES);
        }
        return NULL;
    }
    if (f->cap >= size) {
        return f;
    }
    /* No buffer has it, so no thread of the game reads it. */
    block_free(f->mem);
    uint8_t *mem = block_make(size);
    o2n_spin_lock(&g_vd.lk);
    f->mem = mem;
    f->cap = mem ? size : 0;
    f->refs = mem ? 1 : 0;
    o2n_spin_unlock(&g_vd.lk);
    if (!mem && once(d, ONCE_NO_MEMORY)) {
        O2N_ERR("vdec: decoder %u: no memory for a picture of %u bytes: dropped", number(d),
                size);
    }
    return mem ? f : NULL;
}

/* --- libvpx -------------------------------------------------------------------- */

static void codec_close(uint32_t k)
{
    if (g_own[k].open) {
        vpx_codec_destroy(&g_own[k].vpx);
        g_own[k].open = false;
    }
    o2n_vpx_fb_unuse(&g_own[k].buffers);
}

static bool codec_open(VdDec *d)
{
    const uint32_t k = place(d);
    vpx_codec_ctx_t *vpx = &g_own[k].vpx;
    const vpx_codec_dec_cfg_t cfg = {.threads = O2N_VPX_THREADS, .w = d->w, .h = d->h};
    const bool vp9 = d->codec == VD_VP9;
    vpx_codec_err_t e =
        vpx_codec_dec_init(vpx, vp9 ? vpx_codec_vp9_dx() : vpx_codec_vp8_dx(), &cfg, 0);
    if (e != VPX_CODEC_OK) {
        O2N_ERR("vdec: decoder %u: libvpx cannot make a %s decoder: %s", number(d),
                g_vd_codec[d->codec], vpx_codec_err_to_string(e));
        return false;
    }
    if (vp9) {
        O2nVpxFbSet *set = &g_own[k].buffers;
        set->who = "vdec";
        set->k = number(d);
        e = vpx_codec_set_frame_buffer_functions(vpx, o2n_vpx_get_fb, o2n_vpx_release_fb, set);
        if (e != VPX_CODEC_OK) {
            O2N_ERR("vdec: decoder %u: libvpx frame buffer callbacks: %s; its own allocation "
                    "is used",
                    number(d), vpx_codec_err_to_string(e));
        }
        vpx_codec_control(vpx, VP9D_SET_ROW_MT, 1);
        vpx_codec_control(vpx, VP9D_SET_LOOP_FILTER_OPT, 1);
    }
    g_own[k].open = true;
    O2N_INFO("vdec: decoder %u: libvpx %s, %s decoder, %d threads", number(d),
             vpx_codec_version_str(), g_vd_codec[d->codec], O2N_VPX_THREADS);
    return true;
}

/* Decodes a packet. NULL: no picture that can be shown came of it. A packet
   may give more than one; the last is the one that counts. */
static const vpx_image_t *codec_decode(VdDec *d, const uint8_t *data, uint64_t size)
{
    vpx_codec_ctx_t *vpx = &g_own[place(d)].vpx;
    const vpx_image_t *last = NULL, *image;
    vpx_codec_iter_t at = NULL;
    const uint64_t from = now_ns();
    if (vpx_codec_decode(vpx, data, (unsigned)size, NULL, 0) != VPX_CODEC_OK) {
        if (once(d, ONCE_DECODE)) {
            const char *detail = vpx_codec_error_detail(vpx);
            O2N_ERR("vdec: decoder %u: %s decode error (first case, %lu bytes): %s %s", number(d),
                    g_vd_codec[d->codec], (unsigned long)size, vpx_codec_error(vpx),
                    detail ? detail : "");
        }
    } else {
        while ((image = vpx_codec_get_frame(vpx, &at))) {
            last = image;
        }
    }
    const uint64_t took = now_ns() - from;
    d->dec_n++;
    d->dec_ns += took;
    d->dec_max = took > d->dec_max ? took : d->dec_max;
    if (last && last->fmt != VPX_IMG_FMT_I420) {
        if (once(d, ONCE_FORMAT)) {
            O2N_ERR("vdec: decoder %u: libvpx format 0x%x cannot be converted (only 8-bit 4:2:0 can): dropped",
                    number(d), last->fmt);
        }
        last = NULL;
    }
    if (last && (last->d_w > UINT16_MAX || last->d_h > UINT16_MAX)) {
        last = NULL;
    }
    d->nopic += !last;
    return last;
}

/* Keeps what libvpx decoded as a picture for the game. */
static VdFrame *frame_from(VdDec *d, const vpx_image_t *im)
{
    const int w = (int)im->d_w, h = (int)im->d_h;
    const uint64_t from = now_ns();
    if ((w != d->w || h != d->h) && once(d, ONCE_SIZE)) {
        O2N_INFO("vdec: decoder %u: pictures are %ux%u (made for %ux%u)", number(d), im->d_w,
                 im->d_h, d->w, d->h);
    }
    VdFrame *f = frame_get(d, (uint32_t)o2n_nv12_size(w, h));
    if (!f) {
        return NULL;
    }
    o2n_i420_to_nv12(im->planes[0], im->stride[0], im->planes[1], im->stride[1], im->planes[2],
                     im->stride[2], w, h, f->mem, w, h);
    f->w = (uint16_t)w;
    f->h = (uint16_t)h;
    f->bt709 = im->cs == VPX_CS_BT_709 || (im->cs == VPX_CS_UNKNOWN && h >= 720);
    f->full = im->range == VPX_CR_FULL_RANGE;
    d->cvt_ns += now_ns() - from;
    return f;
}

/* --- packets ---------------------------------------------------------------------- */

/* A mean time in ms with two decimals, for "%lu.%02lu". */
#define MEAN_MS(ns, n) \
    (unsigned long)((ns) / (n) / 1000000), (unsigned long)((ns) / (n) / 10000 % 100)

static void report(const VdDec *d, const char *when)
{
    const O2nVpxFbSet *set = &g_own[place(d)].buffers;
    const uint64_t n = d->dec_n ? d->dec_n : 1;
    uint32_t pictures = 0;
    size_t bytes = 0;
    o2n_spin_lock(&g_vd.lk);
    for (uint32_t k = 0; k < VD_MAX_FRAMES; k++) {
        if (g_vd.frm[k].mem) {
            pictures++;
            bytes += g_vd.frm[k].cap;
        }
    }
    o2n_spin_unlock(&g_vd.lk);
    O2N_INFO_LONG("vdec: %s decoder %u%s: %lu packets: libvpx %lu.%02lu ms a packet (longest "
                  "%lu ms), to NV12 %lu.%02lu ms; %lu without a picture; %u frame buffers (%lu "
                  "MiB), %u pictures (%lu MiB); the game has read out %u pictures (%u of them "
                  "black: no picture to read); properties asked for before the picture %u times",
                  g_vd_codec[d->codec], number(d), when, (unsigned long)d->dec_n,
                  MEAN_MS(d->dec_ns, n), (unsigned long)(d->dec_max / 1000000),
                  MEAN_MS(d->cvt_ns, n), (unsigned long)d->nopic, o2n_vpx_fb_count(set),
                  (unsigned long)(set->bytes >> 20), pictures, (unsigned long)(bytes >> 20),
                  __atomic_load_n(&g_vd.reads, __ATOMIC_RELAXED),
                  __atomic_load_n(&g_vd.reads_black, __ATOMIC_RELAXED),
                  __atomic_load_n(&d->props_early, __ATOMIC_RELAXED));
}

/* The next packet of d, if it has one. */
static bool serve_packet(VdDec *d)
{
    const uint32_t k = place(d);
    uint32_t slot = 0, epoch = 0;
    bool reopen = false;
    O2nVdPacket p;
    o2n_spin_lock(&g_vd.lk);
    const bool got = d->key && !d->quit && o2n_vd_take(&d->c, &slot, &p, &epoch, &reopen);
    o2n_spin_unlock(&g_vd.lk);
    if (!got) {
        return false;
    }
    if (reopen) {
        codec_close(k); /* another stream, from a key frame on */
    }
    const VdFrame *f = NULL;
    if (p.size && (g_own[k].open || codec_open(d))) {
        const vpx_image_t *im = codec_decode(d, d->in[slot], p.size);
        f = im ? frame_from(d, im) : NULL;
    }
    const uint32_t picture = f ? (uint32_t)(f - g_vd.frm) : O2N_VD_NO_PIC;
    const uint16_t w = f ? f->w : 0, h = f ? f->h : 0;

    O2nVdFilled filled = {.n = 0};
    O2nVdDropped drop = {.n = 0};
    o2n_spin_lock(&g_vd.lk);
    const bool none = !d->c.pictures;
    const int ev = o2n_vd_done(&d->c, epoch, picture, w, h, p.ts, p.eos, &filled, &drop);
    const bool notify = vd_apply(d, &filled, &drop, ev, false);
    const bool first = none && d->c.pictures;
    o2n_spin_unlock(&g_vd.lk);
    if (notify) {
        vd_wake_notifier();
    }
    if (first) {
        O2N_INFO("vdec: %s decoder %u: first picture %ux%u", g_vd_codec[d->codec], number(d), w,
                 h);
    }
    if (p.eos) {
        O2N_INFO("vdec: %s decoder %u: end of stream after %lu packets", g_vd_codec[d->codec],
                 number(d), (unsigned long)d->dec_n);
    }
    if (d->dec_n && d->dec_n % REPORT_PACKETS == 0) {
        report(d, "");
    }
    return true;
}

/* --- what the game's threads ask for ------------------------------------------------ */

/* A bigger buffer for a place in the packet queue. */
static bool grow_packet(VdDec *d, uint32_t slot, uint64_t size)
{
    if (slot >= O2N_VD_HOLD || d->in_cap[slot] >= size) {
        return true;
    }
    uint64_t room = (size + size / 4 + 0xfff) & ~0xfffull;
    room = room > PACKET_BUFFER_MIN ? room : PACKET_BUFFER_MIN;
    uint8_t *mem = block_make(room);
    if (!mem) {
        return false;
    }
    o2n_spin_lock(&g_vd.lk);
    uint8_t *old = d->in[slot];
    d->in[slot] = mem;
    d->in_cap[slot] = (uint32_t)room;
    o2n_spin_unlock(&g_vd.lk);
    block_free(old);
    return true;
}

/* All of a finalized decoder, and its place. After the last one the pictures
   go as well, and with them what lies free at the arena's end goes back to the
   system (about 64 MiB of frame buffers for a 1440p movie). */
static void free_decoder(VdDec *d)
{
    void *blocks[O2N_VD_HOLD + VD_MAX_FRAMES];
    uint32_t n = 0;
    report(d, " finalized");
    codec_close(place(d));
    o2n_vpx_fb_free_all(&g_own[place(d)].buffers);

    o2n_spin_lock(&g_vd.lk);
    O2nVdDropped drop = {.n = 0};
    for (uint32_t k = 0; k < O2N_VD_BUFS; k++) {
        if (d->c.buf[k].pic != O2N_VD_NO_PIC) {
            drop.pic[drop.n++] = d->c.buf[k].pic;
        }
    }
    for (uint32_t k = 0; k < d->c.nheld; k++) {
        drop.pic[drop.n++] = d->c.held[k].pic;
    }
    vd_apply(d, NULL, &drop, O2N_VD_EV_KEEP, false);
    o2n_vd_init(&d->c);
    for (uint32_t k = 0; k < O2N_VD_HOLD; k++) {
        blocks[n++] = d->in[k];
        d->in[k] = NULL;
        d->in_cap[k] = 0;
    }
    d->ev_pend = false;
    d->key = 0;
    bool last = true;
    for (uint32_t k = 0; k < VD_MAX_DEC; k++) {
        last &= !g_vd.dec[k].key;
    }
    const uint32_t before = n;
    for (uint32_t k = 0; last && k < VD_MAX_FRAMES; k++) {
        VdFrame *f = &g_vd.frm[k];
        if (!f->refs && f->mem) {
            blocks[n++] = f->mem;
            f->mem = NULL;
            f->cap = 0;
        }
    }
    o2n_spin_unlock(&g_vd.lk);
    for (uint32_t k = 0; k < n; k++) {
        block_free(blocks[k]);
    }
    if (n > before) {
        o2n_gpu_arena_trim();
    }
}

static bool serve_request(VdDec *d)
{
    const uint32_t what = __atomic_load_n(&d->req, __ATOMIC_ACQUIRE);
    bool done = true;
    if (what == VD_REQ_NONE) {
        return false;
    }
    if (what == VD_REQ_GROW) {
        done = grow_packet(d, d->req_slot, d->req_size);
    } else if (what == VD_REQ_FREE) {
        free_decoder(d);
    }
    __atomic_store_n(&d->req_ok, done, __ATOMIC_RELEASE);
    __atomic_store_n(&d->req, VD_REQ_NONE, __ATOMIC_RELEASE);
    svcSignalToAddress(&d->req, SignalType_Signal, 0, -1);
    return true;
}

/* --- the thread ------------------------------------------------------------------------ */

static void worker_main(void *arg)
{
    for (;;) {
        const uint32_t seen = __atomic_load_n(&g_vd.work, __ATOMIC_ACQUIRE);
        bool busy = false;
        for (VdDec *d = g_vd.dec; d < g_vd.dec + VD_MAX_DEC; d++) {
            busy |= serve_request(d) || serve_packet(d);
        }
        if (!busy) {
            svcWaitForAddress(&g_vd.work, ArbitrationType_WaitIfEqual, (s32)seen, -1);
        }
    }
}

bool vd_worker_start(void)
{
    static Thread worker;
    Result rc =
        threadCreate(&worker, worker_main, NULL, NULL, WORKER_STACK, WORKER_PRIORITY, -2);
    if (R_SUCCEEDED(rc)) {
        svcSetThreadCoreMask(worker.handle, -3, WORKER_CORES);
        rc = threadStart(&worker);
        if (R_FAILED(rc)) {
            threadClose(&worker);
        }
    }
    const bool up = R_SUCCEEDED(rc);
    if (up) {
        __atomic_store_n(&g_vd.worker_up, true, __ATOMIC_RELEASE);
    } else {
        O2N_ERR("vdec: no thread for the decoder worker (0x%x): nn::codec movies cannot play", rc);
    }
    return up;
}

bool o2n_vdec_start(void)
{
    uint8_t *scratch = malloc(O2N_YUV_SELFTEST_BYTES);
    const size_t differs = scratch ? o2n_yuv_selftest(scratch) : 0; /* its place + 1 */
    free(scratch);
    if (differs) {
        O2N_ERR("vdec: picture conversion self-test: the fast path differs at byte %lu",
                (unsigned long)(differs - 1));
    }
    if (!vd_worker_start()) {
        return false;
    }
    O2N_INFO("vdec: nn::codec decoder worker up (priority 0x%x, cores 0x%x, %d libvpx "
             "threads); picture conversion self-test %s",
             WORKER_PRIORITY, WORKER_CORES, O2N_VPX_THREADS, differs ? "FAILED" : "ok");
    return true;
}
