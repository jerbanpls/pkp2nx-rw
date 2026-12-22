/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* What a start of the game reads of its RomFS, as a list of larger pieces in
   the order they are needed. A start notes its reads here (add); the next one
   reads the pieces ahead (src/runtime/romfs_start.c). No console calls, so
   tests/test_readplan.c runs it on the PC. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define O2N_READPLAN_MAX 8192u       /* pieces */
#define O2N_READPLAN_PIECE (1u << 20) /* the longest piece */

typedef struct {
    uint64_t off;  /* in the RomFS image */
    uint32_t len;
    uint32_t used; /* bytes the game reads of it, what it reads twice counted twice */
} O2nReadPiece;

typedef struct {
    O2nReadPiece *piece; /* O2N_READPLAN_MAX of them */
    uint32_t count;
    bool full;
} O2nReadPlan;

/* The game read size bytes at off: part of a late piece, or a new one. */
void o2n_readplan_add(O2nReadPlan *p, uint64_t off, uint64_t size);

typedef struct {
    char magic[4];
    uint32_t count;
    uint64_t key;   /* which RomFS image the offsets are for */
    uint64_t bytes; /* read until the end of the start */
} O2nReadPlanHeader;

/* Whether a file's header and pieces can be used for the image. */
bool o2n_readplan_ok(const O2nReadPlanHeader *h, const O2nReadPiece *piece, size_t file_size,
                     uint64_t key, uint64_t image_size);

/* The pieces' numbers sorted by offset, into order. */
void o2n_readplan_sort(const O2nReadPiece *piece, uint32_t count, uint16_t *order);
/* The earliest piece from number `from` on that holds all of the read; -1: none. */
int o2n_readplan_find(const O2nReadPiece *piece, uint32_t count, const uint16_t *order,
                      uint32_t from, uint64_t off, uint64_t size);
