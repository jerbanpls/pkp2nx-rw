/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "o2n/gate.h"   /* O2nGateModule */
#include "o2n/layout.h" /* O2nModuleLayout */

/* Services of the process itself that loading a game needs. Results are the kernel's. */
/* Of the heap, the start is the launcher's and the runtime's own: malloc, and the
   graphics driver's memory. */
#define O2N_LAUNCHER_HEAP (80ull << 20)
#define O2N_HEAP_ALIGN    0x200000ull /* svcSetHeapSize takes only multiples of 2 MiB */

uint32_t o2n_own_process(uint32_t *handle); /* a real handle; 0 with a failure */
/* Connects to sm again. o2n_own_process does it itself: it needs sm's session slot. */
uint32_t o2n_sm_reopen(void);
/* ---- heap: the launcher's part, then bytes for the game's modules ---- */
uint32_t o2n_heap_set_extra(uint64_t bytes);
uint64_t o2n_heap_at(uint64_t offset); /* an address in it; 0: not known */
/* ---- modules ---- */
void o2n_loader_own_image(O2nGateModule *image); /* the runtime's; unchanged if not found */
uint32_t o2n_loader_protect_module(uint64_t at, const O2nModuleLayout *ml);
uint32_t o2n_loader_unmap_module(uint64_t at, uint64_t from, const O2nModuleLayout *ml);
