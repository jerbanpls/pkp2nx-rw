/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The gate: every system call of the game comes through it. It answers some
   itself, passes on others, keeps track of the game's threads and memory, and
   stops the game when it must. */

#pragma once

/* C library types */
#include <stdbool.h>
#include <stdint.h>

#include "o2n/cpuload.h" /* O2nFrameWaits */

/* ---- capacities ---- */

enum {
    O2N_GATE_MAX_THREADS = 128, /* of the game; also calls in flight at one time */
    O2N_GATE_MAX_MODULES = 16,  /* the game's own and those it loads as it runs */
    O2N_GATE_MAX_HIDDEN = 4,
    O2N_GATE_OWN_MAX = 8,       /* threads of the runtime that have a name */
};

#define O2N_GATE_YIELD_SLEEP_NS 20000ull /* what a yield of the game becomes */
/* libnx's HidSharedMemory, by which the game's mapping of it is known */
#define O2N_HID_SHMEM_SIZE 0x40000
#define O2N_SVC_TABLE_BYTES (0x80 * 8) /* o2n_svc_table: svc and branch for each number */

/* bits saying why calls in flight cannot all be listed */
enum {
    O2N_GATE_REFUSED_NO_SLOT = 1 << 0, /* a thread found no slot for its call */
    O2N_GATE_REFUSED_THREADS = 1 << 1, /* more threads than the list holds */
    O2N_GATE_REFUSED_IPC = 1 << 2,     /* a request that cannot be read */
};

/* how a call in flight names a piece of memory */
enum {
    O2N_GATE_NAMED_HOLD, /* no call: o2n_gate_hold */
    O2N_GATE_NAMED_ARG,  /* an argument of its own */
    O2N_GATE_NAMED_MSG,  /* the buffer with the request */
    O2N_GATE_NAMED_BUF,  /* a buffer the request names */
    O2N_GATE_NAMED_PTR,  /* an address inside either: what follows it */
};

/* ---- types ---- */

/* Why the game was stopped. */
enum {
    O2N_STOP_NONE,          /* it was not */
    O2N_STOP_EXIT,          /* svcExitProcess */
    O2N_STOP_BREAK,         /* svcBreak, or an SDK abort */
    O2N_STOP_CRASH,         /* a CPU exception */
    O2N_STOP_BAD_SVC,       /* a call its NPDM does not allow */
    O2N_STOP_RETURNED,      /* its entry function came back */
    O2N_STOP_RETRY,         /* one request failed again and again */
    O2N_STOP_UNIMPLEMENTED, /* a function that the runtime does not have */
    O2N_STOP_MEMORY,        /* no memory for a chunk of the lazy heap */
    O2N_STOP_GPU_MEMORY     /* out of graphics memory */
};

/* The game's registers as the trampoline saves them. */
typedef struct {
    uint64_t x[16];    /* x0 to x15 */
    uint64_t num;      /* the call number */
    uint64_t x18;      /* platform register */
    uint64_t lr;       /* return address */
    uint64_t nzcv;     /* flags */
    uint64_t cs[10];   /* x19 to x28 */
} O2nGateFrame;
_Static_assert(sizeof(O2nGateFrame) == 0xF0, "O2nGateFrame size");

/* A span of game code, by name. */
typedef struct {
    char name[12];     /* main, sdk, nro0, ... */
    uint64_t start;
    uint64_t end;      /* first byte after it */
} O2nGateModule;

/* What stopped the game, for the report. */
typedef struct {
    int reason;        /* O2N_STOP_* */
    uint64_t code;     /* result or fault code */
    uint64_t arg0;     /* two values that */
    uint64_t arg1;     /* depend on reason */
    uint64_t site;     /* game address */
    uint64_t thread_id; /* the one that was stopped first */
    char what[96];     /* said in words */
} O2nStopInfo;

/* How the gate treats the game, set up before it starts. */
typedef struct {
    uint8_t svc_allowed[0x100 / 8]; /* a bit per call number */
    bool scale_ticks;               /* convert the system counter */
    int main_core;                  /* of the game's first thread */
    int main_prio;
    bool core3;                     /* fourth core for the game */
    bool service3;                  /* or for the service thread */
    O2nGateModule modules[O2N_GATE_MAX_MODULES]; /* the game's, ldr:ro's among them */
    uint32_t module_count;
    uint64_t modules_start;         /* bounds of all of them */
    uint64_t modules_end;
    O2nGateModule hidden[O2N_GATE_MAX_HIDDEN]; /* ours: named in logs only */
    uint32_t hidden_count;
    uint64_t cave_start;            /* code of the profile's patches */
    uint64_t cave_end;
    uint64_t heap_base;             /* the game's heap */
    uint64_t heap_reserve;          /* its size */
    bool lazy;                      /* memory = lazy: */
    uint64_t lazy_base;             /* the lazy heap */
    uint64_t lazy_cap;              /* its largest size */
    uint64_t lazy_b;                /* regions told to the game */
    uint64_t lazy_side;
    uint64_t lazy_alias;
    uint64_t lazy_heap;             /* heap size the game asked for */
    uint64_t lazy_used7;            /* base of the used-memory */
    uint64_t lazy_used22;           /* figures it is told */
    uint64_t own_bytes;             /* kept for us, hidden from it */
    struct { int svc, ipc; } trace; /* each an O2nTraceMode */
    uint32_t retry_stop;            /* see o2n/config.h */
} O2nGateConfig;

/* Running counts. */
typedef struct {
    uint64_t svc_calls;         /* all of them */
    uint64_t svc_by_num[0x100]; /* by call number */
    uint64_t threads_created;   /* CreateThread calls, failed ones too */
    /* lock_spin: locks spun on, got, handed on, and time spent */
    uint64_t lock_spins;
    uint64_t lock_spin_freed;
    uint64_t lock_spin_moved;
    uint64_t lock_spin_ticks;
} O2nGateStats;

/* Sleeps of zero length the game asked for. */
typedef struct {
    uint64_t yields;   /* passed on as yields */
    uint64_t sleeps;   /* turned into short sleeps */
    uint64_t sleep_ns; /* their total */
} O2nGateSleeps;

/* lock_spin: look at a game lock before waiting for it (o2n/lockspin.h). */
typedef struct {
    uint32_t mode; /* the setting, O2N_LOCK_SPIN_* */
    bool on;       /* in effect now; changes while the game runs */
} O2nLockSpin;

/* fourth_core = shared: the game's workers on the console's core 3 as well. */
typedef struct {
    bool used;       /* the setting asks for it */
    bool alternates; /* shared_alternate: on and off in turns, to compare */
    bool on;         /* in effect now */
} O2nShare3;

/* The game's threads by that, each counted once. */
typedef struct {
    uint32_t there;       /* the kernel lets them run on core 3 */
    uint32_t waiting;     /* workers without it: off now, or too urgent */
    uint32_t kept;        /* the game chose their cores */
    uint32_t unknown;     /* closed, or not readable */
    uint32_t refused, rc; /* masks the kernel refused since the start, its last answer */
} O2nShare3Count;

/* Which call keeps the memory, for a report. */
typedef struct {
    uint32_t svc;      /* call number; 0: held, no call's */
    uint32_t kind;     /* O2N_GATE_NAMED_* */
    uint64_t owner;    /* thread */
} O2nGateNamer;

typedef void (*O2nGateRangeFn)(void *ctx, const O2nGateNamer *who, uint64_t addr,
                               uint64_t size);

/* Physical memory the game maps itself. */
typedef struct {
    uint64_t mapped;                 /* bytes now */
    uint64_t peak;                   /* most bytes at once */
    uint64_t maps;                   /* calls */
    uint64_t unmaps;
    uint64_t failed;                 /* refused maps */
    uint64_t oom_waited;             /* waited for memory, got it */
    uint64_t oom_failed;             /* waited in vain */
    uint32_t first_rc;               /* first failure's result */
    uint32_t pending;                /* calls waiting now */
} O2nGatePhys;

/* What o2n_game_entry() is handed. */
typedef struct {
    uint64_t entry;                  /* first instruction */
    uint64_t thread_handle;          /* of the thread running it */
} O2nGameBoot;

/* The longest request to a service in a while; ticks 0: there was none. */
typedef struct {
    uint64_t ticks;
    uint32_t handle, cmd;
} O2nGateLongest;

/* ---- shared state ---- */

extern O2nGateConfig g_o2n_gate;
extern O2nStopInfo g_o2n_stop; /* reason is written last */
extern O2nGateStats g_o2n_gate_stats;
extern O2nGatePhys g_o2n_gate_phys;
extern O2nLockSpin g_o2n_lock_spin;
extern O2nShare3 g_o2n_share3;

/* A thread whose calls are timed: found by its TLS address (0: not known yet). */
typedef struct {
    uint64_t tls;
    O2nFrameWaits waits;
} O2nTimedThread;

extern O2nTimedThread g_o2n_frame, g_o2n_feed; /* presents; feeds the GPU */

extern uint64_t g_o2n_hid_shmem; /* where the game has the controllers' memory; 0: nowhere */
extern O2nGateModule g_o2n_self;         /* our own code */
/* gate_asm.s: its SVC instructions, and where the dispatcher comes back to. For telling
   from a thread's pc and stack what it is doing. */
extern const uint8_t o2n_svc_table[O2N_SVC_TABLE_BYTES], o2n_svc_trampoline_ret[];

/* ---- entry and dispatch ---- */

void o2n_svc_trampoline(void); /* the game's rewritten SVCs come in here */
void o2n_game_entry(O2nGameBoot *boot) __attribute__((noreturn)); /* its main thread starts here */
void o2n_gate_on_return(void) __attribute__((noreturn)); /* the game's entry came back */
/* The SVC with that number (below 0x80): x0 to x7 from regs, and the answer back there. */
void o2n_svc_invoke(uint64_t regs[8], uint32_t num);
void o2n_gate_dispatch(O2nGateFrame *f, uint64_t game_fp); /* one call, for the trampoline */
void o2n_gate_reset(void); /* before a run, and before g_o2n_gate is filled in */
const char *o2n_gate_svc_name(uint32_t n);
O2nGateLongest o2n_gate_take_longest(void); /* since the last call */
O2nGateSleeps o2n_gate_sleeps(void);         /* since the game started */
void o2n_gate_phys_status(bool final); /* logs O2nGatePhys if it changed, or at the end */

/* ---- threads ---- */

void o2n_gate_note_thread(uint32_t handle); /* a new one of the game's; 0 is ignored */
uint32_t o2n_gate_threads(uint32_t *out, uint32_t max); /* handles of those there are */
/* The priority the game gave the calling thread, -1: not known; tid (or NULL) gets its id. */
int32_t o2n_gate_own_priority(uint64_t *tid);
int32_t o2n_gate_vcore_of(uint64_t tid); /* the core past 2 it was pinned to, or -1 */
void o2n_gate_share3(bool on); /* the workers get core 3, or lose it */
O2nShare3Count o2n_gate_share3_count(void);
/* threads of the runtime, listed by name */
void o2n_gate_note_own_thread(const char *name, uint32_t handle); /* keeps the pointer */
uint32_t o2n_gate_own_threads(const char **names, uint32_t *handles, uint32_t max);

/* ---- memory ---- */

void o2n_gate_lazy_setup(uint64_t base, uint64_t b, uint64_t cap,
                         uint64_t heap, uint64_t alias);
/* Maps what the range lacks: lazy memory, and what was given back. 0 or a kernel result. */
uint32_t o2n_gate_commit(uint64_t addr, uint64_t size);
/* Keeps two ranges in use while a call of ours works on them. */
void o2n_gate_hold(uint64_t a, uint64_t a_size, uint64_t b, uint64_t b_size);
/* The same for the buffer of the request that this thread is in, while it is answered here; size 0: no more. */
void o2n_gate_keep_buffer(uint64_t addr, uint64_t size);
/* The ranges calls in flight use: fn gets each and whose it is; false if the list is not
   complete, and o2n_gate_inflight_why() has the O2N_GATE_REFUSED_* bits. */
bool o2n_gate_inflight(O2nGateRangeFn fn, void *ctx);
uint32_t o2n_gate_inflight_why(void);
/* slots in use, and threads that wait in a call without one */
void o2n_gate_inflight_slots(uint32_t *taken, uint32_t *without);

/* game memory: may it be read or written, and what is at an address */
bool o2n_gate_readable(uint64_t addr, uint64_t size);
bool o2n_gate_writable(uint64_t addr, uint64_t size);
/* "module+0x123", or the bare number where nothing of ours or the game's is */
void o2n_gate_describe(uint64_t addr, char *out, unsigned outsz);

/* ---- stopping ---- */

/* Note the reason; the second form adds words to it. */
void o2n_gate_stop(int reason, uint64_t code, uint64_t arg0,
                   uint64_t arg1, uint64_t site);
void o2n_gate_stop_what(int reason, uint64_t code, uint64_t arg0,
                        uint64_t site, const char *what);
void o2n_gate_log_backtrace(int level, uint64_t fp); /* the frames from fp on */
/* The calling game thread never runs on. */
void o2n_gate_park(void) __attribute__((noreturn));
