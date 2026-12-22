/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The shader pack on the SD card: deko3d shaders built ahead of time, looked
   up by a key of the game's shader, each with the list of what has to be bound
   for it. Little endian, as written by tools/host/o2n_shpack.py. */

#pragma once

#include <stdint.h>

/* ---- files ---- */

#define O2N_PACK_NAME     "shaders.pack"      /* the pack, */
#define O2N_PACK_PART_FMT "shaders.%u.pack"   /* or its parts */
#define O2N_PACK_PARTS    8                   /* at most */
#define O2N_PACK_FIX_NAME "shaders.fix.pack"  /* replacements */
#define O2N_PACK_MAGIC    "O2NSHPK1"
#define O2N_PACK_MAX      (1u << 20)          /* shaders in a pack */
#define O2N_DKSH_MAGIC    0x48534B44u         /* "DKSH" */

/* The pack starts with this, the index follows, sorted by key. */
typedef struct {
    char magic[8];              /* O2N_PACK_MAGIC */
    uint32_t count;             /* shaders */
    uint32_t gfx_scratch;       /* scratch per warp of graphics stages */
} O2nPackHeader;
_Static_assert(sizeof(O2nPackHeader) == 16, "pack header");

/* set in gfx_scratch when the pack states it */
#define O2N_PACK_SCRATCH_SET 0x80000000u

typedef struct {
    uint64_t key;               /* of the game's shader */
    uint32_t off;               /* the entry, from the file's start */
    uint32_t size;
} O2nPackIndex;
_Static_assert(sizeof(O2nPackIndex) == 16, "pack index");

/* An entry: these counts, then the bindings, then the shader. */
typedef struct {
    uint8_t dk_stage;           /* DkStage */
    uint8_t ncbuf;              /* constant buffers */
    uint8_t ntex;               /* textures */
    uint8_t nimg;               /* images */
    uint8_t nsbuf;              /* storage buffers */
    uint8_t flags;              /* O2N_PACK_GS_PASSTHROUGH */
    uint8_t nc2tex;             /* handles made from bank 2 */
    uint8_t reserved;
    uint8_t bind[];             /* the lists */
} O2nPackEntry;
_Static_assert(sizeof(O2nPackEntry) == 8, "pack entry");

#define O2N_PACK_GS_PASSTHROUGH 0x01u

/* ---- binding codes ---- */

/* marks in a texture or storage buffer binding */
#define O2N_PACK_TEX_FROM_IMAGE 0x80u /* the texture is an image's */
#define O2N_PACK_SBUF_FROM_UBO  0x40u /* address from a uniform buffer */

/* storage buffer bindings of special meaning */
#define O2N_PACK_SBUF_POOLS     0x80u
#define O2N_PACK_SBUF_POOL_LOG  0x81u
#define O2N_PACK_SBUF_RAW       0x82u /* windows on raw GPU memory */
#define O2N_PACK_SBUF_RAW2      0x83u

/* constant banks the game does not bind itself */
#define O2N_PACK_CBUF_OWN  1u   /* the shader's constants */
#define O2N_PACK_CBUF_C2   2u   /* bank 2 */
#define O2N_PACK_CBUF_GAME 3u   /* the game's own */
#define O2N_PACK_CBUF_PUSH 24u  /* pushed values */

/* ---- bank 2 ---- */

/* offsets of the handle words in it */
#define O2N_PACK_C2_TEX       0x20u  /* textures */
#define O2N_PACK_C2_IMG       0x120u /* images */
#define O2N_PACK_C2_SEPTEX    0x168u /* textures without sampler */
#define O2N_PACK_C2_SEPSAMP   0x568u /* samplers on their own */
#define O2N_PACK_C2_END       0x968u
#define O2N_PACK_C2_SEP_SLOTS 128u   /* of each of the last two */

/* where the sampler of a handle comes from */
#define O2N_PACK_C2_ALONE    0u /* the texture word has it */
#define O2N_PACK_C2_SAMPLER  1u /* a sampler word */
#define O2N_PACK_C2_SAMP_ID  2u /* a sampler number */
#define O2N_PACK_C2_SAMP_IMM 3u /* a number in the code */

typedef struct {
    uint8_t binding;            /* deko3d texture binding */
    uint8_t kind;               /* O2N_PACK_C2_ALONE ... */
    uint16_t tex;               /* offset of the texture word */
    uint16_t samp;              /* of the sampler word, or a number */
} O2nPackC2Tex;
_Static_assert(sizeof(O2nPackC2Tex) == 6, "pack bank 2 texture");

/* ---- corrections of storage buffer slots ---- */

#define O2N_SBUF_NAME  "shaders.sbuf"
#define O2N_SBUF_MAGIC "O2NSBUF1"
#define O2N_SBUF_MAX   16384u   /* entries */
#define O2N_SBUF_NONE  0xFFu    /* no slot */

typedef struct {
    uint64_t key;               /* the shader */
    uint8_t n;                  /* pairs used */
    uint8_t reserved[7];
    uint8_t pairs[16][2];       /* slot in the pack, and the right one */
} O2nSbufEntry;
_Static_assert(sizeof(O2nSbufEntry) == 48, "storage slot correction");

/* ---- the compiled shader ---- */

/* the head of a DKSH file */
typedef struct {
    uint32_t magic;             /* O2N_DKSH_MAGIC */
    uint32_t header_size;
    uint32_t control_size;
    uint32_t code_size;
    uint32_t programs_offset;
    uint32_t program_count;
} O2nDkshHeader;
