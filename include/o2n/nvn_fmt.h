/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stdint.h>

/* What NVN's formats and device properties are in deko3d. Flags of a format: */
enum {
    O2N_FMT_BGRA = 1,  /* as a vertex attribute: blue comes first */
    O2N_FMT_DEPTH = 2, /* depth, stencil or both */
    O2N_FMT_INT = 4,   /* whole numbers, signed unless UINT is set too */
    O2N_FMT_UINT = 8
};

/* the NVN version reported to games */
enum {
    O2N_NVN_API_MAJOR = 231,
    O2N_NVN_API_MINOR_DEFAULT = 30 /* what g_o2n_nvn_device starts with */
};

typedef struct {
    uint8_t image;                   /* DkImageFormat */
    uint8_t vsize;                   /* as a vertex attribute: size */
    uint8_t vtype;                   /* and type */
    uint8_t flags;                   /* O2N_FMT_* */
} O2nNvnFormat;

/* A block of texels: its size in memory, and its sides. Of what is no format: no bytes, 1x1. */
typedef struct {
    uint8_t bytes, w, h;
} O2nBlock;

/* ---- formats ---- */
const O2nNvnFormat *o2n_nvn_format(uint32_t nvn); /* NULL: NVN has no such number */
O2nBlock o2n_dk_block(uint32_t dk); /* of a DkImageFormat */
/* One layer of w x h texels of an NVN format in memory, packed: rows of blocks. No bytes: from the
   format or the sides it cannot be told. */
typedef struct {
    uint64_t row_bytes;
    uint32_t rows;
    O2nBlock block;
} O2nTexelRows;
O2nTexelRows o2n_nvn_texel_rows(uint32_t nvn, int32_t w, int32_t h);
/* The depth deko3d is given for a texture of that NVN target: of cube map arrays the whole cubes,
   else at least 1. partial (may be NULL): whether faces were left over. */
uint32_t o2n_nvn_dk_depth(uint32_t target, int32_t depth, bool *partial);
/* a vertex attribute's word that the GPU would stop on becomes one it takes; whether it was one */
bool o2n_nvn_vattrib_mend(uint32_t *word);
/* A texture descriptor's sides, which deko3d counts in the image's blocks, for a view with blocks
   of other sides. False: the descriptor was right and stays. */
bool o2n_nvn_tic_view_dims(uint32_t *tic, uint32_t image_dk, uint32_t view_dk);
/* ---- the device ---- */
bool o2n_nvn_device_info(uint32_t item, int32_t *out); /* false: item is not known */
/* what of the device's answers can be changed */
typedef struct {
    int32_t api_minor;
    uint32_t command_min; /* least command memory */
} O2nNvnDeviceAsk;
extern O2nNvnDeviceAsk g_o2n_nvn_device;
