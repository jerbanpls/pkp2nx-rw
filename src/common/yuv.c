// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/yuv.h>
#include <stdlib.h>
#include <string.h>

#if defined(__aarch64__) && defined(__ARM_NEON)
#include <arm_neon.h>
#define HAVE_NEON 1
#else
#define HAVE_NEON 0
#endif

/* --- the size in a key frame ------------------------------------------------ */

/* VP8 frame tag and uncompressed key-frame header (RFC 6386, section 9). */
static bool vp8_size(const uint8_t *p, size_t n, int *w, int *h)
{
    if (n < 10 || (p[0] & 1) || p[3] != 0x9d || p[4] != 1 || p[5] != 0x2a)
        return false;
    int width = p[6] | ((p[7] & 63) << 8);
    int height = p[8] | ((p[9] & 63) << 8);
    if (!width || !height)
        return false;
    *w = width;
    *h = height;
    return true;
}

/* Bits, the highest of a byte first. Behind the end they are 0, and `at` tells. */
typedef struct {
    const uint8_t *from;
    size_t at, end;
} Bits;

static unsigned bits(Bits *b, unsigned count)
{
    unsigned value = 0;
    for (const size_t stop = b->at + count; b->at < stop; b->at++) {
        const unsigned byte = b->at < b->end ? b->from[b->at / 8] : 0;
        value = value << 1 | (byte >> (7 - b->at % 8) & 1);
    }
    return value;
}

/* VP9 uncompressed key-frame header, WebM bitstream specification. */
static bool vp9_size(const uint8_t *p, size_t n, int *w, int *h)
{
    Bits b = {.from = p, .end = n * 8};
    if (bits(&b, 2) != 2)
        return false;
    const unsigned low = bits(&b, 1), high = bits(&b, 1);
    if (low && high)
        bits(&b, 1); /* reserved */
    /* A displayed reference frame or an inter frame has no key-frame size. */
    if (bits(&b, 2))
        return false;
    bits(&b, 2); /* shown, error resilient */
    if (bits(&b, 24) != 0x498342)
        return false;
    if (high)
        bits(&b, 1); /* 10 or 12 bits a sample */
    const bool rgb = bits(&b, 3) == 7;
    /* The range, but for RGB; then the subsampling (rgb: only a reserved bit). */
    bits(&b, rgb ? low : low ? 4 : 1);
    const int width = 1 + (int)bits(&b, 16);
    const int height = 1 + (int)bits(&b, 16);
    if (b.at > b.end)
        return false;
    *w = width;
    *h = height;
    return true;
}

bool o2n_key_frame_size(bool vp9, const uint8_t *packet, size_t n, int *w, int *h)
{
    return packet && (vp9 ? vp9_size : vp8_size)(packet, n, w, h);
}

/* --- conversions ------------------------------------------------------------- */

O2nNv12Bytes o2n_nv12_bytes(int w, int h)
{
    O2nNv12Bytes b = {0, 0};
    if (w > 0 && h > 0) {
        b.luma = (size_t)w * (size_t)h;
        b.all = b.luma * 3 / 2;
    }
    return b;
}

static int smaller(int a, int b) { return a < b ? a : b; }

static void planar_to_nv12(const O2nI420 *from, uint8_t *dst, int w, int h, bool fast)
{
    const uint8_t *const y = from->y, *const u = from->u, *const v = from->v;
    const int ys = from->ys, us = from->us, vs = from->vs, pw = from->w, ph = from->h;
    if (w <= 0 || h <= 0 || pw < 0 || ph < 0)
        return;

    int cols = smaller(pw, w), rows = smaller(ph, h);
    bool pad = cols < w || rows < h;
    for (int row = 0; row < rows; row++) {
        uint8_t *out = dst + (size_t)row * w;
        memcpy(out, y + (ptrdiff_t)row * ys, cols);
        if (pad)
            memset(out + cols, 16, w - cols);
    }
    if (rows < h)
        memset(dst + (size_t)rows * w, 16, (size_t)(h - rows) * w);

    /* The last pair of an odd row has no room for its second byte: it stays
     * as it was, or neutral when the picture is padded. */
    int chroma_cols = smaller(w / 2, (cols + 1) / 2);
    int chroma_rows = smaller(h / 2, (rows + 1) / 2);
    uint8_t *plane = dst + (size_t)w * h;
    for (int row = 0; row < chroma_rows; row++) {
        uint8_t *out = plane + (size_t)row * w;
        const uint8_t *cb = u + (ptrdiff_t)row * us;
        const uint8_t *cr = v + (ptrdiff_t)row * vs;
        int col = 0;
#if HAVE_NEON
        if (fast) {
            for (; col + 16 <= chroma_cols; col += 16) {
                uint8x16x2_t pair = {{vld1q_u8(cb + col), vld1q_u8(cr + col)}};
                vst2q_u8(out + 2 * col, pair);
            }
        }
#else
        (void)fast;
#endif
        for (; col < chroma_cols; col++) {
            out[2 * col] = cb[col];
            out[2 * col + 1] = cr[col];
        }
        if (pad)
            memset(out + 2 * col, 128, w - 2 * col);
    }
    if (pad && chroma_rows < h / 2)
        memset(plane + (size_t)chroma_rows * w, 128, (size_t)(h / 2 - chroma_rows) * w);
}

void o2n_i420_to_nv12_c(const O2nI420 *from, uint8_t *nv12, int w, int h)
{
    planar_to_nv12(from, nv12, w, h, false);
}
void o2n_i420_to_nv12(const O2nI420 *from, uint8_t *nv12, int w, int h)
{
    planar_to_nv12(from, nv12, w, h, true);
}

/* Each matrix is derived by rounding the BT.601 or BT.709 transform to
 * 13 fractional bits. Video levels scale luma by 255/219 and chroma
 * by 255/224. In full range both scales are unity. */
typedef struct {
    int16_t y, rv, gu, gv, bu, black;
} Transform;

static Transform transform(O2nYuvColours colours)
{
    const bool full = colours.full;
    if (colours.bt709)
        return full ? (Transform){8192,12901,-1535,-3835,15201,0}
                    : (Transform){9539,14686,-1747,-4366,17305,16};
    return full ? (Transform){8192,11485,-2819,-5850,14516,0}
                : (Transform){9539,13075,-3209,-6660,16525,16};
}

static uint8_t quantize(int value)
{
    if (value < 0)
        return 0;
    unsigned rounded = ((unsigned)value + 4096) >> 13;
    return rounded > 255 ? 255 : rounded;
}

#if HAVE_NEON
/* The narrowed intermediate fits in a signed 16-bit lane, including
 * out-of-gamut colors. Saturation to unsigned bytes then clamps to RGB. */
static inline uint8x8_t channel(int16x8_t y, int16_t cy,
                         int16x8_t u, int16_t cu, int16x8_t v, int16_t cv)
{
    int32x4_t lo = vmull_n_s16(vget_low_s16(y), cy);
    int32x4_t hi = vmull_n_s16(vget_high_s16(y), cy);
    lo = vmlal_n_s16(lo, vget_low_s16(u), cu);
    hi = vmlal_n_s16(hi, vget_high_s16(u), cu);
    lo = vmlal_n_s16(lo, vget_low_s16(v), cv);
    hi = vmlal_n_s16(hi, vget_high_s16(v), cv);
    return vqmovun_s16(vcombine_s16(vrshrn_n_s32(lo, 13), vrshrn_n_s32(hi, 13)));
}
#endif

static void nv12_to_pixels(const O2nNv12 *from, const O2nRgba *to, O2nYuvColours colours,
                           bool fast)
{
    const uint8_t *const src = from->at;
    const int w = from->w, h = from->h;
    uint8_t *const dst = to->at;
    const bool bgr = to->bgr;
    int ow = to->w, oh = to->h;
    if (w < 2 || h < 2 || ow <= 0 || oh <= 0)
        return;
    ow = smaller(ow, w);
    oh = smaller(oh, h);
    Transform t = transform(colours);
    const uint8_t *uv = src + (size_t)w * h;
    for (int row = 0; row < oh; row++) {
        const uint8_t *luma = src + (size_t)row * w;
        /* An odd last row or column takes the chroma of the pair before it. */
        const uint8_t *chroma = uv + (size_t)smaller(row / 2, h / 2 - 1) * w;
        uint8_t *out = dst + (size_t)row * ow * 4;
        int col = 0;
#if HAVE_NEON
        for (; fast && col + 16 <= ow; col += 16) {
            uint8x16_t black = vdupq_n_u8(t.black), middle = vdupq_n_u8(128);
            uint8x16_t light = vld1q_u8(luma + col), pairs = vld1q_u8(chroma + col);
            uint8x16_t cb = vtrn1q_u8(pairs, pairs), cr = vtrn2q_u8(pairs, pairs);
            int16x8_t y[2] = {vreinterpretq_s16_u16(vsubl_u8(vget_low_u8(light), vget_low_u8(black))),
                              vreinterpretq_s16_u16(vsubl_high_u8(light, black))};
            int16x8_t u[2] = {vreinterpretq_s16_u16(vsubl_u8(vget_low_u8(cb), vget_low_u8(middle))),
                              vreinterpretq_s16_u16(vsubl_high_u8(cb, middle))};
            int16x8_t v[2] = {vreinterpretq_s16_u16(vsubl_u8(vget_low_u8(cr), vget_low_u8(middle))),
                              vreinterpretq_s16_u16(vsubl_high_u8(cr, middle))};
            uint8x16_t r = vcombine_u8(channel(y[0], t.y, u[0], 0, v[0], t.rv),
                                       channel(y[1], t.y, u[1], 0, v[1], t.rv));
            uint8x16_t g = vcombine_u8(channel(y[0], t.y, u[0], t.gu, v[0], t.gv),
                                       channel(y[1], t.y, u[1], t.gu, v[1], t.gv));
            uint8x16_t b = vcombine_u8(channel(y[0], t.y, u[0], t.bu, v[0], 0),
                                       channel(y[1], t.y, u[1], t.bu, v[1], 0));
            uint8x16x4_t rgba = {{bgr ? b : r, g, bgr ? r : b, vdupq_n_u8(255)}};
            vst4q_u8(out + (size_t)col * 4, rgba);
        }
#else
        (void)fast;
#endif
        for (; col < ow; col++) {
            int pair = smaller(col & ~1, (w / 2 - 1) * 2);
            int u = chroma[pair] - 128, v = chroma[pair + 1] - 128;
            int y = (luma[col] - t.black) * t.y;
            uint8_t r = quantize(y + v * t.rv);
            uint8_t g = quantize(y + u * t.gu + v * t.gv);
            uint8_t b = quantize(y + u * t.bu);
            uint8_t *pixel = out + (size_t)col * 4;
            pixel[0] = bgr ? b : r;
            pixel[1] = g;
            pixel[2] = bgr ? r : b;
            pixel[3] = 255;
        }
    }
}

void o2n_nv12_to_rgba_c(const O2nNv12 *from, const O2nRgba *to, O2nYuvColours colours)
{
    nv12_to_pixels(from, to, colours, false);
}
void o2n_nv12_to_rgba(const O2nNv12 *from, const O2nRgba *to, O2nYuvColours colours)
{
    nv12_to_pixels(from, to, colours, true);
}

static size_t mismatch(const uint8_t *a, const uint8_t *b, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (a[i] != b[i])
            return i + 1;
    return 0;
}

/* The made-up picture, and what it becomes. */
enum { PW = 70, PH = 42, STRIDE = 80, CS = 40,
       W = 76, H = 44, NV = W*H*3/2, RGB = W*H*4,
       SCRATCH = 96 * 1024 };

static size_t differs(uint8_t *scratch)
{
    uint8_t *y = scratch;
    uint8_t *u = y + STRIDE*PH;
    uint8_t *v = u + CS*(PH/2);
    uint8_t *p = v + CS*(PH/2);
    uint8_t *q = p + NV;
    uint8_t *a = q + NV;
    uint8_t *b = a + RGB;
    _Static_assert(STRIDE*PH + CS*PH + 2*NV + 2*RGB <= SCRATCH, "scratch");
    unsigned state = 1;
    for (unsigned i = 0; i < STRIDE*PH + CS*PH; i++) {
        state = state * 1664525u + 1013904223u;
        y[i] = state >> 24;
    }
    const O2nI420 planes = {y, u, v, STRIDE, CS, CS, PW, PH};
    o2n_i420_to_nv12(&planes, p, W, H);
    o2n_i420_to_nv12_c(&planes, q, W, H);
    size_t bad = mismatch(p,q,NV);
    if (bad)
        return bad;
    const O2nNv12 picture = {p, W, H};
    for (int matrix=0; matrix<2; matrix++)
        for (int full=0; full<2; full++)
            for (int bgr=0; bgr<2; bgr++) {
                const O2nRgba fast = {a, W-3, H-1, bgr}, plain = {b, W-3, H-1, bgr};
                const O2nYuvColours colours = {matrix, full};
                o2n_nv12_to_rgba(&picture, &fast, colours);
                o2n_nv12_to_rgba_c(&picture, &plain, colours);
                bad = mismatch(a,b,(size_t)fast.w*fast.h*4);
                if (bad)
                    return bad;
            }
    return 0;
}

size_t o2n_yuv_selftest(void)
{
    uint8_t *const scratch = malloc(SCRATCH);
    const size_t fault = scratch ? differs(scratch) : 0;
    free(scratch);
    return fault;
}
