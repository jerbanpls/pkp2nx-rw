/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* From the game's start on, the launcher's main thread is the supervisor: it
   gives memory back, looks for stalls and writes the log, until the game or
   the runtime stops. Then it writes the report and ends the process. */

#include "boot_priv.h"

#include <stdio.h>
#include <string.h>

#include "o2n/commit.h"
#include "o2n/commit_boot.h"
#include "o2n/diagfile.h"
#include "o2n/gate.h"
#include "o2n/gfx.h"
#include "o2n/ipc.h"
#include "o2n/loader.h"
#include "o2n/nvn_fmt.h"
#include "o2n/reclaim.h"
#include "o2n/romfs_io.h"
#include "o2n/stall.h"
#include "o2n/zram.h"

/* --- the way out ----------------------------------------------------------- */

/* An application leaves through am's ISelfController Exit. After a bare
   svcExitProcess, or pm:shell's TerminateProcess, the system shows "The
   software was closed because an error occurred". */

#define TRIES 40
#define TRY_NS 25000000

/* am then ends the process, so this returns only when that did not happen. */
static Result send_exit(Service *self, const char *via)
{
    O2N_INFO("sending ISelfController Exit (%s)", via);
    o2n_logfile_pump();
    const Result rc = serviceDispatch(self, 0);
    O2N_INFO("ISelfController Exit -> 0x%x; waiting for am to end the process", rc);
    o2n_logfile_pump();
    if (R_SUCCEEDED(rc)) {
        svcSleepThread(5000000000);
        O2N_ERR("am did not end the process within 5 s of Exit");
    }
    return rc;
}

/* With an appletOE session of our own. libnx's appletInitialize would wait for
   a focus message that the game may have taken. */
static Result exit_new_session(void)
{
    Service applet, proxy, self;
    Result rc = 0;
    int tries = 1;
    /* There is one session, free once am has seen the game's closed. */
    while (R_FAILED(rc = smGetService(&applet, "appletOE")) && tries++ < TRIES) {
        svcSleepThread(TRY_NS);
    }
    if (R_FAILED(rc)) {
        O2N_ERR("appletOE: no session (0x%x after %d tries)", rc, tries);
        return rc;
    }
    /* OpenApplicationProxy(u64 0, pid, process); "not ready" is retried, as by
       the SDK. */
    const u64 reserved = 0;
    for (tries = 1;; tries++) {
        rc = serviceDispatchIn(&applet, 0, reserved, .in_send_pid = true, .in_num_handles = 1,
                               .in_handles = {CUR_PROCESS_HANDLE}, .out_num_objects = 1,
                               .out_objects = &proxy);
        if (R_VALUE(rc) != 0x19280 || tries == TRIES) {
            break;
        }
        svcSleepThread(TRY_NS);
    }
    if (R_FAILED(rc)) {
        O2N_ERR("appletOE OpenApplicationProxy: 0x%x (%d tries)", rc, tries);
        return rc;
    }
    rc = serviceDispatch(&proxy, 1, .out_num_objects = 1, .out_objects = &self);
    if (R_FAILED(rc)) {
        O2N_ERR("IApplicationProxy GetSelfController: 0x%x", rc);
        return rc;
    }
    return send_exit(&self, "new appletOE session");
}

/* The game's own ISelfController does it best: it needs no new session, and an
   application gets one sm session, which the game holds. If the game has none
   (am closes a session at an unknown command), its sessions are closed first. */
void NX_NORETURN boot_leave(void)
{
    static uint32_t sessions[512];
    uint32_t handle = 0, object = 0;
    if (o2n_ipc_find_object(O2N_IF_AM_SELF, &handle, &object)) {
        Service self = {.session = handle, .object_id = object};
        char via[64];
        o2n_snprintf(via, sizeof(via), "the game's session 0x%x, object %u", handle, object);
        send_exit(&self, via);
    } else {
        O2N_INFO("the game holds no ISelfController");
    }
    const uint32_t n = o2n_ipc_take_all(sessions, O2N_ARRAY_SIZE(sessions));
    for (uint32_t k = 0; k < n; k++) {
        svcCloseHandle(sessions[k]);
    }
    O2N_INFO("closed %u game sessions; reconnecting to sm to exit through a new am session", n);
    o2n_logfile_pump();
    Result rc = o2n_sm_reopen();
    if (R_SUCCEEDED(rc)) {
        rc = exit_new_session();
    }
    O2N_ERR("exit through am failed (0x%x); exiting directly", rc);
    o2n_logfile_close();
    svcExitProcess();
    __builtin_unreachable();
}

/* --- the status lines, every 5 s -------------------------------------------- */

#define STATUS_NS 5000000000

static void status_romfs(void)
{
    static uint64_t reads0, bytes0, ticks0, hits0, fills0;
    const uint64_t ticks = __atomic_load_n(&g_o2n_romfs.ticks, __ATOMIC_RELAXED);
    const uint64_t longest = __atomic_exchange_n(&g_o2n_romfs.longest, 0, __ATOMIC_RELAXED);
    const uint64_t reads = __atomic_load_n(&g_o2n_romfs.reads, __ATOMIC_RELAXED);
    const uint64_t bytes = __atomic_load_n(&g_o2n_romfs.bytes, __ATOMIC_RELAXED);
    const uint64_t hits = __atomic_load_n(&g_o2n_romfs.window.hits, __ATOMIC_RELAXED);
    const uint64_t fills = __atomic_load_n(&g_o2n_romfs.window.fills, __ATOMIC_RELAXED);
    if (reads != reads0) {
        const uint64_t n = reads - reads0, kib = (bytes - bytes0) >> 10;
        O2N_INFO("romfs: %lu reads, %lu KiB since the last status line (%lu KiB "
                 "each on average) in %lu ms, the longest %lu ms; %u of %u files "
                 "read so far",
                 LU(n), LU(kib), LU(kib / n), LU(armTicksToNs(ticks - ticks0) / 1000000),
                 LU(armTicksToNs(longest) / 1000000),
                 __atomic_load_n(&g_o2n_romfs.files_read, __ATOMIC_RELAXED), g_o2n_romfs.files);
    }
    reads0 = reads;
    bytes0 = bytes;
    ticks0 = ticks;
    if (hits != hits0 || fills != fills0) {
        O2N_INFO("romfs: read ahead: %lu reads served from the window, %lu window "
                 "fills since the last status line (%lu KiB served in all)",
                 LU(hits - hits0), LU(fills - fills0),
                 LU(__atomic_load_n(&g_o2n_romfs.window.hit_bytes, __ATOMIC_RELAXED) >> 10));
    }
    hits0 = hits;
    fills0 = fills;
}

static void status_ipc(void)
{
    static char census0[512];
    static uint64_t sent0;
    char census[sizeof(census0)];
    uint32_t distinct, open, longest;
    uint64_t calls, failed, sent, waited;
    o2n_ipc_stats(&distinct, &calls, &failed);
    O2N_INFO("status: %lu svc calls, %lu ipc calls (%lu failed, %u distinct), %lu "
             "threads created",
             LU(g_o2n_gate_stats.svc_calls), LU(calls), LU(failed), distinct,
             LU(g_o2n_gate_stats.threads_created));
    o2n_ipc_log_busiest();
    o2n_ipc_session_census(census, sizeof(census), &open);
    if (strcmp(census, census0) != 0) {
        o2n_strlcpy(census0, census, sizeof(census0));
        O2N_INFO("status: game sessions: %u open: %s", open, census);
    }
    o2n_ipc_fs_stats(&sent, &waited, &longest);
    if (sent != sent0) {
        sent0 = sent;
        O2N_INFO("status: game fsp-srv: %lu requests on its one session, %lu sent "
                 "while another was in flight (longest of those %u us since the "
                 "last line)",
                 LU(sent), LU(waited), longest);
    }
}

static void status_memory(bool final)
{
    o2n_commit_log_status(final);
    o2n_gate_phys_status(final);
    if (final) {
        o2n_stall_final();
    }
    o2n_reclaim_log_status(final);
    o2n_zram_log_status(final);
    o2n_nvn_mem_status(final);
    o2n_nvn_pkg_status(final, o2n_commit_safe_reads() ? o2n_safe_copy : NULL);
}

static void status(void)
{
    status_ipc();
    status_romfs();
    if (g_boot.cfg->gpu_pool_premap) {
        uint64_t made, used, dropped;
        o2n_nvn_premap_stats(&made, &used, &dropped);
        O2N_INFO("NVN: pool premap: %lu made, %lu used, %lu dropped in all", LU(made), LU(used),
                 LU(dropped));
    }
    status_memory(false);
}

/* --- the rounds -------------------------------------------------------------- */

/* How long to sleep while a game thread waits for memory, but its pass cannot
   run yet (o2n_reclaim_oom_ready). */
#define OOM_SLICE_NS 2000000

static bool stopped(void)
{
    return __atomic_load_n(&g_o2n_stop.reason, __ATOMIC_ACQUIRE) != O2N_STOP_NONE;
}

/* Waits for the main thread's end, if that is still to come, or for ns. */
static void wait_main_thread(Handle *thread, uint64_t ns)
{
    if (*thread == INVALID_HANDLE) {
        if (ns) {
            svcSleepThread((s64)ns);
        }
        return;
    }
    s32 which = -1;
    if (R_SUCCEEDED(svcWaitSynchronization(&which, thread, 1, ns))) {
        O2N_INFO("game main thread exited; other game threads keep running");
        *thread = INVALID_HANDLE;
    }
}

/* memory_wait_wake: a game thread whose map failed for want of memory sets and
   signals oom_want (o2n/commit.h). Sleeping on that instead of on the main
   thread, the supervisor makes the pass for it at once. */
static void wait_for_want(uint64_t ns)
{
    const u64 from = armGetSystemTick();
    while (!stopped()) {
        const uint64_t gone = armTicksToNs(armGetSystemTick() - from);
        if (gone >= ns) {
            return;
        }
        const uint64_t left = ns - gone;
        if (!__atomic_load_n(&g_o2n_commit.oom_want, __ATOMIC_ACQUIRE)) {
            /* Returns at once if it was set since. */
            svcWaitForAddress(&g_o2n_commit.oom_want, ArbitrationType_WaitIfEqual, 0, (s64)left);
        } else if (o2n_reclaim_oom_ready()) {
            return;
        } else {
            svcSleepThread((s64)(left < OOM_SLICE_NS ? left : OOM_SLICE_NS));
        }
    }
}

static void rounds(Handle game_thread)
{
    u64 last = armGetSystemTick();
    /* The reason to stop is polled: an application gets no kernel events (pm's
       limit is 0). The thread that stopped the game waits, so it can. */
    while (!stopped()) {
        const uint64_t wait = o2n_stall_wait_ns();
        if (o2n_commit_oom_wake()) {
            wait_main_thread(&game_thread, 0);
            wait_for_want(wait);
        } else {
            wait_main_thread(&game_thread, wait);
        }
        g_boot_rounds = g_boot_rounds + 1;
        g_o2n_step = "memory reclaim";
        o2n_reclaim_tick();
        g_o2n_step = "frame gap check";
        o2n_stall_gap_tick();
        g_o2n_step = "diagnostic file";
        o2n_diagfile_tick();
        g_o2n_step = "status";
        if (armTicksToNs(armGetSystemTick() - last) >= STATUS_NS) {
            last = armGetSystemTick();
            status();
            g_o2n_step = "stall check";
            o2n_stall_tick();
            boot_vib_flag_keep();
        }
        g_o2n_step = "log write";
        o2n_logfile_pump();
        g_o2n_step = "waiting";
    }
}

/* --- the report -------------------------------------------------------------- */

static const char *stop_name(int reason)
{
    static const char *const k_names[] = {
        "none",       "exit",          "break",         "crash",
        "bad svc",    "returned",      "retry loop",    "unimplemented",
        "out of memory", "GPU driver out of memory"};
    return reason >= 0 && reason < (int)O2N_ARRAY_SIZE(k_names) ? k_names[reason] : "?";
}

static void report_svcs(void)
{
    char line[200];
    size_t len = 0;
    O2N_INFO("svc counts:");
    for (unsigned n = 0; n < 0x100; n++) {
        const uint64_t count = g_o2n_gate_stats.svc_by_num[n];
        if (count) {
            len += (size_t)o2n_snprintf(line + len, sizeof(line) - len, " %02x:%lu", n, LU(count));
        }
        if (len > 150 || (len && n == 0xFF)) {
            O2N_INFO("%s", line);
            len = 0;
        }
    }
}

static void report(void)
{
    const O2nStopInfo *s = &g_o2n_stop;
    const char *why = stop_name(__atomic_load_n(&s->reason, __ATOMIC_ACQUIRE));
    uint32_t distinct, longest;
    uint64_t calls, failed, sent, waited;
    char site[48], lazy[64] = "", times[96], lows[112] = "", summary[400];
    o2n_gate_describe(s->site, site, sizeof(site));
    O2N_INFO("game stopped: %s%s%s (code 0x%lx, 0x%lx, 0x%lx) at %s on thread %lu", why,
             s->what[0] ? ": " : "", s->what, LU(s->code), LU(s->arg0), LU(s->arg1), site,
             LU(s->thread_id));
    report_svcs();
    o2n_ipc_stats(&distinct, &calls, &failed);
    O2N_INFO("ipc: %lu calls, %lu failed, %u distinct commands", LU(calls), LU(failed), distinct);
    o2n_ipc_fs_stats(&sent, &waited, &longest);
    O2N_INFO("ipc: game fsp-srv: %lu requests on its one session, %lu sent while another "
             "was in flight",
             LU(sent), LU(waited));
    status_memory(true);
    o2n_logfile_pump();

    if (g_o2n_gate.lazy) {
        snprintf(lazy, sizeof(lazy), " Lazy memory: %lu MiB mapped.",
                 LU(o2n_commit_bytes(&g_o2n_commit) >> 20));
    }
    if (o2n_nvn_lows_text(times, sizeof(times))) {
        snprintf(lows, sizeof(lows), " Frame times: %s.", times);
    }
    snprintf(summary, sizeof(summary),
             "Game ran and stopped: %s%s%s at %s (code 0x%lx, 0x%lx). %lu SVCs, %lu IPC calls.%s%s",
             why, s->what[0] ? " " : "", s->what, site, LU(s->code), LU(s->arg0),
             LU(g_o2n_gate_stats.svc_calls), LU(calls), lazy, lows);
    o2n_summary_write(summary);
    O2N_INFO("report written");
}

void NX_NORETURN boot_supervise(Handle game_thread)
{
    svcSetThreadPriority(CUR_THREAD_HANDLE, BOOT_SUPERVISOR_PRIORITY);
    o2n_gate_note_own_thread("supervisor", envGetMainThreadHandle());
    boot_run_watch_start();
    /* Above the supervisor: it must not wait for a pass or a stall report. */
    o2n_stall_relief_start(BOOT_SUPERVISOR_PRIORITY - 2);
    rounds(game_thread);
    svcSleepThread(50000000); /* the stopping thread's last log lines */
    o2n_diagfile_finish(3000000000);
    report();
    boot_leave();
}
