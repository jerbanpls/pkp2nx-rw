/* Mod hooks (o2n/modhook.h): the veneers, the table the entry dispatches
 * through and the boot step that lets a mod folder install its hooks. */
#include <stdarg.h>

#include <switch.h>
#include <string.h>

#include "o2n/boot.h"
#include "o2n/commit.h"
#include "o2n/gate.h"
#include "o2n/hook.h"
#include "o2n/log.h"
#include "o2n/modhook.h"
#include "o2n/s2only.h"
#include "o2n/util.h"

bool o2n_gate_readable(uint64_t addr, uint64_t size); /* crash.c */

/* Mods' readable check: mapped now, or wholly inside the lazy heap, whose
   unmapped chunks (never touched yet, or given back by a reclaim or RAM
   compression) the exception entry maps on the first access from any code
   on any thread (commit_asm.s). Without the second case a mod refused game
   data the game had not touched lately (item names, 2026-12-16). */
static bool host_readable(uint64_t addr, uint64_t size)
{
    if (o2n_gate_readable(addr, size)) {
        return true;
    }
    return size && addr + size > addr && g_o2n_commit.enabled &&
           o2n_commit_inside(&g_o2n_commit, addr) &&
           o2n_commit_inside(&g_o2n_commit, addr + size - 1);
}

typedef struct ModHook {
    O2nModHandler fn;
    void *user;
    uint64_t addr;
} ModHook;

static ModHook g_mods[O2N_MOD_HOOK_MAX];
static uint32_t g_nmods;

/* Boot context for the host's hook(). */
static struct {
    uint8_t *img;
    uint64_t text, addr;
    O2nRewriteTarget *t;
    uint32_t failed;
} g_boot;

__attribute__((weak)) void o2n_mods_install(const O2nModHost *host)
{
    (void)host;
}

extern void o2n_mods_background(void) __attribute__((weak));

static Thread g_bg;

static void background_main(void *arg)
{
    (void)arg;
    for (;;) {
        svcSleepThread(1000000000ull);
        o2n_mods_background();
    }
}

uint64_t o2n_mod_reserve_words(void)
{
    return (uint64_t)O2N_MOD_HOOK_MAX * O2N_MOD_VENEER_WORDS + 2;
}

static bool is_b_or_bl(uint32_t insn)
{
    return (insn & 0x7C000000u) == 0x14000000u;
}

static bool is_adrp(uint32_t insn)
{
    return (insn & 0x9F000000u) == 0x90000000u;
}

/* adrp at `from` re-encoded at `to` for the same page; false when out of range. */
static bool adrp_move(uint32_t insn, uint64_t from, uint64_t to, uint32_t *out)
{
    int64_t imm = (int64_t)((((insn >> 5) & 0x7FFFFu) << 2) | ((insn >> 29) & 3u));
    imm = (imm << 43) >> 43; /* 21-bit signed */
    uint64_t page = (from & ~0xFFFull) + (uint64_t)(imm << 12);
    int64_t delta = (int64_t)(page - (to & ~0xFFFull)) >> 12;
    if (delta < -(1LL << 20) || delta >= (1LL << 20)) {
        return false;
    }
    uint32_t v = (uint32_t)delta & 0x1FFFFFu;
    *out = (insn & 0x9F00001Fu) | ((v & 3u) << 29) | ((v >> 2) << 5);
    return true;
}

const char *o2n_mod_unmovable(uint32_t insn)
{
    if (is_b_or_bl(insn) || is_adrp(insn)) {
        return NULL; /* re-encoded for the veneer */
    }
    return o2n_probe_unmovable(insn);
}

static bool branch26(uint64_t from, uint64_t to, uint32_t op, uint32_t *out)
{
    int64_t off = (int64_t)(to - from);
    if ((from & 3) || (to & 3) || off < -(1LL << 27) || off >= (1LL << 27)) {
        return false;
    }
    *out = op | ((uint32_t)(off >> 2) & 0x03FFFFFFu);
    return true;
}

bool o2n_mod_encode(uint64_t at_addr, uint32_t insn, uint64_t veneer_addr, uint32_t index,
                    uint64_t target, uint32_t veneer[O2N_MOD_VENEER_WORDS], uint32_t *at_insn)
{
    if ((veneer_addr & 7) || index > 0xFFFF || !target || o2n_mod_unmovable(insn)) {
        return false;
    }
    uint32_t moved = insn, back1, back2, to;
    if (is_b_or_bl(insn)) {
        int64_t imm = (int64_t)(int32_t)((insn & 0x03FFFFFFu) << 6) >> 4; /* sign-extended, x4 */
        if (!branch26(veneer_addr + 8 * 4, at_addr + (uint64_t)imm, insn & 0xFC000000u, &moved)) {
            return false;
        }
    }
    if (is_adrp(insn) && !adrp_move(insn, at_addr, veneer_addr + 8 * 4, &moved)) {
        return false;
    }
    if (!branch26(veneer_addr + 9 * 4, at_addr + 4, 0x14000000u, &back1) ||
        !branch26(veneer_addr + 16 * 4, at_addr + 4, 0x14000000u, &back2) ||
        !branch26(at_addr, veneer_addr, 0x14000000u, &to)) {
        return false;
    }
    veneer[0] = 0xA9BE47F0u;                  /* stp x16, x17, [sp, #-32]! */
    veneer[1] = 0xF9000BFEu;                  /* str x30, [sp, #16] */
    veneer[2] = 0x52800011u | (index << 5);   /* movz w17, #index */
    veneer[3] = 0x58000000u | (15u << 5) | 16; /* ldr x16, word 18 */
    veneer[4] = 0xD63F0200u;                  /* blr x16 */
    veneer[5] = 0xB5000000u | (5u << 5) | 16; /* cbnz x16, word 10 */
    veneer[6] = 0xF9400BFEu;                  /* ldr x30, [sp, #16] */
    veneer[7] = 0xA8C247F0u;                  /* ldp x16, x17, [sp], #32 */
    veneer[8] = moved;
    veneer[9] = back1;
    veneer[10] = 0x37080000u | (4u << 5) | 16; /* tbnz w16, #1, word 14 */
    veneer[11] = 0xF9400BFEu;                 /* ldr x30, [sp, #16] */
    veneer[12] = 0x9100023Fu;                 /* add sp, x17, #0 */
    veneer[13] = 0xD65F03C0u;                 /* ret */
    veneer[14] = 0xF9400BFEu;                 /* ldr x30, [sp, #16] */
    veneer[15] = 0xA8C247F0u;                 /* ldp x16, x17, [sp], #32 */
    veneer[16] = back2;
    veneer[17] = 0x00000000u; /* udf (pads the literal to 8 bytes) */
    veneer[18] = (uint32_t)target;
    veneer[19] = (uint32_t)(target >> 32);
    *at_insn = to;
    return true;
}

int o2n_mod_dispatch(uint32_t index, O2nModCtx *ctx)
{
    if (index >= g_nmods || !g_mods[index].fn) {
        return O2N_MOD_CONTINUE;
    }
    int r = g_mods[index].fn(ctx, g_mods[index].addr, g_mods[index].user);
    return r == O2N_MOD_RETURN || r == O2N_MOD_SKIP ? r : O2N_MOD_CONTINUE;
}

/* The newest consistent entry of each npad lifo (libnx HidSharedMemory
   layout, as nvn_dk.c's stick check reads it), connected pads only. */
static uint64_t host_pad_buttons(void)
{
    uint64_t a = __atomic_load_n(&g_o2n_hid_shmem, __ATOMIC_ACQUIRE);
    if (!a) {
        return 0;
    }
    const HidSharedMemory *m = (const HidSharedMemory *)(uintptr_t)a;
    uint64_t all = 0;
    for (uint32_t p = 0; p <= 8; p++) {
        const HidNpadInternalState *s = &m->npad.entries[p].internal_state;
        const HidNpadCommonLifo *l[3] = {&s->full_key_lifo, &s->handheld_lifo, &s->joy_dual_lifo};
        for (uint32_t i = 0; i < 3; i++) {
            const HidNpadCommonStateAtomicStorage *best = NULL;
            uint64_t best_n = 0;
            for (uint32_t k = 0; k < 17; k++) {
                const HidNpadCommonStateAtomicStorage *e = &l[i]->storage[k];
                uint64_t sn = __atomic_load_n(&e->sampling_number, __ATOMIC_ACQUIRE);
                if (sn && sn >= best_n) {
                    best = e;
                    best_n = sn;
                }
            }
            if (!best) {
                continue;
            }
            uint64_t buttons = __atomic_load_n(&best->state.buttons, __ATOMIC_ACQUIRE);
            uint32_t attr = __atomic_load_n(&best->state.attributes, __ATOMIC_ACQUIRE);
            if (__atomic_load_n(&best->sampling_number, __ATOMIC_ACQUIRE) != best_n) {
                continue; /* written again while read */
            }
            if (attr & HidNpadAttribute_IsConnected) {
                all |= buttons;
            }
        }
    }
    return all;
}

/* Set while o2n_mods_install runs on the launcher thread: lines are written
   to the card at once then, so a stop there leaves its last line. */
static volatile bool g_installing;

static void host_log(const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    o2n_vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    O2N_INFO("mods: %s", buf);
    if (g_installing) {
        o2n_logfile_pump();
    }
}

static uint32_t host_main_word(uint32_t off)
{
    if (!g_boot.img || off >= g_boot.text || (off & 3)) {
        return 0;
    }
    return o2n_rd32(g_boot.img + off);
}

static bool host_hook(uint32_t off, uint32_t word, O2nModHandler fn, void *user, const char *name)
{
    const char *what = name ? name : "hook";
    if (g_nmods >= O2N_MOD_HOOK_MAX) {
        O2N_ERR("mods: %s main+0x%x: more than %u hooks", what, off, O2N_MOD_HOOK_MAX);
        g_boot.failed++;
        return false;
    }
    if (!fn || off >= g_boot.text || (off & 3)) {
        O2N_ERR("mods: %s main+0x%x: not in main's text", what, off);
        g_boot.failed++;
        return false;
    }
    uint32_t have = o2n_rd32(g_boot.img + off);
    if (have != word) {
        O2N_ERR("mods: %s main+0x%x: the word there is 0x%08x, not 0x%08x (another game "
                "version, or another patch there): left out",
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
    t->patch_used = O2N_ALIGN_UP(t->patch_used, 2);
    if (t->patch_used + O2N_MOD_VENEER_WORDS > t->patch_cap) {
        O2N_ERR("mods: %s main+0x%x: patch area full", what, off);
        g_boot.failed++;
        return false;
    }
    uint64_t veneer_addr = t->patch_addr + t->patch_used * 4;
    uint32_t at;
    if (!o2n_mod_encode(g_boot.addr + off, have, veneer_addr, g_nmods,
                        (uint64_t)(uintptr_t)o2n_mod_entry, t->patch + t->patch_used, &at)) {
        O2N_ERR("mods: %s main+0x%x: veneer out of branch range", what, off);
        g_boot.failed++;
        return false;
    }
    t->patch_used += O2N_MOD_VENEER_WORDS;
    g_mods[g_nmods] = (ModHook){.fn = fn, .user = user, .addr = g_boot.addr + off};
    g_nmods++;
    o2n_wr32(g_boot.img + off, at);
    O2N_INFO("mods: %s main+0x%x: installed", what, off);
    o2n_logfile_pump();
    return true;
}

static char g_cloud_host[64];
static uint16_t g_cloud_time_port = 8080;

void o2n_mods_set_cloud(const char *host, uint16_t port)
{
    if (host && host[0]) {
        size_t n = strlen(host);
        if (n >= sizeof(g_cloud_host)) {
            n = sizeof(g_cloud_host) - 1;
        }
        memcpy(g_cloud_host, host, n);
        g_cloud_host[n] = 0;
    } else {
        g_cloud_host[0] = 0;
    }
    g_cloud_time_port = port ? port : 8080;
}

int o2n_mods_boot(uint8_t *img, uint64_t text_size, uint64_t img_addr, const uint8_t *build_id,
                  const char *game_dir, O2nRewriteTarget *t)
{
    g_boot.img = img;
    g_boot.text = text_size;
    g_boot.addr = img_addr;
    g_boot.t = t;
    g_boot.failed = 0;
    /* Static: the mod folder keeps the pointer and calls through it on game
       threads for as long as the game runs. */
    static O2nModHost host;
    host = (O2nModHost){
        .main_base = img_addr,
        .main_text = text_size,
        .game_dir = game_dir,
        .main_build_id = build_id,
        .hook = host_hook,
        .log = host_log,
        .readable = host_readable,
        .pad_buttons = host_pad_buttons,
        .main_word = host_main_word,
        .clock_offset = o2n_s2_clock_offset,
        .set_clock_offset = o2n_s2_set_clock_offset,
        .console_time = o2n_s2_console_now,
        .sdk_symbol = o2n_boot_sdk_symbol,
        .cloud_host = g_cloud_host,
        .cloud_time_port = g_cloud_time_port,
        .set_clock_rate = o2n_s2_set_clock_rate,
        .clock_rate = o2n_s2_clock_rate,
        .force_log = o2n_log_force_info,
    };
    O2N_INFO("mods: install begins");
    o2n_logfile_pump();
    g_installing = true;
    o2n_mods_install(&host);
    g_installing = false;
    g_boot.img = NULL; /* main_word only during the install */
    O2N_INFO("mods: install ended: %u hook(s) installed, %u left out", g_nmods, g_boot.failed);
    o2n_logfile_pump();
    return (int)g_nmods;
}

/* The background thread, once boot has let go of virtmemLock (libnx's
   threadCreate takes it; boot.c holds it while it rewrites and maps the
   game's code, where o2n_mods_boot runs). */
void o2n_mods_start(void)
{
    if (o2n_mods_background) {
        /* The runtime's own worker priority (the launcher may not use 0x3F:
           0xe001, invalid priority); it sleeps between rounds. Any core. */
        Result rc = threadCreate(&g_bg, background_main, NULL, NULL, 0x4000, 0x2C, -2);
        if (R_SUCCEEDED(rc)) {
            rc = threadStart(&g_bg);
        }
        if (R_FAILED(rc)) {
            O2N_ERR("mods: background thread not started (0x%x): settings are not saved", rc);
        } else {
            O2N_INFO("mods: background thread started");
        }
        o2n_logfile_pump();
    }
}
