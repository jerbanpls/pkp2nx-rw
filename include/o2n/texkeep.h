/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#ifndef O2N_TEXKEEP_H
#define O2N_TEXKEEP_H

#include <stdbool.h>
#include <stdint.h>

/* The textures finalized last, by slot: they stay for commands that may still
   use them. All 0 is an empty one. */
enum { O2N_TEX_KEEP = 2048 };

typedef struct {
    uint32_t slot[O2N_TEX_KEEP]; /* a ring, 0: a free place; n: slots put in so far */
    uint64_t n;
} O2nTexKeep;

/* Puts a slot in. Returns the one that leaves for it, 0: none. */
uint32_t o2n_tex_keep_add(O2nTexKeep *keep, uint32_t slot);
/* Takes out all that drop says yes to; how many those were. */
uint32_t o2n_tex_keep_drop(O2nTexKeep *keep, bool (*drop)(uint32_t slot, void *arg), void *arg);

#endif
