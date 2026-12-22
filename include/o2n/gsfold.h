/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#define O2N_GSFOLD_NAME "shaders.gsfold"
#define O2N_GSFOLD_MAGIC "O2NGSFD1"
#define O2N_GSFOLD_MAX 4096u
#define O2N_GSFOLD_CODE 112u
#define O2N_GSFOLD_STACK 8u
#define O2N_GSFOLD_BANKS 18u

#define O2N_GSFOLD_MASK 1u
#define O2N_GSFOLD_LAYER 2u
#define O2N_GSFOLD_RELATIVE 4u

#define O2N_GSF_KEEP_SHARED (-1)
#define O2N_GSF_KEEP_VIEWPORT (-2)
#define O2N_GSF_KEEP_LAYERS (-3)

enum {
    O2N_GSF_CONST = 1,
    O2N_GSF_LOAD,
    O2N_GSF_ADD,
    O2N_GSF_SUB,
    O2N_GSF_MUL,
    O2N_GSF_SHL,
    O2N_GSF_SHR,
    O2N_GSF_SAR,
    O2N_GSF_AND,
    O2N_GSF_OR,
    O2N_GSF_XOR,
    O2N_GSF_F2I,
    O2N_GSF_F2U,
    O2N_GSF_COUNT
};

typedef struct {
    uint64_t key;
    uint8_t flags;
    uint8_t nmask;
    uint8_t nlayer;
    uint8_t reserved[5];
    uint8_t code[O2N_GSFOLD_CODE];
} O2nGsFold;

_Static_assert(sizeof(O2nGsFold) == 128, "O2nGsFold size must be 128 bytes");

typedef bool (*O2nGsFoldRead)(void *ctx, uint32_t bank, uint32_t offset, uint32_t *word);

bool o2n_gsfold_run(const uint8_t *code, uint32_t n,
                    O2nGsFoldRead read, void *ctx, uint32_t *out);
bool o2n_gsfold_valid(const O2nGsFold *e);
const O2nGsFold *o2n_gsfold_find(const O2nGsFold *t, uint32_t n, uint64_t key);
int o2n_gsfold_copies(uint32_t mask, uint32_t layer, bool relative,
                      uint32_t usable, uint32_t layers,
                      uint8_t vp[16], uint16_t layer_of[16]);
bool o2n_gsfold_io_ok(uint8_t before_sv, uint8_t before_clip,
                      uint8_t gs_sv, uint8_t gs_clip,
                      bool has_ps, uint8_t ps_sv, bool points);
