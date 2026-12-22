/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#define O2N_HEAP_RC_REFUSED 0xd401u

typedef struct {
    uint64_t shown;
    uint64_t pieced;
    uint64_t taken;
    uint64_t taken_pieced;
    uint32_t fail_rc;
    uint32_t fails;
    uint64_t tls_pages;
    uint64_t tls_first;
} O2nHeapAliasStat;

extern uint64_t g_o2n_heap_delta;
extern O2nHeapAliasStat g_o2n_heap_stat;

bool o2n_heap_alias_setup(uint64_t g, uint64_t b, uint64_t size);
void o2n_heap_alias_off(void);
bool o2n_heap_alias_on(void);
bool o2n_heap_inside(uint64_t addr, uint64_t size);
uint32_t o2n_heap_map(uint64_t g, uint64_t size);
uint32_t o2n_heap_unmap(uint64_t g, uint64_t size);
uint32_t o2n_heap_show(uint64_t g, uint64_t size);
uint64_t o2n_heap_b(uint64_t g);
uint64_t o2n_heap_lend(uint64_t g, uint64_t size, uint32_t *rc);
uint64_t o2n_heap_take(uint64_t g, uint64_t size, uint32_t *rc);
uint32_t o2n_heap_reshow(uint64_t g, uint64_t size);
