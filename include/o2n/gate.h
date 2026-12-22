/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "o2n/cpuload.h"

#define O2N_GATE_MAX_MODULES 16
#define O2N_GATE_MAX_HIDDEN 4
#define O2N_GATE_MAX_THREADS 128
#define O2N_GATE_YIELD_SLEEP_NS 20000ULL
#define O2N_GATE_OWN_MAX 8u
#define O2N_HID_SHMEM_SIZE 0x40000ull
#define O2N_GATE_REFUSED_NO_SLOT 1u
#define O2N_GATE_REFUSED_THREADS 2u
#define O2N_GATE_REFUSED_IPC 4u
#define O2N_GATE_NAMED_HOLD 0u
#define O2N_GATE_NAMED_ARG 1u
#define O2N_GATE_NAMED_MSG 2u
#define O2N_GATE_NAMED_BUF 3u
#define O2N_GATE_NAMED_PTR 4u
#define O2N_SVC_TABLE_BYTES (0x80u * 8u)

typedef enum {
    O2N_STOP_NONE = 0,
    O2N_STOP_EXIT,
    O2N_STOP_BREAK,
    O2N_STOP_CRASH,
    O2N_STOP_BAD_SVC,
    O2N_STOP_RETURNED,
    O2N_STOP_RETRY,
    O2N_STOP_UNIMPLEMENTED,
    O2N_STOP_MEMORY,
    O2N_STOP_GPU_MEMORY
} O2nStopReason;

typedef struct {
    uint64_t x[16];
    uint64_t num;
    uint64_t x18;
    uint64_t lr;
    uint64_t nzcv;
    uint64_t cs[10];
} O2nGateFrame;
_Static_assert(sizeof(O2nGateFrame) == 0xF0, "O2nGateFrame size");

typedef struct {
    char name[12];
    uint64_t start;
    uint64_t end;
} O2nGateModule;

typedef struct {
    int reason;
    uint64_t code;
    uint64_t arg0;
    uint64_t arg1;
    uint64_t site;
    uint64_t thread_id;
    char what[96];
} O2nStopInfo;

typedef struct {
    uint8_t svc_allowed[0x100 / 8];
    bool scale_ticks;
    int main_core;
    int main_prio;
    bool core3;
    bool service3;
    O2nGateModule modules[O2N_GATE_MAX_MODULES];
    uint32_t module_count;
    uint64_t modules_start;
    uint64_t modules_end;
    O2nGateModule hidden[O2N_GATE_MAX_HIDDEN];
    uint32_t hidden_count;
    uint64_t cave_start;
    uint64_t cave_end;
    uint64_t heap_base;
    uint64_t heap_reserve;
    bool lazy;
    uint64_t lazy_base;
    uint64_t lazy_cap;
    uint64_t lazy_b;
    uint64_t lazy_side;
    uint64_t lazy_alias;
    uint64_t lazy_heap;
    uint64_t lazy_used7;
    uint64_t lazy_used22;
    uint64_t own_bytes;
    int svc_trace;
    int ipc_trace;
    uint32_t retry_stop;
} O2nGateConfig;

typedef struct {
    uint64_t svc_calls;
    uint64_t svc_by_num[0x100];
    uint64_t threads_created;
    uint64_t lock_spins;
    uint64_t lock_spin_freed;
    uint64_t lock_spin_moved;
    uint64_t lock_spin_ticks;
} O2nGateStats;

typedef struct {
    uint64_t yields;
    uint64_t sleeps;
    uint64_t sleep_ns;
} O2nGateSleeps;

typedef void (*O2nGateRangeFn)(void *ctx, uint64_t addr, uint64_t size);

typedef struct {
    uint32_t svc;
    uint32_t kind;
    uint64_t owner;
} O2nGateNamer;

typedef struct {
    uint64_t mapped;
    uint64_t peak;
    uint64_t maps;
    uint64_t unmaps;
    uint64_t failed;
    uint64_t oom_waited;
    uint64_t oom_failed;
    uint32_t first_rc;
    uint32_t pending;
} O2nGatePhys;

typedef struct {
    uint64_t entry;
    uint64_t thread_handle;
} O2nGameBoot;

extern O2nGateConfig g_o2n_gate;
extern O2nStopInfo g_o2n_stop;
extern O2nGateStats g_o2n_gate_stats;
extern uint32_t g_o2n_lock_spin_mode;
extern bool g_o2n_lock_spin_on;
extern O2nGateSleeps g_o2n_gate_sleeps;
extern uint64_t g_o2n_frame_tls;
extern O2nFrameWaits g_o2n_frame_waits;
extern uint64_t g_o2n_feed_tls;
extern O2nFrameWaits g_o2n_feed_waits;
extern uint64_t g_o2n_hid_shmem;
extern O2nGatePhys g_o2n_gate_phys;
extern uint64_t g_o2n_self_start, g_o2n_self_end;
extern const uint32_t o2n_svc_trampoline_ret[];
extern const uint32_t o2n_svc_table[];

void o2n_gate_reset(void);
void o2n_gate_note_thread(uint32_t handle);
uint32_t o2n_gate_threads(uint32_t *out, uint32_t max);
int32_t o2n_gate_own_priority(uint64_t *tid);
int32_t o2n_gate_vcore_of(uint64_t tid);
void o2n_gate_note_own_thread(const char *name, uint32_t handle);
uint32_t o2n_gate_own_threads(const char **names, uint32_t *handles, uint32_t max);
const char *o2n_gate_svc_name(uint32_t n);
bool o2n_gate_inflight(O2nGateRangeFn fn, void *ctx);
uint32_t o2n_gate_inflight_why(void);
void o2n_gate_inflight_namer(O2nGateNamer *out);
void o2n_gate_inflight_slots(uint32_t *taken, uint32_t *without);
void o2n_gate_hold(uint64_t a, uint64_t a_size, uint64_t b, uint64_t b_size);
uint32_t o2n_gate_commit(uint64_t addr, uint64_t size);
void o2n_gate_phys_status(bool final);
void o2n_gate_lazy_setup(uint64_t base, uint64_t b, uint64_t cap,
                         uint64_t heap, uint64_t alias);
void o2n_gate_stop(int reason, uint64_t code, uint64_t arg0,
                   uint64_t arg1, uint64_t site);
void o2n_gate_stop_what(int reason, uint64_t code, uint64_t arg0,
                        uint64_t site, const char *what);
void o2n_gate_park(void) __attribute__((noreturn));
void o2n_gate_log_backtrace(int level, uint64_t fp);
bool o2n_gate_readable(uint64_t addr, uint64_t size);
bool o2n_gate_writable(uint64_t addr, uint64_t size);
void o2n_gate_describe(uint64_t addr, char *out, unsigned outsz);
void o2n_svc_trampoline(void);
void o2n_gate_dispatch(O2nGateFrame *f, uint64_t game_fp);
void o2n_svc_invoke(uint64_t regs[8], uint32_t num);
void o2n_game_entry(void *boot);
