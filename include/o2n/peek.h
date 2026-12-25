/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Small expressions of a profile that read the game's memory: start at a register, add and follow pointers, for stall reports and probes. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "o2n/patch.h"

/* limits */
#define O2N_PEEK_MAX 16              /* stall_dump lines */
/* Bytes kept of the text of an expression. stall-dumps.bin has it in each record: fixed. */
#define O2N_PEEK_TEXT_MAX 64
#define O2N_PEEK_SIZE_MAX 256        /* bytes that are printed; more go to a file, */
#define O2N_PEEK_FILE_MAX 0x100000   /* up to this many */
#define O2N_PEEK_STEPS 8
#define O2N_PEEK_REG_SP 31           /* reg: the stack pointer */

/* comparisons of a condition */
enum {
    O2N_PEEK_OP_EQ = 0,
    O2N_PEEK_OP_NE,
    O2N_PEEK_OP_GE,
    O2N_PEEK_OP_LT
};

typedef struct {
    bool load;                       /* follow the pointer, then */
    int64_t add;                     /* add this */
} O2nPeekStep;

typedef struct {
    char module[O2N_PATCH_MODULE_MAX]; /* the place in the game */
    uint32_t offset;                 /* in that module */
    uint8_t reg;                     /* register to start from */
    uint8_t nsteps;                  /* steps used */
    O2nPeekStep step[O2N_PEEK_STEPS];
    uint32_t size;                   /* bytes to print */
    char text[O2N_PEEK_TEXT_MAX];    /* the expression, for the log */
} O2nPeek;

typedef struct {
    /* a condition: (value & mask) op value */
    O2nPeek at;
    uint64_t mask;                   /* bits compared */
    uint64_t value;                  /* with this */
    uint8_t op;                      /* O2N_PEEK_OP_* */
    char text[O2N_PEEK_TEXT_MAX];    /* all of it, for the log */
} O2nPeekCond;

/* reads 8 bytes, false if it cannot */
typedef bool (*O2nPeekRead)(void *ctx, uint64_t addr, uint64_t *out);

/* x19 to x28 keep their value across calls */
static inline bool o2n_peek_callee_saved(const O2nPeek *p) {
    return p->reg >= 19 && p->reg <= 28;
}

/* ---- parsing ---- */
bool o2n_peek_parse(const char *value, O2nPeek *out); /* with a size, as stall_dump has it */
bool o2n_peek_parse_value(const char *value, O2nPeek *out); /* one without a size */
bool o2n_peek_parse_cond(const char *value, O2nPeekCond *out);
/* ---- evaluating ---- */
bool o2n_peek_eval(const O2nPeek *p, uint64_t reg_value,
                   O2nPeekRead read, void *ctx,
                   uint64_t *addr, uint32_t *failed_step); /* failed_step may be NULL */
bool o2n_peek_cond_eval(const O2nPeekCond *c, uint64_t reg_value,
                        O2nPeekRead read, void *ctx, bool *result);
