/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include "boot_priv.h"

#include <stdio.h>

#include "o2n/gate.h"
#include "o2n/loader.h"
#include "o2n/sdroot.h"
#include "o2n/version.h"

/* The log names the runtime by its linker build ID, not by a commit: a commit
   that leaves its code alone then leaves its bytes alone, and the desktop app
   asks for no title rebuild. app/Makefile records each ID with its commit.
   switch.ld puts the note last in rodata, before the page-aligned
   __relro_start (scripts/check-build-id.py looks the same way). Hidden, or the
   compiler takes its address from a table that may not be filled in yet. */
extern const uint8_t __relro_start[] __attribute__((visibility("hidden")));

static void build_id(char hex[17])
{
    enum { NOTE = 16 + 20 }; /* name 4, ID 20, type 3, "GNU", the ID */
    uintptr_t at = (uintptr_t)__relro_start - NOTE;
    for (uint32_t k = 0; k <= 0x1000 / 4; k++, at -= 4) {
        const u32 *w = (const u32 *)at;
        if (w[0] == 4 && w[1] == 20 && w[2] == 3 && w[3] == 0x00554E47u) {
            const u8 *id = (const u8 *)&w[4];
            for (int i = 0; i < 8; i++) {
                o2n_snprintf(hex + 2 * i, 3, "%02x", id[i]);
            }
            return;
        }
    }
    o2n_strlcpy(hex, "unknown", 17);
}

static const char *on_off(bool on)
{
    return on ? "on" : "off";
}

static void log_settings(const O2nConfig *cfg)
{
    O2N_INFO_LONG("settings: log_level %s, svc_trace %s, ipc_trace %s, boot_stop %s, "
                  "retry_stop %u, overlay %s, video_capture %s, render %ux%u, upscaling %s, "
                  "dynamic %s, dynamic_floor %ux%u, texture_size %u, docked_output %u, fps_limit %u, "
                  "fourth_core %s, fan %s, loading_screen %s, diagnostics %s, draw_timing %s, "
                  "draw_dump_sticks %s",
                  o2n_setting_word(O2N_WORDS_LOG_LEVEL, cfg->log_level),
                  o2n_setting_word(O2N_WORDS_TRACE, cfg->svc_trace),
                  o2n_setting_word(O2N_WORDS_TRACE, cfg->ipc_trace),
                  o2n_setting_word(O2N_WORDS_BOOT_STOP, cfg->boot_stop), cfg->retry_stop,
                  on_off(cfg->overlay), on_off(cfg->video_capture), cfg->render.w, cfg->render.h,
                  cfg->upscaling[0] ? cfg->upscaling : "none", on_off(cfg->dynamic), cfg->floor.w,
                  cfg->floor.h, cfg->texture_size, cfg->docked_output, cfg->fps_limit,
                  o2n_setting_word(O2N_WORDS_FOURTH_CORE,
                                   (int)cfg->fourth_core),
                  o2n_setting_word(O2N_WORDS_FAN, (int)cfg->fan),
                  o2n_setting_word(O2N_WORDS_LOADING, cfg->loading_screen < O2N_LOADING_CHOICES
                                                          ? (int)cfg->loading_screen : 0),
                  on_off(cfg->diagnostics),
                  on_off(cfg->draw_timing), on_off(cfg->draw_dump_sticks));
}

void boot_log_header(void)
{
    char build[17], attempt[17];
    const u32 hos = hosversionGet();
    build_id(build);
    snprintf(attempt, sizeof(attempt), "%016lx", LU(armGetSystemTick()));
    o2n_summary_attempt(build, attempt);
    o2n_version_note(O2N_VERSION, build);
    O2N_INFO("PKP2NX %s runtime, based on Ounce2NX (build %s) attempt %s", O2N_VERSION, build,
             attempt);
    O2N_INFO("firmware %u.%u.%u%s, game folder %s", HOSVER_MAJOR(hos), HOSVER_MINOR(hos),
             HOSVER_MICRO(hos), hosversionIsAtmosphere() ? " (Atmosphere)" : "", g_boot.game);
    if (hosversionBefore(20, 0, 0)) {
        char note[160];
        snprintf(note, sizeof(note),
                 "This console has firmware %u.%u.%u. The game may not start on firmware older "
                 "than 20.0.0. If the screen stays black, update the console.",
                 HOSVER_MAJOR(hos), HOSVER_MINOR(hos), HOSVER_MICRO(hos));
        o2n_summary_note(note);
        O2N_ERR("%s", note);
    }
    const int moved = o2n_sd_move_result();
    if (moved > 0) {
        O2N_INFO("moved the folder %s to %s", O2N_SD_ROOT_OLD, O2N_SD_ROOT_NEW);
    } else if (moved < 0) {
        O2N_ERR("could not move the folder %s to %s; it stays in use", O2N_SD_ROOT_OLD,
                O2N_SD_ROOT_NEW);
    }
    O2N_INFO("PKP2NX folder %s", O2N_SD_ROOT);
    log_settings(g_boot.cfg);
    O2N_INFO("launcher image o2n at 0x%lx..0x%lx, heap base 0x%lx", LU(g_o2n_self.start),
             LU(g_o2n_self.end), LU(o2n_heap_at(0)));
    boot_log_memory("at start");
    boot_log_limits("at start");
}

static u64 info(InfoType what)
{
    u64 value = 0;
    svcGetInfo(&value, what, CUR_PROCESS_HANDLE, 0);
    return value;
}

void boot_log_memory(const char *when)
{
    const u64 total = info(InfoType_TotalMemorySize), used = info(InfoType_UsedMemorySize);
    O2N_INFO("memory %s: total %lu MiB, used %lu MiB, free %lu MiB", when, LU(total >> 20),
             LU(used >> 20), LU((total - used) >> 20));
}

/* The application group's limits, which the launcher and the game share: pm
   gives it 96 threads, 0 events, 32 transfer memories, 1 session. */
void boot_log_limits(const char *when)
{
    static const struct {
        LimitableResource what;
        const char *name;
    } k_limits[] = {{LimitableResource_Threads, "threads"},
                    {LimitableResource_Events, "events"},
                    {LimitableResource_TransferMemories, "tmem"},
                    {LimitableResource_Sessions, "sessions"}};
    u64 group = 0;
    if (R_FAILED(svcGetInfo(&group, InfoType_ResourceLimit, INVALID_HANDLE, 0)) || !group) {
        O2N_INFO("limits %s: not readable", when);
        return;
    }
    char line[160];
    size_t at = 0;
    for (size_t k = 0; k < O2N_ARRAY_SIZE(k_limits); k++) {
        s64 used = -1, max = -1;
        svcGetResourceLimitCurrentValue(&used, (Handle)group, k_limits[k].what);
        svcGetResourceLimitLimitValue(&max, (Handle)group, k_limits[k].what);
        at += (size_t)snprintf(line + at, sizeof(line) - at, " %s %ld/%ld", k_limits[k].name,
                               (long)used, (long)max);
    }
    svcCloseHandle((Handle)group);
    O2N_INFO("limits %s, used/most:%s", when, line);
}

/* Where the heap is by every source, right before the game runs. */
void boot_log_heap(uint64_t reserve)
{
    const uint64_t base = o2n_heap_at(0), region = info(InfoType_HeapRegionAddress);
    const struct {
        const char *name;
        uint64_t addr;
    } spots[] = {{"region start", region},
                 {"launcher base", base},
                 {"arena source", g_boot.src},
                 {"stack source", g_boot.stack_src},
                 {"reserve end-1", base + reserve - 1},
                 {"reserve end", base + reserve}};
    O2N_INFO("heap: launcher base 0x%lx, kernel region 0x%lx+0x%lx, reserve 0x%lx", LU(base),
             LU(region), LU(info(InfoType_HeapRegionSize)), LU(reserve));
    for (size_t k = 0; k < O2N_ARRAY_SIZE(spots); k++) {
        MemoryInfo mi = {0};
        u32 page;
        const Result rc = svcQueryMemory(&mi, &page, spots[k].addr);
        O2N_INFO("  %-14s 0x%lx: block 0x%lx+0x%lx type 0x%x perm %x attr %x (0x%x)",
                 spots[k].name, LU(spots[k].addr), LU(mi.addr), LU(mi.size), mi.type, mi.perm,
                 mi.attr, rc);
    }
}
