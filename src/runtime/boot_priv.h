/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Shared by the boot_*.c units, which start the game and watch it run:
     boot.c        the steps in order: load, map, enter, and undo on a failure
     boot_load.c   the game's files and modules, into the heap
     boot_check.c  the profile's faulty lines
     boot_code.c   the game's code: rewrites, hooks, patches
     boot_apply.c  the settings and the profile, handed to the runtime's parts
     boot_log.c    what the log says about the build, the console, memory
     boot_run.c    the supervisor's rounds, the final report, the exit
     boot_watch.c  the watchdogs
   All of it runs on the launcher's threads. */
#pragma once

#include <switch.h>

#include "o2n/boot.h"
#include "o2n/config.h"
#include "o2n/layout.h"
#include "o2n/log.h"
#include "o2n/npdm.h"
#include "o2n/rewrite.h"
#include "o2n/util.h"

#define LU(x) ((unsigned long)(x))
#define BOOT_SUPERVISOR_PRIORITY 24

typedef struct {
    const O2nConfig *cfg;
    const O2nGameInfo *gi;
    const char *game;               /* the folder's name */
    char dir[O2N_PATH_MAX + 32];    /* games/<folder> */
    char *err;                      /* the caller's: why the boot failed */
    size_t errsz;

    O2nDump dump;
    O2nNpdm npdm;
    O2nArenaLayout lay;
    O2nRewriteOptions opt;
    Handle self;                    /* the process */
    uint64_t src, dst;              /* the modules in the heap, and mapped as code */
    uint64_t extra;                 /* heap bytes taken for them, the stack, recording */
    uint64_t stack_src, stack_dst, stack_size;
    uint64_t record;                /* the video recording buffer; 0: none */
    uint64_t cave;                  /* the profile's code cave; 0: none */
    uint32_t cave_bytes;
    int movie_hooks, vdec_hooks;    /* installed */
    bool heap, code_mapped, stack_mapped; /* what cleanup has to undo */

    /* The probe veneers: game.ini's probes, then its present gate, scene GPU
       time hook and frame steps hook in these slots (O2N_PROBE_SLOTS: none). */
    O2nPatch probes[O2N_PROBE_SLOTS];
    uint32_t probe_n, gate_slot, load_slot, steps_slot;
    /* Patches for modules that the game loads as it runs (ldr:ro). */
    const O2nPatch *nro_patches;
    uint32_t nro_patch_n;
} Boot;

extern Boot g_boot;

/* Sets the reason and logs it. Always false. */
bool boot_fail(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* A module's image while it is still in the heap. */
static inline uint8_t *boot_image(const O2nModuleLayout *ml)
{
    return (uint8_t *)(uintptr_t)(g_boot.src + ml->offset);
}

/* A module's (or the cave's) text once mapped and its size, for the patches. */
uint64_t boot_text(void *ctx, const char *name, uint32_t *size);

/* boot.c. The summary while the game runs. */
void boot_summary_entered(void);

/* boot_load.c. The two steps, in this order: what the folder has, then the
   modules in the heap. False: boot_fail was called. */
bool boot_find_game(void);
/* The build of the game's main module, before any of that; nothing is logged. */
bool boot_main_id(const char *game_dir, uint8_t id[32]);
bool boot_load_modules(void);
/* A whole file, or its first `limit` bytes (0: all), from malloc. *len is the
   file's size. NULL: not readable. */
uint8_t *boot_read_file(const char *path, size_t *len, size_t limit);

/* boot_check.c */
bool boot_check_profile(void);
void boot_log_options(void);

/* boot_code.c. Room the hooks and the cave need in the patch area; false: the
   profile's cave is too big. */
bool boot_patch_words(uint64_t *words);
bool boot_make_code(void);
/* The SDK's vibration mode flag, set again if the game cleared it. */
void boot_vib_flag_keep(void);

/* boot_apply.c */
void boot_apply_network(void);
void boot_apply_ipc(void);
void boot_apply_profile(void);
void boot_apply_gate(void);
void boot_apply_display(void);
void boot_handheld_clocks(void);

/* boot_log.c */
void boot_log_header(void);
void boot_log_memory(const char *when);
void boot_log_limits(const char *when);
void boot_log_heap(uint64_t reserve);

/* boot_run.c */
void NX_NORETURN boot_supervise(Handle game_thread);
void NX_NORETURN boot_leave(void);

/* boot_watch.c */
extern volatile uint64_t g_boot_rounds; /* the supervisor's */
void boot_watch_start(void);
void boot_watch_step(const char *what);
void boot_watch_stop(void);
void boot_run_watch_start(void);
