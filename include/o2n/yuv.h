/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* Picture formats of video: the frame size from a key frame, and conversions from the decoder's planes to what is drawn. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* How the levels of a picture are to be read as colours. */
typedef struct {
    bool bt709; /* else BT.601 */
    bool full;  /* 0 to 255, not 16 to 235 */
} O2nYuvColours;

/* A 4:2:0 picture in three planes, of w x h, with the bytes from row to row. */
typedef struct {
    const uint8_t *y, *u, *v;
    int ys, us, vs;
    int w, h;
} O2nI420;

/* An NV12 picture without gaps. */
typedef struct {
    const uint8_t *at;
    int w, h;
} O2nNv12;

/* Where pixels of four bytes go: at most w x h, a row after the other. */
typedef struct {
    uint8_t *at;
    int w, h;
    bool bgr; /* blue first, not red */
} O2nRgba;

/* ---- sizes ---- */
/* From a key frame's packet of VP9, or else VP8. False: it is none, w and h untouched. */
bool o2n_key_frame_size(bool vp9, const uint8_t *packet, size_t n, int *w, int *h);
/* Bytes of an NV12 picture without gaps: its first plane, and both. 0 without a size. */
typedef struct {
    size_t luma, all;
} O2nNv12Bytes;
O2nNv12Bytes o2n_nv12_bytes(int w, int h);
/* ---- conversions, fastest way there is ---- */
/* To NV12 of w x h: cropped, or black at the right and below. */
void o2n_i420_to_nv12(const O2nI420 *from, uint8_t *nv12, int w, int h);
/* The top left of the picture. */
void o2n_nv12_to_rgba(const O2nNv12 *from, const O2nRgba *to, O2nYuvColours colours);
/* ---- plain C versions of the same, the reference ---- */
void o2n_i420_to_nv12_c(const O2nI420 *from, uint8_t *nv12, int w, int h);
void o2n_nv12_to_rgba_c(const O2nNv12 *from, const O2nRgba *to, O2nYuvColours colours);
/* Compares the two on a made-up picture: the first byte that differs, counted
   from 1; 0: none does, or there is no memory to try. */
size_t o2n_yuv_selftest(void);
