/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#ifndef O2N_CPULOAD_H
#define O2N_CPULOAD_H

#include <stdint.h>

#define O2N_FW_DEPTH 8
#define O2N_CPU_SEEN 256

enum {
    O2N_FW_CONDVAR = 0,
    O2N_FW_LOCK,
    O2N_FW_SYNC,
    O2N_FW_ADDRESS,
    O2N_FW_SLEEP,
    O2N_FW_IPC,
    O2N_FW_OTHER,
    O2N_FW_KINDS
};

typedef struct {
    uint64_t ticks[O2N_FW_KINDS];
    uint64_t calls[O2N_FW_KINDS];
    uint64_t longest;
    uint32_t longest_svc;
    uint64_t longest_at[O2N_FW_DEPTH];
    uint64_t sleep_longest;
    int64_t sleep_asked;
    uint64_t sleep_at[O2N_FW_DEPTH];
} O2nFrameWaits;

typedef struct {
    uint64_t tid;
    uint64_t cpu;
    uint32_t pass;
} O2nCpuSeen;

typedef struct {
    O2nCpuSeen e[O2N_CPU_SEEN];
    uint32_t pass;
    uint32_t full;
} O2nCpuTable;

typedef struct {
    uint64_t id;
    uint64_t value;
    uint32_t extra;
} O2nTopItem;

uint32_t o2n_fw_kind(uint32_t svc);
const char *o2n_fw_kind_name(uint32_t kind);
void o2n_cpu_begin(O2nCpuTable *t);
uint64_t o2n_cpu_delta(O2nCpuTable *t, uint64_t tid, uint64_t cpu);
void o2n_top_add(O2nTopItem *top, uint32_t n, uint32_t *have,
                 uint64_t id, uint64_t value, uint32_t extra);

#endif
