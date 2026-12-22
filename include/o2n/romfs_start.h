/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The game's start reads its RomFS in tens of thousands of small pieces. The
   first start writes down which (o2n/readplan.h) to O2N_START_READS_NAME in
   the game's folder; a later one reads them ahead, in larger ones, on a
   thread of its own, and serves the game's reads from memory. Every read it
   has nothing for goes the normal way. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define O2N_START_READS_NAME "start-reads.bin"

/* After the RomFS is up (romfs_boot.c). dir: the game's folder. */
void o2n_start_reads_begin(const char *dir, uint64_t image_size, uint64_t key);
/* A read of the game, on its thread. True: done, from memory. */
bool o2n_start_reads_serve(uint64_t off, uint64_t addr, uint64_t size);
/* The game has started: the thread and its memory go, the list is written
   if there was none that fits. whole: false when the start was cut short, by
   an error say; then no list is written. More calls do nothing. */
void o2n_start_reads_end(bool whole);
/* What the last start read in all; 0: not known. */
uint64_t o2n_start_reads_total(void);
