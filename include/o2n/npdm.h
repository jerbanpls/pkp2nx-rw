/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t flags;
    bool is_64bit;
    uint8_t address_space;
    uint8_t main_priority;
    uint8_t main_core;
    uint32_t meta_unknown10;
    uint32_t system_resource;
    uint32_t version;
    uint32_t main_stack_size;
    char name[17];
    uint64_t program_id;
    uint32_t acid_sig_area;
    bool switch2;
    bool has_thread_info;
    uint8_t lowest_priority, highest_priority, min_core, max_core;
    uint8_t syscalls[0xC0 / 8];
    uint32_t kernel_version;
} O2nNpdm;

int o2n_npdm_parse(const uint8_t *data, size_t len, O2nNpdm *out, char *err, size_t errsz);

static inline bool o2n_npdm_has_svc(const O2nNpdm *n, unsigned svc)
{
    return svc < 0xC0 && ((n->syscalls[svc / 8] >> (svc % 8)) & 1u) != 0;
}
