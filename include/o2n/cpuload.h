/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

/* Where processor time goes, for the frame pacing report: what one watched
   thread waits for, and how long every thread ran between two reports. */

#include <stdint.h>

/* ---- Waits of one thread ---- */

/* The kinds a kernel call is counted under; the names say what is waited for. */
enum {
    O2N_FW_CONDVAR = 0, /* a condition variable */
    O2N_FW_LOCK,        /* a mutex another thread holds */
    O2N_FW_SYNC,        /* events and other handles */
    O2N_FW_ADDRESS,     /* a word in memory to change */
    O2N_FW_SLEEP,       /* the clock, or only another thread's turn */
    O2N_FW_IPC,         /* an answer from a system service */
    O2N_FW_OTHER,       /* every other call */
    O2N_FW_KINDS
};

uint32_t o2n_fw_kind(uint32_t svc);
const char *o2n_fw_kind_name(uint32_t kind); /* for the log; "?" for none of them */

/* Return addresses kept of a long wait, innermost first. */
#define O2N_FW_DEPTH 8

/* The longest call of one sort since the reader last wrote 0 to its time. What
   and where are written before the time. */
typedef struct {
    uint64_t ticks;
    uint64_t what; /* the call number, or the nanoseconds a sleep asked for */
    uint64_t from[O2N_FW_DEPTH];
} O2nLongCall;

/* ticks and calls only grow. */
typedef struct {
    uint64_t ticks[O2N_FW_KINDS], calls[O2N_FW_KINDS];
    O2nLongCall any, sleep; /* of every kind; of the sleeps */
} O2nFrameWaits;

/* ---- Running time of every thread ---- */

/* Threads remembered at a time: twice those the gate follows (O2N_GATE_MAX_THREADS). */
#define O2N_CPU_SEEN 256u

/* A thread's total at the last look; pass says which look that was. */
typedef struct {
    uint64_t tid, cpu;
    uint32_t pass; /* 0: the entry was never used */
} O2nCpuSeen;

typedef struct {
    O2nCpuSeen e[O2N_CPU_SEEN];
    uint32_t pass; /* the current look */
    uint32_t full; /* threads that found no free entry */
} O2nCpuTable;

/* Start a look, then ask for each thread how much its total grew since the last. */
void o2n_cpu_begin(O2nCpuTable *table);
uint64_t o2n_cpu_delta(O2nCpuTable *table, uint64_t tid, uint64_t total);

/* ---- The largest few of many values ---- */

typedef struct {
    uint64_t id, value;
    uint32_t extra; /* the caller's own, such as the thread's handle */
} O2nTopItem;

/* Sorts one item into top[0..n), largest first; *have counts those in use. */
void o2n_top_add(O2nTopItem *top, uint32_t n, uint32_t *have, O2nTopItem item);
