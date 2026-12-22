/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdint.h>

#define O2N_PACK_NAME "shaders.pack"
#define O2N_PACK_PART_FMT "shaders.%u.pack"
#define O2N_PACK_PARTS 8
#define O2N_PACK_FIX_NAME "shaders.fix.pack"
#define O2N_PACK_MAGIC "O2NSHPK1"
#define O2N_PACK_MAX (1u << 20)

#define O2N_PACK_TEX_FROM_IMAGE 0x80u
#define O2N_PACK_SBUF_FROM_UBO 0x40u
#define O2N_PACK_SBUF_POOLS 0x80u
#define O2N_PACK_SBUF_POOL_LOG 0x81u
#define O2N_PACK_SBUF_RAW 0x82u
#define O2N_PACK_SBUF_RAW2 0x83u
#define O2N_PACK_CBUF_OWN 1u
#define O2N_PACK_CBUF_C2 2u
#define O2N_PACK_CBUF_GAME 3u
#define O2N_PACK_CBUF_PUSH 24u

#define O2N_PACK_C2_TEX 0x20u
#define O2N_PACK_C2_IMG 0x120u
#define O2N_PACK_C2_SEPTEX 0x168u
#define O2N_PACK_C2_SEPSAMP 0x568u
#define O2N_PACK_C2_SEP_SLOTS 128u
#define O2N_PACK_C2_END 0x968u

#define O2N_PACK_C2_ALONE 0u
#define O2N_PACK_C2_SAMPLER 1u
#define O2N_PACK_C2_SAMP_ID 2u
#define O2N_PACK_C2_SAMP_IMM 3u

#define O2N_PACK_SCRATCH_SET 0x80000000u
#define O2N_PACK_GS_PASSTHROUGH 0x01u

#define O2N_SBUF_NAME "shaders.sbuf"
#define O2N_SBUF_MAGIC "O2NSBUF1"
#define O2N_SBUF_MAX 16384u
#define O2N_SBUF_NONE 0xFFu

#define O2N_DKSH_MAGIC 0x48534B44u

typedef struct {
    char magic[8];
    uint32_t count;
    uint32_t gfx_scratch;
} O2nPackHeader;
_Static_assert(sizeof(O2nPackHeader) == 16, "pack header");

typedef struct {
    uint64_t key;
    uint32_t off;
    uint32_t size;
} O2nPackIndex;
_Static_assert(sizeof(O2nPackIndex) == 16, "pack index");

typedef struct {
    uint8_t dk_stage;
    uint8_t ncbuf;
    uint8_t ntex;
    uint8_t nimg;
    uint8_t nsbuf;
    uint8_t flags;
    uint8_t nc2tex;
    uint8_t reserved;
    uint8_t bind[];
} O2nPackEntry;
_Static_assert(sizeof(O2nPackEntry) == 8, "pack entry");

typedef struct {
    uint8_t binding;
    uint8_t kind;
    uint16_t tex;
    uint16_t samp;
} O2nPackC2Tex;
_Static_assert(sizeof(O2nPackC2Tex) == 6, "pack bank 2 texture");

typedef struct {
    uint64_t key;
    uint8_t n;
    uint8_t reserved[7];
    uint8_t pairs[16][2];
} O2nSbufEntry;
_Static_assert(sizeof(O2nSbufEntry) == 48, "storage slot correction");

typedef struct {
    uint32_t magic;
    uint32_t header_size;
    uint32_t control_size;
    uint32_t code_size;
    uint32_t programs_offset;
    uint32_t program_count;
} O2nDkshHeader;
