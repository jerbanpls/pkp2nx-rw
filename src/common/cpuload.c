// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/cpuload.h>

uint32_t o2n_fw_kind(uint32_t svc)
{
    if (svc >= 0x21 && svc <= 0x23) return O2N_FW_IPC;
    switch (svc) {
    case 0x0b: return O2N_FW_SLEEP;
    case 0x18: return O2N_FW_SYNC;
    case 0x1a: return O2N_FW_LOCK;
    case 0x1c: return O2N_FW_CONDVAR;
    case 0x34: return O2N_FW_ADDRESS;
    default: return O2N_FW_OTHER;
    }
}

const char *o2n_fw_kind_name(uint32_t kind)
{
    static const char *const labels[O2N_FW_KINDS] = {
        [O2N_FW_IPC] = "IPC",
        [O2N_FW_SLEEP] = "sleeps and yields",
        [O2N_FW_SYNC] = "sync objects",
        [O2N_FW_LOCK] = "locks",
        [O2N_FW_ADDRESS] = "address waits",
        [O2N_FW_CONDVAR] = "condition variables",
        [O2N_FW_OTHER] = "other"
    };
    return kind < O2N_FW_KINDS ? labels[kind] : "?";
}

void o2n_cpu_begin(O2nCpuTable *table)
{
    ++table->pass;
}

uint64_t o2n_cpu_delta(O2nCpuTable *table, uint64_t tid, uint64_t cpu)
{
    /* Probe from the ID to make repeat samples cheap. Holes left by
     * expired records must not hide a still-live collision. */
    O2nCpuSeen *vacant = 0;
    for (unsigned i=0; i<O2N_CPU_SEEN; ++i) {
        O2nCpuSeen *sample = table->e + (tid+i)%O2N_CPU_SEEN;
        if (!sample->pass) {
            if (!vacant) vacant = sample;
            break;
        }
        /* Also after a pass that missed the thread, or its whole life's time
         * would count as this pass's. */
        if (table->pass-sample->pass > 1 && !vacant && sample->tid != tid) vacant = sample;
        if (sample->tid == tid) {
            uint64_t previous = sample->cpu;
            sample->pass = table->pass;
            sample->cpu = cpu;
            return cpu > previous ? cpu-previous : 0;
        }
    }
    if (vacant) {
        *vacant = (O2nCpuSeen){tid,cpu,table->pass};
        return cpu;
    }
    ++table->full;
    return 0;
}

void o2n_top_add(O2nTopItem *top, uint32_t n, uint32_t *have, uint64_t id, uint64_t value,
                 uint32_t extra)
{
    if (!n || (*have == n && top[n-1].value >= value)) return;
    if (*have < n) ++*have;
    unsigned pos = *have-1;
    while (pos && top[pos-1].value < value) {
        top[pos] = top[pos-1];
        --pos;
    }
    top[pos] = (O2nTopItem){id,value,extra};
}
