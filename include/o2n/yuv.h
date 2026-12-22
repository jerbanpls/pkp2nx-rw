/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define O2N_YUV_SELFTEST_BYTES (96u * 1024u)

typedef enum {
    O2N_YUV_BT601 = 0,
    O2N_YUV_BT709 = 1,
} O2nYuvMatrix;

bool o2n_vp9_frame_size(const uint8_t *p, size_t n, int *w, int *h);
bool o2n_vp8_frame_size(const uint8_t *p, size_t n, int *w, int *h);
size_t o2n_nv12_size(int w, int h);
void o2n_i420_to_nv12(const uint8_t *y, int ys, const uint8_t *u, int us, const uint8_t *v, int vs,
                      int pw, int ph, uint8_t *dst, int w, int h);
void o2n_nv12_to_rgba(const uint8_t *nv12, int w, int h, uint8_t *dst, int ow, int oh,
                      O2nYuvMatrix m, bool full, bool bgr);
void o2n_i420_to_nv12_c(const uint8_t *y, int ys, const uint8_t *u, int us, const uint8_t *v,
                        int vs, int pw, int ph, uint8_t *dst, int w, int h);
void o2n_nv12_to_rgba_c(const uint8_t *nv12, int w, int h, uint8_t *dst, int ow, int oh,
                        O2nYuvMatrix m, bool full, bool bgr);
size_t o2n_yuv_selftest(uint8_t *scratch);
