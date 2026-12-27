/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Log lines reach the card only when the launcher's main thread writes them,
   so a stop of that thread leaves no trace of itself. These two threads look
   for that: one from the self-tests to the game's start, one from then on. */

#include "boot_priv.h"

#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "o2n/fan.h"
#include "o2n/gate.h"
#include "o2n/gfx.h"
#include "o2n/reclaim.h"
#include "o2n/stall.h"

/* A thread's place in the code: it is paused while its registers are read, tell
   logs them, and its call chain is logged below. */
typedef struct {
    char pc[48], lr[48];
} Place;

static Result thread_place(Handle thread, Place *at, void (*tell)(const Place *at, void *arg),
                           void *arg)
{
    ThreadContext ctx;
    Result rc = svcSetThreadActivity(thread, ThreadActivity_Paused);
    if (R_FAILED(rc)) {
        return rc;
    }
    rc = svcGetThreadContext3(&ctx, thread);
    if (R_SUCCEEDED(rc)) {
        o2n_gate_describe(ctx.pc.x, at->pc, sizeof(at->pc));
        o2n_gate_describe(ctx.lr, at->lr, sizeof(at->lr));
        tell(at, arg);
        o2n_gate_log_backtrace(O2N_LOG_ERROR, ctx.fp);
    }
    svcSetThreadActivity(thread, ThreadActivity_Runnable);
    return rc;
}

/* --- before the game runs -------------------------------------------------- */

#define BOOT_LOOKS 50 /* of 100 ms: 5 s */

static const char *volatile g_step = "the self-tests";
static volatile bool g_started;
static Thread g_thread;
static bool g_on; /* it runs, or its end was not waited for yet */

static void tell_boot(const Place *at, void *arg)
{
    O2N_ERR("watchdog: the game has not started after 5 s; the launcher is at: %s; pc %s, "
            "lr %s, call chain:",
            (const char *)arg, at->pc, at->lr);
}

static void boot_watch_main(void *arg)
{
    for (int k = 0; k < BOOT_LOOKS; k++) {
        if (g_started) {
            return;
        }
        svcSleepThread(100000000);
    }
    if (g_started) {
        return;
    }
    Place at;
    const char *step = g_step;
    const Result rc = thread_place(envGetMainThreadHandle(), &at, tell_boot, (void *)step);
    if (R_FAILED(rc)) {
        O2N_ERR("watchdog: the game has not started after 5 s; the launcher is at: %s; its "
                "registers cannot be read (0x%x)",
                step, rc);
    }
    o2n_logfile_pump();
}

void boot_watch_start(void)
{
    g_on = R_SUCCEEDED(threadCreate(&g_thread, boot_watch_main, NULL, NULL, 0x4000, 0x2C, -2)) &&
           R_SUCCEEDED(threadStart(&g_thread));
}

void boot_watch_step(const char *what)
{
    g_step = what;
    o2n_logfile_pump();
}

void boot_watch_stop(void)
{
    g_started = true;
    if (g_on) {
        threadWaitForExit(&g_thread);
        threadClose(&g_thread);
        g_on = false;
    }
}

/* --- heartbeat.txt --------------------------------------------------------- */

/* Next to the log, through its own file handle, flushed line by line: 64 lines
   of 512 bytes written round and round, so its size never changes. The newest
   line has the largest uptime. */
#define HB_LINES 64u
#define HB_BYTES 512

static int g_hb = -1;
static uint32_t g_hb_next;

__attribute__((format(printf, 1, 2))) static void hb_line(const char *fmt, ...)
{
    char line[HB_BYTES];
    va_list ap;
    if (g_hb < 0) {
        return;
    }
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    n = n < 0 ? 0 : n < HB_BYTES ? n : HB_BYTES - 1;
    memset(line + n, ' ', (size_t)(HB_BYTES - n));
    line[HB_BYTES - 1] = '\n';
    lseek(g_hb, (off_t)(g_hb_next++ % HB_LINES) * HB_BYTES, SEEK_SET);
    write(g_hb, line, HB_BYTES);
    fsync(g_hb);
}

static void hb_open(void)
{
    char path[O2N_PATH_MAX];
    o2n_log_path(path, sizeof(path), "heartbeat.txt");
    g_hb = open(path, O_RDWR | O_CREAT | O_TRUNC, 0666);
    for (uint32_t k = 0; k < HB_LINES; k++) {
        hb_line("%s", "");
    }
    g_hb_next = 0;
    const u64 from = armGetSystemTick();
    hb_line("start");
    O2N_INFO("watchdog: heartbeat.txt %s, first write %lu us",
             g_hb >= 0 ? "open" : "not opened",
             LU(armTicksToNs(armGetSystemTick() - from) / 1000));
}

/* --- while the game runs --------------------------------------------------- */

/* Every 100 ms this thread sees to it that a background reclaim pass does not
   starve the supervisor, and every 500 ms it sets the fan. With Diagnostics it also writes a heartbeat line
   every 500 ms and watches the supervisor's rounds and the GPU: 5 s without
   progress are reported with both threads' call chains and the GPU's state,
   and 15 s end the game process, so that its GPU channels close and the
   console may get back to the HOME menu without a forced reboot. */
#define LOOK_NS 100000000
#define LOOKS_A_TICK 5u
#define TICK_MS 500u
_Static_assert(TICK_MS == O2N_FAN_TICK_MS, "the fan goes by this tick");
#define STUCK_TICKS 10u /* 5 s */
#define GONE_TICKS 30u  /* 15 s */

const char *volatile g_o2n_step = "start";
const char *volatile g_o2n_reclaim_step = "none";
volatile uint64_t g_boot_rounds;

typedef struct {
    u64 cpu;           /* the supervisor's CPU time at the last look */
    uint32_t starved;  /* looks in a row */
    uint64_t rounds;   /* the supervisor's, at the last tick */
    uint64_t work;     /* rounds, and the steps of the memory passes */
    uint32_t still;    /* ticks in a row without either */
    bool told, probed; /* this stop was reported; the GPU probe ran */
    uint32_t frame;    /* the frame count when it was */
} Watch;

static uint32_t frames(void)
{
    return __atomic_load_n(&g_o2n_gfx.frames, __ATOMIC_RELAXED);
}

/* A background reclaim pass puts the supervisor below the game's threads.
   Where those keep their cores busy it can get no CPU for many seconds while
   the game waits for it, and from there it cannot pause them either. So with
   under 0.2 ms of CPU in each of two looks it gets its priority back, and
   later passes keep it (g_o2n_reclaim_low 2). */
static void feed_supervisor(Watch *w)
{
    const Handle supervisor = envGetMainThreadHandle();
    u64 cpu = 0;
    const bool known =
        R_SUCCEEDED(svcGetInfo(&cpu, InfoType_ThreadTickCount, supervisor, UINT64_MAX));
    const bool ran = !known || cpu - w->cpu >= armNsToTicks(200000);
    w->cpu = cpu;
    if (ran || __atomic_load_n(&g_o2n_reclaim_low, __ATOMIC_ACQUIRE) != 1) {
        w->starved = 0;
        return;
    }
    uint32_t low = 1;
    if (++w->starved < 2 || !__atomic_compare_exchange_n(&g_o2n_reclaim_low, &low, 2, false,
                                                         __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        return;
    }
    const Result rc = svcSetThreadPriority(supervisor, BOOT_SUPERVISOR_PRIORITY);
    O2N_ERR("watchdog: the supervisor got no CPU for %u ms while a memory reclaim had it "
            "below the game's threads: back to priority %d (0x%x), where later passes "
            "leave it",
            w->starved * (LOOK_NS / 1000000), BOOT_SUPERVISOR_PRIORITY, rc);
}

static void heartbeat(const Watch *w)
{
    char gpu[384];
    u64 used = 0, total = 0;
    if (g_hb < 0) {
        return;
    }
    svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
    o2n_nvn_gpu_brief(gpu, sizeof(gpu));
    hb_line("%lu ms: round %lu, at %s, reclaim %s, frame %u, %lu MiB free, gpu %s",
            LU(armTicksToNs(armGetSystemTick()) / 1000000), LU(w->rounds), g_o2n_step,
            g_o2n_reclaim_step, frames(), LU((total > used ? total - used : 0) >> 20), gpu);
}

static void tell_stuck(const Place *at, void *arg)
{
    O2N_ERR("watchdog: %s: pc %s, lr %s, call chain:", (const char *)arg, at->pc, at->lr);
}

static void stuck_thread(const char *who, Handle thread, char *brief, size_t size)
{
    Place at;
    const Result rc = thread_place(thread, &at, tell_stuck, (void *)who);
    if (R_SUCCEEDED(rc)) {
        snprintf(brief, size, "pc %s lr %s", at.pc, at.lr);
    } else {
        snprintf(brief, size, "not readable (0x%x)", rc);
        O2N_ERR("watchdog: %s: %s", who, brief);
    }
}

/* On a thread of its own: a deko3d error there must not stop this one, which
   has the process to end. */
static void gpu_probe(void)
{
    static Thread probe;
    s32 prio = BOOT_SUPERVISOR_PRIORITY;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    Result rc = threadCreate(&probe, o2n_nvn_stall_probe, NULL, NULL, 0x8000, prio, -2);
    if (R_SUCCEEDED(rc)) {
        svcSetThreadCoreMask(probe.handle, -3, 0x7);
        rc = threadStart(&probe);
    }
    if (R_FAILED(rc)) {
        O2N_ERR("watchdog: the GPU probe did not start: 0x%x", rc);
    }
}

static void report_stuck(Watch *w, uint32_t gpu)
{
    char supervisor[112] = "", service[112] = "", channels[96];
    w->told = true;
    w->frame = frames();
    O2N_ERR("watchdog: no supervisor round for %u ms (at: %s; reclaim: %s), no GPU progress "
            "for %u ms",
            w->still * TICK_MS, g_o2n_step, g_o2n_reclaim_step, gpu * TICK_MS);
    hb_line("stuck: no supervisor round for %u ms (at: %s), no GPU progress for "
            "%u ms",
            w->still * TICK_MS, g_o2n_step, gpu * TICK_MS);
    stuck_thread("the supervisor (the launcher's main thread)", envGetMainThreadHandle(),
                 supervisor, sizeof(supervisor));
    const Handle graphics = o2n_gfx_service_handle();
    if (graphics) {
        stuck_thread("the graphics service thread", graphics, service, sizeof(service));
    }
    hb_line("stuck: supervisor %s; graphics service thread %s", supervisor, service);
    o2n_nvn_channel_brief(channels, sizeof(channels));
    /* Here, as this file is still written when the log no longer is. */
    hb_line("stuck: GPU channel errors: %s(1 page fault, 2 method error, 4 timeout; as a "
            "notification 8 idle timeout, 31 MMU fault, 32 PBDMA error)",
            channels);
    o2n_nvn_hang_report();
    o2n_logfile_pump();
    if (gpu >= STUCK_TICKS && !w->probed) {
        w->probed = true;
        gpu_probe();
    }
}

/* A supervisor without a round counts only if no frame was shown since. */
static void end_if_gone(const Watch *w, uint32_t gpu)
{
    const bool gpu_gone = gpu >= GONE_TICKS;
    if (!gpu_gone && (w->still < GONE_TICKS || frames() != w->frame)) {
        return;
    }
    const char *who = gpu_gone ? "the GPU passed no sent list" : "the supervisor ended no round";
    char channels[96];
    o2n_nvn_channel_brief(channels, sizeof(channels));
    hb_line("stuck for 15 s (%s): channels %s; ending the game process", who, channels);
    O2N_ERR("watchdog: %s for 15 s (channels: %s); ending the game process", who, channels);
    o2n_logfile_pump();
    svcSleepThread(1000000000);
    svcExitProcess();
}

static void run_watch_main(void *arg)
{
    const bool diagnostics = g_o2n_gfx.diagnostics;
    Watch w = {.rounds = g_boot_rounds};
    if (diagnostics) {
        hb_open();
    }
    for (uint32_t look = 1;; look++) {
        svcSleepThread(LOOK_NS);
        if (__atomic_load_n(&g_o2n_stop.reason, __ATOMIC_ACQUIRE) != O2N_STOP_NONE) {
            return; /* the supervisor is ending the run */
        }
        feed_supervisor(&w);
        if (look % LOOKS_A_TICK) {
            continue;
        }
        o2n_fan_tick();
        if (!diagnostics) {
            continue;
        }
        const uint64_t rounds = g_boot_rounds;
        /* A long memory pass is one round; its steps show that it goes on. */
        const uint64_t work = rounds + o2n_reclaim_count(O2N_RECLAIM_STEPS);
        w.still = work == w.work ? w.still + 1 : 0;
        w.work = work;
        w.rounds = rounds;
        const uint32_t gpu = o2n_nvn_gpu_stall_ticks();
        heartbeat(&w);
        if (w.still < STUCK_TICKS && gpu < STUCK_TICKS) {
            w.told = false;
        } else if (w.told) {
            end_if_gone(&w, gpu);
        } else {
            report_stuck(&w, gpu);
        }
    }
}

void boot_run_watch_start(void)
{
    static Thread watch;
    /* Above the supervisor, if the title's priority range allows it. */
    int prio = BOOT_SUPERVISOR_PRIORITY - 4;
    Result rc = threadCreate(&watch, run_watch_main, NULL, NULL, 0x4000, prio, -2);
    if (R_FAILED(rc)) {
        prio = BOOT_SUPERVISOR_PRIORITY;
        rc = threadCreate(&watch, run_watch_main, NULL, NULL, 0x4000, prio, -2);
    }
    if (R_FAILED(rc)) {
        O2N_ERR("watchdog: its thread cannot be created: 0x%x", rc);
        return;
    }
    const Result mask = svcSetThreadCoreMask(watch.handle, -3, 0x7);
    threadStart(&watch);
    o2n_gate_note_own_thread("watchdog", watch.handle);
    O2N_INFO("watchdog: started at priority %d, core mask 0x7 (0x%x); %s", prio, mask,
             g_o2n_gfx.diagnostics ? "looks after the supervisor and the GPU, with heartbeat.txt"
                                                : "looks after the supervisor's CPU time and the fan");
}
