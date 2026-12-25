/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The game's heap shown twice. Its memory lies at an address B the game
   never sees; each chunk appears at the game's own address G only once it is
   filled, so no thread reads it half done. G to B is one fixed distance. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* ---- The whole range ---- */

/* B minus G, 0 while off. The exception entry (commit_asm.s) reads it. */
extern uint64_t g_o2n_heap_delta;

/* Shows size bytes at b at g from now on, or, with size 0, shows nothing any
   more; either only with nothing mapped. False: it could not be turned on. */
bool o2n_heap_alias(uint64_t g, uint64_t b, uint64_t size);
bool o2n_heap_alias_on(void);

/* Whether a range lies in the shown heap; the B address of g (g itself while off). */
bool o2n_heap_inside(uint64_t addr, uint64_t size);
uint64_t o2n_heap_b(uint64_t g);

/* ---- Parts of it, by game address and in whole pages ---- */

/* Get memory and show it; take it back and return it. While off, plain kernel
   calls on g. Raw kernel calls only: these run inside the exception entry. */
uint32_t o2n_heap_map(uint64_t g, uint64_t size);
uint32_t o2n_heap_unmap(uint64_t g, uint64_t size);

/* Show memory that is already filled at B; show again what was taken or lent. */
uint32_t o2n_heap_show(uint64_t g, uint64_t size);
uint32_t o2n_heap_reshow(uint64_t g, uint64_t size);

/* A part that was to be hidden from the game: its B address, or 0 and why. */
typedef struct {
    uint64_t at;
    uint32_t rc;
} O2nHeapHidden;
/* lend: for loading a game module from it; take: for RAM compression. */
O2nHeapHidden o2n_heap_lend(uint64_t g, uint64_t size);
O2nHeapHidden o2n_heap_take(uint64_t g, uint64_t size);

/* ---- Counters for the status line ---- */

typedef struct {
    uint64_t shown, pieced;       /* shown in one step; in pieces */
    uint64_t taken, taken_pieced; /* the same for taking back */
    uint32_t fail_rc, fails;      /* the first refusal's result; how many */
    /* System pages found inside the heap range, which should never happen,
       and where the first one was. */
    uint64_t tls_pages, tls_first;
} O2nHeapAliasStat;

extern O2nHeapAliasStat g_o2n_heap_stat;
