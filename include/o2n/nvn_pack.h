/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The shader pack on the SD card: deko3d shaders built ahead of time, looked
   up by a key of the game's shader, each with the list of what has to be bound
   for it. Little endian, as written by tools/host/o2n_shpack.py. */

#pragma once

#include <stdint.h>

/* ---- files ---- */

#define O2N_PACK_NAME     "shaders.pack"
#define O2N_PACK_PART_FMT "shaders.%u.pack" /* parts from 1 on, of a pack too large for a file */
#define O2N_PACK_FIX_NAME "shaders.fix.pack" /* searched before the pack, the same inside */
#define O2N_PACK_MAGIC    "O2NSHPK1"
#define O2N_PACK_PARTS    8         /* files at most, without the fix pack */
#define O2N_PACK_MAX      (1u << 20) /* shaders in a file; more means that it is damaged */

/* A small pack takes about a quarter of the space. Behind the head comes O2nPackShared, then
   the index. Shaders that are the same byte for byte are in the file once, so entries of the
   index may name the same place. Each is a zstd frame with its size and a checksum, made with
   the shared words as a raw dictionary, and its code is in another order: for the whole groups
   of O2N_PACK_CODE_GROUP bytes, which are a scheduling word and three instructions of 8 bytes,
   first all scheduling words, then the low 2 bytes of all instructions (their registers), then
   the other 6 of each. What does not fill a group stays behind them. src/common/smallpack.c
   unpacks it. */
#define O2N_PACK_MAGIC_SMALL "PKPSHPK2"
#define O2N_PACK_CODE_GROUP  32u
#define O2N_PACK_SHADER_MAX  (16u << 20) /* unpacked; more means that it is damaged */
#define O2N_PACK_SHARED_MAX  (4u << 20)

/* The pack starts with this, the index follows, sorted by key. */
typedef struct {
    char magic[8];              /* O2N_PACK_MAGIC or O2N_PACK_MAGIC_SMALL */
    uint32_t count;             /* shaders */
    uint32_t gfx_scratch;       /* scratch per warp of graphics stages */
} O2nPackHeader;
_Static_assert(sizeof(O2nPackHeader) == 16, "the head of a pack");

/* A small pack's shared words: shaders as they are packed, one behind the other. */
typedef struct {
    uint32_t off;               /* from the file's start */
    uint32_t size;              /* 0: none */
} O2nPackShared;
_Static_assert(sizeof(O2nPackShared) == 8, "the place of a small pack's shared words");

/* set in gfx_scratch when the pack states it */
#define O2N_PACK_SCRATCH_SET (1u << 31)

typedef struct {
    uint64_t key;               /* of the game's shader */
    uint32_t off;               /* the entry, from the file's start */
    uint32_t size;              /* in the file */
} O2nPackIndex;
_Static_assert(sizeof(O2nPackIndex) == 16, "an index entry of a pack");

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
_Static_assert(sizeof(O2nPackEntry) == 8, "the head of a shader in a pack");

/* O2nPackEntry.flags: a geometry shader that hands its primitives on */
#define O2N_PACK_GS_PASSTHROUGH 1u

/* ---- binding codes ---- */

/* marks in a texture or storage buffer binding */
#define O2N_PACK_TEX_FROM_IMAGE 0x80u /* a texture: the game's image slot in the low bits */
#define O2N_PACK_SBUF_FROM_UBO  0x40u /* storage: the game's uniform slot in the low bits */

/* storage buffer bindings of special meaning; 0xFF stays unbound */
/* the translator's own, for global memory: the table of pools, its log, two windows */
#define O2N_PACK_SBUF_POOLS     0x80u
#define O2N_PACK_SBUF_POOL_LOG  0x81u
#define O2N_PACK_SBUF_RAW       0x82u
#define O2N_PACK_SBUF_RAW2      0x83u

/* constant banks the game does not bind itself */
#define O2N_PACK_CBUF_OWN  1u  /* the shader's constants */
#define O2N_PACK_CBUF_C2   2u  /* texture handles, see below */
#define O2N_PACK_CBUF_GAME 3u  /* from here on the game's 16 uniform buffers */
#define O2N_PACK_CBUF_PUSH 24u /* NVN2's push constants */

/* ---- bank 2 ---- */

/* offsets of the handle words in it */
#define O2N_PACK_C2_TEX       0x20u  /* textures, 8 bytes a slot like the others */
#define O2N_PACK_C2_IMG       0x120u /* images */
#define O2N_PACK_C2_SEPTEX    0x168u /* separate textures, */
#define O2N_PACK_C2_SEPSAMP   0x568u /* and samplers: */
#define O2N_PACK_C2_SEP_SLOTS 128u   /* so many of each */
#define O2N_PACK_C2_END       (O2N_PACK_C2_SEPSAMP + 8u * O2N_PACK_C2_SEP_SLOTS)

/* where the sampler of a handle comes from */
#define O2N_PACK_C2_ALONE    0u /* it is in the texture word */
#define O2N_PACK_C2_SAMPLER  1u /* another word, ORed in */
#define O2N_PACK_C2_SAMP_ID  2u /* another word, the sampler's number */
#define O2N_PACK_C2_SAMP_IMM 3u /* the number is in samp */

typedef struct {
    uint8_t binding;            /* deko3d texture binding */
    uint8_t kind;               /* O2N_PACK_C2_ALONE ... */
    uint16_t tex;               /* offset of the texture word */
    uint16_t samp;              /* of the sampler word, or a number */
} O2nPackC2Tex;
_Static_assert(sizeof(O2nPackC2Tex) == 6, "a bank 2 texture of a pack");

/* ---- corrections of storage buffer slots ---- */

/* A file beside a pack from before storage buffers had the game's slots: a pack's
   header with a magic of its own, then the entries, sorted by key. */
#define O2N_SBUF_NAME  "shaders.sbuf"
#define O2N_SBUF_MAGIC "O2NSBUF1"
#define O2N_SBUF_MAX   (1u << 14)

typedef struct {
    uint64_t key;               /* the shader */
    uint8_t n;                  /* pairs used */
    uint8_t reserved[7];
    uint8_t pairs[16][2];       /* slot in the pack, and the right one */
} O2nSbufEntry;
_Static_assert(sizeof(O2nSbufEntry) == 48, "an entry of the slot table");

/* ---- the compiled shader ---- */

/* the head of a DKSH file */
#define O2N_DKSH_MAGIC 0x48534B44u /* "DKSH" */
typedef struct {
    uint32_t magic;             /* O2N_DKSH_MAGIC */
    uint32_t header_size;       /* of this */
    uint32_t control_size;      /* the part before the code, this included */
    uint32_t code_size;
    uint32_t programs_offset;   /* of the program records, in the control part */
    uint32_t program_count;     /* 1 in a pack */
} O2nDkshHeader;
_Static_assert(sizeof(O2nDkshHeader) == 24, "the head of a DKSH file");

/* Where the DKSH file of an entry begins: behind its lists, on 8 bytes. */
static inline uint32_t o2n_pack_module_at(const O2nPackEntry *e)
{
    const uint32_t binds = (uint32_t)e->ncbuf + e->ntex + e->nimg + e->nsbuf;
    const uint32_t lists = 2 * binds + (uint32_t)(e->nc2tex * sizeof(O2nPackC2Tex));
    return ((uint32_t)sizeof(*e) + lists + 7) & ~7u;
}
