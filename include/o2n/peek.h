/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "o2n/patch.h"

#define O2N_PEEK_MAX 16
#define O2N_PEEK_STEPS 8
#define O2N_PEEK_SIZE_MAX 0x100u
#define O2N_PEEK_FILE_MAX 0x100000u
#define O2N_PEEK_TEXT_MAX 64
#define O2N_PEEK_REG_SP 31

enum {
    O2N_PEEK_OP_EQ = 0,
    O2N_PEEK_OP_NE,
    O2N_PEEK_OP_GE,
    O2N_PEEK_OP_LT
};

typedef struct {
    bool load;
    int64_t add;
} O2nPeekStep;

typedef struct {
    char module[O2N_PATCH_MODULE_MAX];
    uint32_t offset;
    uint8_t reg;
    uint8_t nsteps;
    O2nPeekStep step[O2N_PEEK_STEPS];
    uint32_t size;
    char text[O2N_PEEK_TEXT_MAX];
} O2nPeek;

typedef struct {
    O2nPeek at;
    uint64_t mask;
    uint64_t value;
    uint8_t op;
    char text[O2N_PEEK_TEXT_MAX];
} O2nPeekCond;

typedef bool (*O2nPeekRead)(void *ctx, uint64_t addr, uint64_t *out);

static inline bool o2n_peek_callee_saved(const O2nPeek *p) {
    return p->reg >= 19 && p->reg <= 28;
}

bool o2n_peek_parse(const char *value, O2nPeek *out);
bool o2n_peek_parse_value(const char *value, O2nPeek *out);
bool o2n_peek_parse_cond(const char *value, O2nPeekCond *out);
bool o2n_peek_eval(const O2nPeek *p, uint64_t reg_value,
                   O2nPeekRead read, void *ctx,
                   uint64_t *addr, uint32_t *failed_step);
bool o2n_peek_cond_eval(const O2nPeekCond *c, uint64_t reg_value,
                        O2nPeekRead read, void *ctx, bool *result);
