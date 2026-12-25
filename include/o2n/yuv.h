/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* Picture formats of video: the frame size from a key frame, and conversions from the decoder's planes to what is drawn. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define O2N_YUV_SELFTEST_BYTES (96u * 1024u) /* scratch memory */

/* colour matrix */
typedef enum {
    O2N_YUV_BT601 = 0,
    O2N_YUV_BT709 = 1,
} O2nYuvMatrix;

/* ---- sizes ---- */
/* From a key frame's packet of VP9, or else VP8. False: it is none, w and h untouched. */
bool o2n_key_frame_size(bool vp9, const uint8_t *packet, size_t n, int *w, int *h);
/* Bytes of an NV12 picture without gaps: its first plane, and both. 0 without a size. */
typedef struct {
    size_t luma, all;
} O2nNv12Bytes;
O2nNv12Bytes o2n_nv12_bytes(int w, int h);
/* ---- conversions, fastest way there is ---- */
void o2n_i420_to_nv12(const uint8_t *y, int ys, const uint8_t *u, int us, const uint8_t *v, int vs,
                      int pw, int ph, uint8_t *dst, int w, int h);
void o2n_nv12_to_rgba(const uint8_t *nv12, int w, int h, uint8_t *dst, int ow, int oh,
                      O2nYuvMatrix m, bool full, bool bgr);
/* ---- plain C versions of the same, the reference ---- */
void o2n_i420_to_nv12_c(const uint8_t *y, int ys, const uint8_t *u, int us, const uint8_t *v,
                        int vs, int pw, int ph, uint8_t *dst, int w, int h);
void o2n_nv12_to_rgba_c(const uint8_t *nv12, int w, int h, uint8_t *dst, int ow, int oh,
                        O2nYuvMatrix m, bool full, bool bgr);
/* compares the two */
size_t o2n_yuv_selftest(uint8_t *scratch);
