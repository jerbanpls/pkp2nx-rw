/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* What main.npdm says about a program; npdm.c has the format. */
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
    char name[17]; /* 16 bytes in the file, which need not end */
    uint64_t program_id;
    uint32_t acid_sig_area; /* bytes of signature and key before the ACID magic */
    bool switch2;
    bool has_thread_info; /* the four below are given */
    uint8_t lowest_priority, highest_priority; /* the lowest is the larger number */
    uint8_t min_core, max_core;
    uint8_t syscalls[0xC0 / 8];
    uint32_t kernel_version;
} O2nNpdm;

/* 0 with *out filled in, or not 0 with the reason in err. */
int o2n_npdm_parse(const uint8_t *data, size_t len, O2nNpdm *out, char *err, size_t errsz);

/* Whether the program may make this system call. */
static inline bool o2n_npdm_has_svc(const O2nNpdm *n, unsigned svc)
{
    return svc < 0xC0 && ((n->syscalls[svc / 8] >> (svc % 8)) & 1u) != 0;
}
