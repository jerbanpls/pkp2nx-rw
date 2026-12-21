/* Mod hooks: C code a separately built mod folder (make app MODS=<dir>)
 * runs at text offsets of the game's main, with the game's registers in a
 * context it may read and change. Generic: no game values here; the mod
 * folder names its offsets and checks the words.
 *
 * A hook moves the instruction at its offset into a veneer:
 *
 *   stp  x16, x17, [sp, #-32]!
 *   str  x30, [sp, #16]
 *   movz w17, #index
 *   ldr  x16, target          o2n_mod_entry (modhook_asm.s)
 *   blr  x16                  saves every register, calls the handler,
 *                             writes the context back; x16 = its verdict
 *   cbnz x16, 1f
 *   ldr  x30, [sp, #16]
 *   ldp  x16, x17, [sp], #32
 *   <the instruction>         (b, bl and adrp are re-encoded for its new place)
 *   b    <its address + 4>
 * 1:tbnz w16, #1, 2f
 *   ldr  x30, [sp, #16]       O2N_MOD_RETURN: return to the context's x30
 *   add  sp, x17, #0          with the context's sp (x17 = ctx sp)
 *   ret
 * 2:ldr  x30, [sp, #16]       O2N_MOD_SKIP: the instruction is skipped
 *   ldp  x16, x17, [sp], #32
 *   b    <its address + 4>
 *   udf
 *   .quad target
 *
 * During o2n_mods_install main is still being loaded: read its code with
 * host->main_word, never at main_base (that address is mapped later).
 *
 * Handlers run on the game's threads: no newlib or libnx calls (the log is
 * fine); floats are fine (every vector register is saved). */
#ifndef O2N_MODHOOK_H
#define O2N_MODHOOK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/rewrite.h"

#ifdef __cplusplus
extern "C" {

#endif

#define O2N_MOD_HOOK_MAX 96
#define O2N_MOD_VENEER_WORDS 20

/* What a handler returns. */
enum {
    O2N_MOD_CONTINUE = 0, /* run the moved instruction and go on */
    O2N_MOD_RETURN = 1,   /* return to ctx->x[30] with ctx->x[31] as sp (at a
                             function's first instruction: x0 / v0 are the result) */
    O2N_MOD_SKIP = 2,     /* do not run the moved instruction; go on after it */
};

typedef union O2nModV128 {
    uint64_t d[2];
    uint32_t w[4];
    float f[4];
    double df[2];
} O2nModV128;

/* The game's registers. Every field is written back when the handler
 * returns (x16 / x17 too; sp only on O2N_MOD_RETURN). */
typedef struct O2nModCtx {
    uint64_t x[32]; /* x0..x30, x[31] = sp */
    uint64_t nzcv;
    uint64_t pad;
    O2nModV128 v[32];
} O2nModCtx;

typedef int (*O2nModHandler)(O2nModCtx *ctx, uint64_t addr, void *user);

/* What the runtime gives the mod folder's o2n_mods_install, at boot, on the
 * launcher thread (newlib is fine there; hooks are installed at once). */
typedef struct O2nModHost {
    uint64_t main_base;  /* runtime address of the game's main */
    uint64_t main_text;  /* size of main's text */
    const char *game_dir; /* the game's folder on the card, e.g. sdmc:/switch/pkp2nx/games/pokopia */
    const uint8_t *main_build_id; /* 32 bytes (the module id) */
    /* Installs a hook at main+off when the word there is `word`. Returns
       false (and logs why) otherwise. */
    bool (*hook)(uint32_t off, uint32_t word, O2nModHandler fn, void *user, const char *name);
    void (*log)(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
    /* True when [addr, addr + size) is mapped and readable (any thread). */
    bool (*readable)(uint64_t addr, uint64_t size);
    /* The buttons held now on every connected controller together (players 1
       to 8 and handheld), libnx HidNpadButton bits; 0 when none or when the
       game has not mapped its HID shared memory yet. Any thread. */
    uint64_t (*pad_buttons)(void);
    /* The instruction word at main+off as main is now (with every patch so
       far), 0 outside main's text. Only during o2n_mods_install: main is not
       mapped at main_base yet then, so main_base + off must not be read. */
    uint32_t (*main_word)(uint32_t off);
    /* The game clock offset in seconds, added to the console's time for the
       game's user and network clocks (0: the console's own time). Any thread;
       every change is logged. */
    int64_t (*clock_offset)(void);
    void (*set_clock_offset)(int64_t seconds);
    /* The console's own time (posix seconds), 0 if not known yet. */
    int64_t (*console_time)(void);
    /* The runtime address of one of the game's SDK functions by its mangled name (e.g. "_ZN2nn6socket4CloseEi"), 0 if
       the game has none. Function symbols only. Any thread, after the mods are installed. */
    uint64_t (*sdk_symbol)(const char *name);
    /* Optional self-hosted Cloud Islands time host/port from settings.ini (empty string = off). */
    const char *cloud_host;
    uint16_t cloud_time_port;
    /* Longer days: the game clock's speed in percent of a
       normal day's length (100: normal; 200: the day lasts twice as long). The
       change starts from the game's time now, so the game's time never jumps
       and never goes back; going back to 100 keeps the time reached (as the
       offset). set_clock_rate is false when the live clock is off. Any thread;
       every change is logged. */
    bool (*set_clock_rate)(uint32_t percent);
    uint32_t (*clock_rate)(void);
    /* Raises this run's log to Normal (O2N_LOG_INFO) when it is lower,
       opening last.log if Log detail was Off; never lowers it and never
       changes settings.ini. `why` goes into the log. False when the log
       writer was busy: call again later. Not on game threads. */
    bool (*force_log)(const char *why);
} O2nModHost;

/* boot.c: backs O2nModHost.sdk_symbol. */
uint64_t o2n_boot_sdk_symbol(const char *name);

/* Defined weak (does nothing) in the runtime; a mod folder defines it. */
void o2n_mods_install(const O2nModHost *host);
/* Defined weak (absent) in the runtime; when a mod folder defines it, a
 * low-priority runtime thread calls it about once a second while the game
 * runs: the place for file writes (settings), which game threads must not do. */
void o2n_mods_background(void);
/* Defined weak (absent) in the runtime; a mod folder may define it. Called at
 * boot before the log opens (launcher thread, newlib is fine; the mod is not
 * installed yet, so no host calls): true when this run must log at Normal
 * whatever Log detail says (Pokopia: the Testing features switch in
 * mods.ini). game_dir is as O2nModHost.game_dir. */
bool o2n_mods_want_log(const char *game_dir);

/* Runtime side. */
uint64_t o2n_mod_reserve_words(void);
const char *o2n_mod_unmovable(uint32_t insn);
bool o2n_mod_encode(uint64_t at_addr, uint32_t insn, uint64_t veneer_addr, uint32_t index,
                    uint64_t target, uint32_t veneer[O2N_MOD_VENEER_WORDS], uint32_t *at_insn);
/* Installs every hook the mod folder asks for (boot.c, after the probes). */
void o2n_mods_set_cloud(const char *host, uint16_t port);
int o2n_mods_boot(uint8_t *img, uint64_t text_size, uint64_t img_addr, const uint8_t *build_id,
                  const char *game_dir, O2nRewriteTarget *t);
/* Starts the background thread (o2n_mods_background); boot.c, after
   virtmemLock is released. */
void o2n_mods_start(void);
/* modhook_asm.s */
void o2n_mod_entry(void);
int o2n_mod_dispatch(uint32_t index, O2nModCtx *ctx);

#ifdef __cplusplus
}
#endif

#endif
