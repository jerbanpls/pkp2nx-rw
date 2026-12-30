/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include <stdarg.h>
#include <string.h>
#include <switch.h>

#include "o2n/boot.h"
#include "o2n/commit.h"
#include "o2n/gate.h"
#include "o2n/hook.h"
#include "o2n/log.h"
#include "o2n/modhook.h"
#include "o2n/s2only.h"
#include "o2n/util.h"

extern bool o2n_gate_readable(uint64_t addr, uint64_t size);
extern void o2n_mods_background(void) __attribute__((weak));

__attribute__((weak)) void o2n_mods_install(const O2nModHost *host) {
    (void)host;
}

typedef struct ModHook {
    O2nModHandler fn;
    void *user;
    uint64_t addr;
} ModHook;

static ModHook g_mods[O2N_MOD_HOOK_MAX];
static uint32_t g_nmods;

static struct {
    uint8_t *img;
    uint64_t text;
    uint64_t addr;
    O2nRewriteTarget *t;
    uint32_t failed;
    uint32_t ro_off, ro_size;
} g_boot;

static Thread g_bg;
static volatile bool g_installing;
static char g_cloud_host[64];
static uint16_t g_cloud_time_port = 8080;

static bool host_readable(uint64_t addr, uint64_t size) {
    if (o2n_gate_readable(addr, size)) return true;
    if (!size || addr + size <= addr || !g_o2n_commit.enabled) return false;
    return o2n_commit_inside(&g_o2n_commit, addr) &&
           o2n_commit_inside(&g_o2n_commit, addr + size - 1u);
}

static void background_main(void *arg) {
    (void)arg;
    for (;;) {
        svcSleepThread(1000000000ull);
        o2n_mods_background();
    }
}

uint64_t o2n_mod_reserve_words(void) {
    return (uint64_t)O2N_MOD_HOOK_MAX * O2N_MOD_VENEER_WORDS + 2u;
}

static bool is_b_or_bl(uint32_t insn) {
    return (insn & 0x7C000000u) == 0x14000000u;
}

static bool is_adrp(uint32_t insn) {
    return (insn & 0x9F000000u) == 0x90000000u;
}

static bool adrp_move(uint32_t insn, uint64_t from, uint64_t to, uint32_t *out) {
    int64_t immlo = (int64_t)((insn >> 29) & 3u);
    int64_t immhi = (int64_t)((insn >> 5) & 0x7FFFFu);
    int64_t imm = (immhi << 2) | immlo;
    if (imm & (1LL << 20)) imm -= (1LL << 21);
    uint64_t target_page = (from & ~0xFFFull) + (uint64_t)(imm << 12);
    int64_t delta = (int64_t)(target_page - (to & ~0xFFFull)) >> 12;
    if (delta < -(1LL << 20) || delta >= (1LL << 20)) return false;
    uint32_t u = (uint32_t)delta;
    *out = (insn & 0x9F00001Fu) | ((u & 3u) << 29) | (((u >> 2) & 0x7FFFFu) << 5);
    return true;
}

const char *o2n_mod_unmovable(uint32_t insn) {
    if (is_b_or_bl(insn) || is_adrp(insn)) return NULL;
    return o2n_probe_unmovable(insn);
}

static bool branch26(uint64_t from, uint64_t to, uint32_t op, uint32_t *out) {
    if ((from & 3u) || (to & 3u)) return false;
    int64_t off = (int64_t)(to - from);
    if (off < -(1LL << 27) || off >= (1LL << 27)) return false;
    *out = op | ((uint32_t)(off >> 2) & 0x03FFFFFFu);
    return true;
}

bool o2n_mod_encode(uint64_t at_addr, uint32_t insn, uint64_t veneer_addr,
                    uint32_t index, uint64_t target,
                    uint32_t veneer[O2N_MOD_VENEER_WORDS], uint32_t *at_insn) {
    if ((veneer_addr & 7u) || index > 0xFFFFu || !target || o2n_mod_unmovable(insn))
        return false;

    uint32_t moved = insn;
    if (is_b_or_bl(insn)) {
        int64_t imm = (int64_t)(insn & 0x03FFFFFFu);
        if (imm & (1LL << 25)) imm -= (1LL << 26);
        uint64_t dst = at_addr + (uint64_t)(imm << 2);
        if (!branch26(veneer_addr + 8u * 4u, dst, insn & 0xFC000000u, &moved))
            return false;
    } else if (is_adrp(insn)) {
        if (!adrp_move(insn, at_addr, veneer_addr + 8u * 4u, &moved))
            return false;
    }

    uint32_t back1 = 0, back2 = 0, to = 0;
    if (!branch26(veneer_addr + 9u * 4u, at_addr + 4u, 0x14000000u, &back1)) return false;
    if (!branch26(veneer_addr + 16u * 4u, at_addr + 4u, 0x14000000u, &back2)) return false;
    if (!branch26(at_addr, veneer_addr, 0x14000000u, &to)) return false;

    veneer[0] = 0xA9BE47F0u;                      /* stp x16, x17, [sp, #-32]! */
    veneer[1] = 0xF9000BFEu;                      /* str x30, [sp, #16] */
    veneer[2] = 0x52800011u | (index << 5);       /* movz w17, #index */
    veneer[3] = 0x58000000u | (15u << 5) | 16u;   /* ldr x16, [pc, #60] */
    veneer[4] = 0xD63F0200u;                      /* blr x16 */
    veneer[5] = 0xB5000000u | (5u << 5) | 16u;    /* cbnz x16, +20 */
    veneer[6] = 0xF9400BFEu;                      /* ldr x30, [sp, #16] */
    veneer[7] = 0xA8C247F0u;                      /* ldp x16, x17, [sp], #32 */
    veneer[8] = moved;
    veneer[9] = back1;
    veneer[10] = 0x37080000u | (4u << 5) | 16u;   /* tbnz w16, #1, +16 */
    veneer[11] = 0xF9400BFEu;                     /* ldr x30, [sp, #16] */
    veneer[12] = 0x9100023Fu;                     /* add sp, x17, #0 */
    veneer[13] = 0xD65F03C0u;                     /* ret */
    veneer[14] = 0xF9400BFEu;                     /* ldr x30, [sp, #16] */
    veneer[15] = 0xA8C247F0u;                     /* ldp x16, x17, [sp], #32 */
    veneer[16] = back2;
    veneer[17] = 0x00000000u;
    veneer[18] = (uint32_t)(target & 0xFFFFFFFFull);
    veneer[19] = (uint32_t)(target >> 32);

    *at_insn = to;
    return true;
}

int o2n_mod_dispatch(uint32_t index, O2nModCtx *ctx) {
    if (index >= g_nmods || !g_mods[index].fn) return O2N_MOD_CONTINUE;
    int r = g_mods[index].fn(ctx, g_mods[index].addr, g_mods[index].user);
    return (r == O2N_MOD_RETURN || r == O2N_MOD_SKIP) ? r : O2N_MOD_CONTINUE;
}

static uint64_t read_lifo_buttons(const HidNpadCommonStateAtomicStorage *storage) {
    uint64_t best_seq = 0;
    uint64_t best_btn = 0;
    for (int k = 0; k < 17; k++) {
        uint64_t s1 = __atomic_load_n(&storage[k].sampling_number, __ATOMIC_ACQUIRE);
        if (!s1 || s1 < best_seq) continue;
        uint64_t btn = __atomic_load_n(&storage[k].state.buttons, __ATOMIC_ACQUIRE);
        uint32_t attr = __atomic_load_n(&storage[k].state.attributes, __ATOMIC_ACQUIRE);
        uint64_t s2 = __atomic_load_n(&storage[k].sampling_number, __ATOMIC_ACQUIRE);
        if (s1 != s2) continue;
        best_seq = s1;
        best_btn = (attr & HidNpadAttribute_IsConnected) ? btn : 0ull;
    }
    return best_btn;
}

/* A single Joy-Con has lists of its own. The mods do not get them: whether the
   game takes one at all, and how it turns the buttons of one held sideways, is
   not known. This tells both, from a tester's log. */
static void note_single_joycon(int player, const HidNpadInternalState *st) {
    static uint64_t was[9];
    static uint32_t lines;
    const uint64_t left = read_lifo_buttons(st->joy_left_lifo.storage);
    const uint64_t right = read_lifo_buttons(st->joy_right_lifo.storage);
    const uint64_t down = left | right;
    if (down == __atomic_exchange_n(&was[player], down, __ATOMIC_RELAXED) || !down ||
        __atomic_load_n(&lines, __ATOMIC_RELAXED) >= 16u)
        return;
    __atomic_fetch_add(&lines, 1u, __ATOMIC_RELAXED);
    O2N_INFO("mods: a single Joy-Con, player %d (style 0x%x): left 0x%lx, right 0x%lx is down; the "
             "Save prompt and the crafting search do not answer to it",
             player + 1, st->style_set, (unsigned long)left, (unsigned long)right);
}

static uint64_t host_pad_buttons(void) {
    uint64_t addr = __atomic_load_n(&g_o2n_hid_shmem, __ATOMIC_ACQUIRE);
    if (!addr) return 0ull;
    const HidSharedMemory *shm = (const HidSharedMemory *)(uintptr_t)addr;
    uint64_t mask = 0ull;
    for (int p = 0; p < 9; p++) {
        const HidNpadInternalState *st = &shm->npad.entries[p].internal_state;
        mask |= read_lifo_buttons(st->full_key_lifo.storage);
        mask |= read_lifo_buttons(st->handheld_lifo.storage);
        mask |= read_lifo_buttons(st->joy_dual_lifo.storage);
        note_single_joycon(p, st);
    }
    return mask;
}

static void host_log(const char *fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    o2n_vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    O2N_INFO("mods: %s", buf);
    if (g_installing) o2n_logfile_pump();
}

static uint32_t host_main_word(uint32_t off) {
    if (!g_boot.img || off >= g_boot.text || (off & 3u)) return 0u;
    return o2n_rd32(g_boot.img + off);
}

static bool host_data(uint32_t off, const void *was, const void *now, uint32_t size, const char *name) {
    if (!g_boot.img || off < g_boot.ro_off || size > g_boot.ro_size || off - g_boot.ro_off > g_boot.ro_size - size) {
        O2N_ERR("mods: %s main+0x%x: not in main's read-only data", name, off);
        return false;
    }
    if (memcmp(g_boot.img + off, was, size) != 0) {
        O2N_ERR("mods: %s main+0x%x: other bytes than expected there: left out", name, off);
        return false;
    }
    memcpy(g_boot.img + off, now, size);
    O2N_INFO("mods: %s main+0x%x: %u bytes of data set", name, off, size);
    return true;
}

static bool host_hook(uint32_t off, uint32_t word, O2nModHandler fn, void *user, const char *name) {
    const char *what = name ? name : "hook";
    if (g_nmods >= O2N_MOD_HOOK_MAX) {
        O2N_ERR("mods: %s main+0x%x: more than %u hooks", what, off, O2N_MOD_HOOK_MAX);
        g_boot.failed++;
        return false;
    }
    if (!fn || off >= g_boot.text || (off & 3u)) {
        O2N_ERR("mods: %s main+0x%x: not in main's text", what, off);
        g_boot.failed++;
        return false;
    }
    uint32_t have = o2n_rd32(g_boot.img + off);
    if (have != word) {
        O2N_ERR("mods: %s main+0x%x: the word there is 0x%08x, not 0x%08x (another game version, or another patch there): left out",
                what, off, have, word);
        g_boot.failed++;
        return false;
    }
    const char *why = o2n_mod_unmovable(have);
    if (why) {
        O2N_ERR("mods: %s main+0x%x: the instruction cannot move: %s", what, off, why);
        g_boot.failed++;
        return false;
    }
    O2nRewriteTarget *t = g_boot.t;
    t->patch_used = O2N_ALIGN_UP(t->patch_used, 2u);
    if (t->patch_used + O2N_MOD_VENEER_WORDS > t->patch_cap) {
        O2N_ERR("mods: %s main+0x%x: patch area full", what, off);
        g_boot.failed++;
        return false;
    }
    uint32_t at = 0;
    if (!o2n_mod_encode(g_boot.addr + off, have, t->patch_addr + t->patch_used * 4u,
                        g_nmods, (uint64_t)(uintptr_t)o2n_mod_entry,
                        t->patch + t->patch_used, &at)) {
        O2N_ERR("mods: %s main+0x%x: veneer out of branch range", what, off);
        g_boot.failed++;
        return false;
    }
    t->patch_used += O2N_MOD_VENEER_WORDS;
    g_mods[g_nmods].fn = fn;
    g_mods[g_nmods].user = user;
    g_mods[g_nmods].addr = g_boot.addr + off;
    g_nmods++;
    o2n_wr32(g_boot.img + off, at);
    O2N_INFO("mods: %s main+0x%x: installed", what, off);
    o2n_logfile_pump();
    return true;
}

void o2n_mods_set_cloud(const char *host, uint16_t port) {
    if (host && host[0]) o2n_strlcpy(g_cloud_host, host, sizeof(g_cloud_host));
    else g_cloud_host[0] = '\0';
    g_cloud_time_port = port ? port : 8080;
}

int o2n_mods_boot(uint8_t *img, uint64_t text_size, uint64_t img_addr,
                  uint32_t ro_off, uint32_t ro_size,
                  const uint8_t *build_id, const char *game_dir,
                  O2nRewriteTarget *t) {
    g_boot.img = img;
    g_boot.ro_off = ro_off;
    g_boot.ro_size = ro_size;
    g_boot.text = text_size;
    g_boot.addr = img_addr;
    g_boot.t = t;
    g_boot.failed = 0;

    static O2nModHost host;
    host.main_base = img_addr;
    host.main_text = text_size;
    host.game_dir = game_dir;
    host.main_build_id = build_id;
    host.hook = host_hook;
    host.log = host_log;
    host.readable = host_readable;
    host.pad_buttons = host_pad_buttons;
    host.main_word = host_main_word;
    host.data = host_data;
    host.clock_offset = o2n_s2_clock_offset;
    host.set_clock_offset = o2n_s2_set_clock_offset;
    host.console_time = o2n_s2_console_now;
    host.sdk_symbol = o2n_boot_sdk_symbol;
    host.cloud_host = g_cloud_host;
    host.cloud_time_port = g_cloud_time_port;
    host.set_clock_rate = o2n_s2_set_clock_rate;
    host.clock_rate = o2n_s2_clock_rate;
    host.force_log = o2n_log_force_info;
    host.color_table = o2n_color_table_set;

    O2N_INFO("mods: install begins");
    o2n_logfile_pump();
    g_installing = true;
    o2n_mods_install(&host);
    g_installing = false;
    g_boot.img = NULL;
    O2N_INFO("mods: install ended: %u hook(s) installed, %u left out", g_nmods, g_boot.failed);
    o2n_logfile_pump();
    return (int)g_nmods;
}

void o2n_mods_start(void) {
    if (!o2n_mods_background) return;
    Result rc = threadCreate(&g_bg, background_main, NULL, NULL, 0x4000, 0x2C, -2);
    if (R_SUCCEEDED(rc)) rc = threadStart(&g_bg);
    if (R_FAILED(rc))
        O2N_ERR("mods: background thread not started (0x%x): settings are not saved", rc);
    else
        O2N_INFO("mods: background thread started");
    o2n_logfile_pump();
}
