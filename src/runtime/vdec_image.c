/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* nn::codec's image pools and the calls that read a picture out of one. The
   pictures are the runtime's own, NV12 and tight (o2n/yuv.h); a pool of the
   game is a number to find them by: the decoder's buffers are registered with
   an image of a pool. */

#include <string.h>
#include <switch.h>

#include "o2n/log.h"
#include "o2n/yuv.h"
#include "vdec_priv.h"

/* --- pools --------------------------------------------------------------------- */

uint32_t vd_pool_of(const void *type)
{
    const VdTypeHead *h = type;
    if (!h || h->magic != VD_MAGIC || !h->key || h->key > VD_MAX_POOL) {
        return 0;
    }
    const VdPool *p = &g_vd.pool[h->key - 1];
    return p->magic == VD_MAGIC && p->type == type ? h->key : 0;
}

VdPref vd_pref(uint16_t w, uint16_t h, uint32_t fmt, uint32_t mode)
{
    return (VdPref){.magic = VD_MAGIC, .w = w, .h = h, .fmt = fmt, .mode = mode};
}

/* The pool's memory is not used; a page an image is a size any game takes. */
uint32_t vd_pool_size(uint64_t *size, uint64_t *align, const VdPref *p, uint32_t n)
{
    *size = 0x1000ull * (n ? n : 1);
    *align = 0x1000;
    return 0;
}

uint32_t vd_pool_init(void *t, void *mem, uint64_t size, const VdPref *p, uint32_t n,
                      uint32_t mode)
{
    if (!t || !p) {
        return O2N_VD_RC_BAD_ARG;
    }
    if (p->magic != VD_MAGIC && vd_once(VD_ONCE_PREF)) {
        O2N_ERR("vdec: an image pool from a preference the runtime did not make");
    }
    uint32_t k = 0;
    o2n_spin_lock(&g_vd.lk);
    while (k < VD_MAX_POOL && g_vd.pool[k].magic) {
        k++;
    }
    if (k < VD_MAX_POOL) {
        g_vd.pool[k] = (VdPool){.magic = VD_MAGIC,
                                .w = p->w,
                                .h = p->h,
                                .fmt = p->fmt,
                                .count = n ? n : 1,
                                .type = t};
        *(VdTypeHead *)t = (VdTypeHead){.magic = VD_MAGIC, .key = k + 1};
    }
    o2n_spin_unlock(&g_vd.lk);
    if (k == VD_MAX_POOL) {
        O2N_ERR("vdec: more than %u image pools at once", VD_MAX_POOL);
        return O2N_VD_RC_BAD_ARG;
    }
    return 0;
}

/* A buffer still registered with it keeps its picture, which has no pool to be
   read through then. */
void vd_pool_fin(void *t)
{
    o2n_spin_lock(&g_vd.lk);
    const uint32_t n = vd_pool_of(t);
    if (n) {
        g_vd.pool[n - 1] = (VdPool){0};
        ((VdTypeHead *)t)->magic = 0;
    }
    o2n_spin_unlock(&g_vd.lk);
}

uint32_t vd_pool_alias(void)
{
    if (vd_once(VD_ONCE_ALIAS)) {
        O2N_ERR("vdec: InitializeDecoderAliasImagePool: pools over native images are not "
                "served");
    }
    return O2N_VD_RC_BAD_ARG;
}

uint32_t vd_pool_native(void)
{
    if (vd_once(VD_ONCE_NATIVE)) {
        O2N_ERR("vdec: GetDecoderImagePoolNativeImageHandle: the GPU route to a picture is not "
                "served (no handle)");
    }
    return 0;
}

/* --- reading -------------------------------------------------------------------- */

#define NO_FRAME -1

/* The picture in the filled buffer that is registered with image i of the
   pool, with a reference that keeps it until frame_drop, and a copy of what is
   known of it. */
static int frame_take(const void *pool, uint32_t i, VdFrame *copy)
{
    int found = NO_FRAME;
    o2n_spin_lock(&g_vd.lk);
    const uint32_t n = vd_pool_of(pool);
    for (uint32_t k = 0; n && found < 0 && k < VD_MAX_DEC; k++) {
        const O2nVdBuf *b = g_vd.dec[k].c.buf, *const end = b + O2N_VD_BUFS;
        for (; g_vd.dec[k].key && found < 0 && b < end; b++) {
            if (b->reg && b->filled && b->pool == n && b->pidx == i && b->pic < VD_MAX_FRAMES &&
                g_vd.frm[b->pic].mem) {
                found = (int)b->pic;
                g_vd.frm[found].refs++;
                *copy = g_vd.frm[found];
            }
        }
    }
    o2n_spin_unlock(&g_vd.lk);
    return found;
}

static void frame_drop(int at)
{
    if (at >= 0) {
        o2n_spin_lock(&g_vd.lk);
        g_vd.frm[at].refs -= g_vd.frm[at].refs != 0;
        o2n_spin_unlock(&g_vd.lk);
    }
}

/* The GPU may read the memory next, with no flush by the game: a Switch 2's
   decoder needs none. This is a game thread, so libnx's flush is not for it. */
static void clean(const void *at, uint64_t size)
{
    const uintptr_t end = (uintptr_t)at + size;
    for (uintptr_t line = (uintptr_t)at & ~63ul; line < end; line += 64) {
        __asm__ volatile("dc cvac, %0" ::"r"(line) : "memory");
    }
    __asm__ volatile("dsb ish" ::: "memory");
}

/* One plane of the game's: rows of w bytes. */
typedef struct {
    uint8_t *at;
    uint64_t stride;
    uint32_t w, h;
} Plane;

static uint64_t plane_bytes(const Plane *p)
{
    return (p->h - 1) * p->stride + p->w;
}

static void plane_fill(const Plane *p, uint8_t value)
{
    for (uint32_t r = 0; r < p->h; r++) {
        memset(p->at + r * p->stride, value, p->w);
    }
}

/* Rows of the source that has w x h bytes from src on, then what goes past it:
   the last byte and row again (edge), or a value. */
#define EDGE -1

static void plane_copy(const Plane *to, const uint8_t *src, uint32_t stride, uint32_t w,
                       uint32_t h, int past)
{
    w = w < to->w ? w : to->w;
    h = h < to->h ? h : to->h;
    if (w == to->w && h == to->h && stride == w && to->stride == w) {
        memcpy(to->at, src, (size_t)w * h);
        return;
    }
    for (uint32_t r = 0; r < to->h; r++) {
        uint8_t *row = to->at + r * to->stride;
        uint32_t have = w;
        if (r < h) {
            memcpy(row, src + (size_t)r * stride, w);
        } else if (past == EDGE) {
            memcpy(row, src + (size_t)(h - 1) * stride, w);
        } else {
            have = 0;
        }
        if (have < to->w) {
            memset(row + have, past == EDGE ? row[have - 1] : past, to->w - have);
        }
    }
}

/* The log's one line about a picture read out: its middle as decoded, and as it
   then is in the game's memory. They differ if the write did not land. */
static void tell_first(const VdFrame *f, uint32_t x, uint32_t y, const Plane *luma,
                       const Plane *chroma)
{
    static bool told;
    if (__atomic_exchange_n(&told, true, __ATOMIC_RELAXED)) {
        return;
    }
    const uint32_t cx = (luma->w / 2) & ~1u, cy = luma->h / 2;
    const uint32_t sx = x + cx < f->w ? x + cx : f->w - 1u;
    const uint32_t sy = y + cy < f->h ? y + cy : f->h - 1u;
    const uint8_t *from = f->mem + (size_t)sy * f->w + sx;
    const uint8_t *from_uv =
        f->mem + (size_t)f->w * f->h + (size_t)(sy / 2) * f->w + (sx & ~1u);
    const volatile uint8_t *got = luma->at + cy * luma->stride + cx;
    const volatile uint8_t *got_uv = chroma->at + cy / 2 * chroma->stride + cx;
    O2N_INFO("vdec: the game's first picture read: %ux%u into 0x%lx / 0x%lx (strides %lu / %lu); "
             "centre Y %u U %u V %u decoded, %u %u %u read back from the game's memory",
             luma->w, luma->h, (unsigned long)(uintptr_t)luma->at,
             (unsigned long)(uintptr_t)chroma->at, (unsigned long)luma->stride,
             (unsigned long)chroma->stride, from[0], from_uv[0], from_uv[1], got[0], got_uv[0],
             got_uv[1]);
}

static uint32_t even(uint32_t n)
{
    return (n + 1) & ~1u;
}

/* The region x, y, w, h of the picture as NV12; black without a picture. A
   player makes its images as large as the picture rounded up to even sizes, so
   the region may reach that far: past an odd picture its last luma column and
   row come again. Its last half chroma sample is not in the picture (NV12 here
   has h / 2 rows of w bytes) and reads as neutral. */
uint32_t vd_read_nv12(const void *t, uint32_t i, uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                      void *luma, uint64_t luma_stride, uint64_t luma_size, void *chroma,
                      uint64_t chroma_stride, uint64_t chroma_size)
{
    const Plane yp = {luma, luma_stride, w, h};
    const Plane uvp = {chroma, chroma_stride, even(w), even(h) / 2};
    VdFrame f;
    int at = NO_FRAME;
    bool good = luma && chroma && w && h && !((x | y) & 1) && luma_stride >= yp.w &&
                chroma_stride >= uvp.w && luma_size >= plane_bytes(&yp) &&
                chroma_size >= plane_bytes(&uvp);
    if (good) {
        at = frame_take(t, i, &f);
        good = at < 0 || ((uint32_t)x + w <= even(f.w) && (uint32_t)y + h <= even(f.h));
    }
    if (!good) {
        frame_drop(at);
        if (vd_once(VD_ONCE_REGION)) {
            O2N_ERR("vdec: ReadDecoderOutputImageNv12: region %u,%u %ux%u, strides %lu / %lu, "
                    "sizes %lu / %lu: not a region of the picture these buffers hold",
                    x, y, w, h, (unsigned long)luma_stride, (unsigned long)chroma_stride,
                    (unsigned long)luma_size, (unsigned long)chroma_size);
        }
        return O2N_VD_RC_BAD_ARG;
    }
    __atomic_fetch_add(&g_vd.reads, 1, __ATOMIC_RELAXED);
    if (at < 0) {
        __atomic_fetch_add(&g_vd.reads_black, 1, __ATOMIC_RELAXED);
        plane_fill(&yp, 16);
        plane_fill(&uvp, 128);
    } else {
        const uint8_t *uv = f.mem + (size_t)f.w * f.h;
        plane_copy(&yp, f.mem + (size_t)y * f.w + x, f.w, f.w - x, f.h - y, EDGE);
        plane_copy(&uvp, uv + (size_t)(y / 2) * f.w + x, f.w, f.w - x, f.h / 2u - y / 2u, 128);
    }
    clean(luma, plane_bytes(&yp));
    clean(chroma, plane_bytes(&uvp));
    if (at >= 0) {
        tell_first(&f, x, y, &yp, &uvp);
        frame_drop(at);
    }
    return 0;
}

/* From the picture's top left, tight rows of 4-byte pixels. */
static uint32_t read_rgb(const void *t, uint32_t i, uint16_t x, uint16_t y, uint16_t w,
                         uint16_t h, void *dst, uint64_t stride, uint64_t size, bool bgr)
{
    const uint64_t bytes = (uint64_t)w * h * 4;
    VdFrame f;
    int at = NO_FRAME;
    bool good = dst && !x && !y && stride == (uint64_t)w * 4 && size >= bytes;
    if (good) {
        at = frame_take(t, i, &f);
        good = at < 0 || (w <= f.w && h <= f.h);
    }
    if (!good) {
        frame_drop(at);
        if (vd_once(VD_ONCE_RGBA_REGION)) {
            O2N_ERR("vdec: ReadDecoderOutputImage%s: region %u,%u %ux%u stride %lu: only the "
                    "picture's top left at a tight stride is served",
                    bgr ? "Bgra" : "Rgba", x, y, w, h, (unsigned long)stride);
        }
        return O2N_VD_RC_BAD_ARG;
    }
    if (at < 0) {
        memset(dst, 0, bytes);
    } else {
        o2n_nv12_to_rgba(f.mem, f.w, f.h, dst, w, h, f.bt709 ? O2N_YUV_BT709 : O2N_YUV_BT601,
                         f.full, bgr);
        frame_drop(at);
    }
    clean(dst, bytes);
    return 0;
}

uint32_t vd_read_rgba(const void *t, uint32_t i, uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                      void *dst, uint64_t stride, uint64_t size)
{
    return read_rgb(t, i, x, y, w, h, dst, stride, size, false);
}

uint32_t vd_read_bgra(const void *t, uint32_t i, uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                      void *dst, uint64_t stride, uint64_t size)
{
    return read_rgb(t, i, x, y, w, h, dst, stride, size, true);
}

uint32_t vd_read_hdr(void)
{
    if (vd_once(VD_ONCE_HDR)) {
        O2N_ERR("vdec: ReadDecoderOutputImageRgbaHdr: HDR pictures are not served");
    }
    return O2N_VD_RC_BAD_ARG;
}
