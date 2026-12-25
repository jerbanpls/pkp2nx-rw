/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/nso.h"
#include "o2n/rewrite.h"

#define O2N_HOOK_TABLE_MAX 128 /* functions in one list */
#define O2N_HOOK_VENEER_WORDS 6
#define O2N_PROBE_VENEER_WORDS 12

typedef struct {
    const char *name;
    uint64_t target;
} O2nHookDef;

typedef struct {
    const char *name;
    uint16_t off;
    bool object;
    bool optional;
} O2nHookSym;

/* A module's image while it can be written, and the address it will run at. */
typedef struct {
    uint8_t *img;
    uint64_t size;
    const O2nNsoHeader *hdr;
    uint64_t addr;
} O2nHookImage;

/* Words of patch area for n veneers of one kind (their length: the two
   O2N_*_VENEER_WORDS). A veneer begins on 8 bytes, as it ends in an address:
   that can cost the first one a word, and with two the sum stays even. */
static inline uint64_t o2n_hook_room(uint32_t n, uint32_t veneer_words)
{
    return (uint64_t)n * veneer_words + 2;
}
uint64_t o2n_hook_find(const uint8_t *img, uint64_t img_size,
                       const O2nNsoHeader *h, const char *name);
uint64_t o2n_hook_find_object(const uint8_t *img, uint64_t img_size,
                              const O2nNsoHeader *h, const char *name);
/* The variable that a small function sets to its argument; 0: not known. */
uint64_t o2n_hook_set_by(const uint8_t *img, uint64_t img_size,
                         const O2nNsoHeader *h, const char *setter);

/* Where the game's code leaves for the runtime: at off in a module whose image is
   at img now and will run at img_addr. target gets index in w17. */
typedef struct {
    uint8_t *img;
    uint64_t text_size;
    uint64_t img_addr;
    uint64_t off;
    uint32_t index;
    uint64_t target;
    bool probe; /* the game goes on behind it; else target answers for the function */
} O2nHookPlace;

/* NULL if a probe can take this instruction's place, or why not. */
const char *o2n_probe_unmovable(uint32_t insn);
/* False: nothing was changed, and err has the reason. */
bool o2n_hook_place(const O2nHookPlace *at, O2nRewriteTarget *t, char *err, size_t errsz);

/* Leads the functions of the list that this module has to their targets. done[]:
   which are; those set on entry are left alone. Returns how many went in now, or
   -1 with the reason in err. */
int o2n_hook_install(const O2nHookImage *in, O2nRewriteTarget *t,
                     const O2nHookDef *defs, uint32_t n, bool *done,
                     char *err, size_t errsz);
