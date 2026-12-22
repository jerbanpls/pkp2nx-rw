/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include <switch/kernel/svc.h>

#include "o2n/codec.h"
#include "o2n/gamelog.h"
#include "o2n/gate.h"
#include "o2n/gfx.h"
#include "o2n/log.h"
#include "o2n/romfs_io.h"
#include "o2n/util.h"

typedef struct {
    void *stack;
    void *gr_top;
    void *vr_top;
    int gr_offs;
    int vr_offs;
} Aapcs64VaList;

_Static_assert(sizeof(Aapcs64VaList) == sizeof(__builtin_va_list), "va_list ABI size");

/* Messages of the game so far, and those that a dump was made for. */
static uint32_t g_count;
static uint32_t g_peeked;
/* The dumps asked for in the configuration. */
static uint32_t g_npeeks;
static O2nPeek g_peeks[O2N_PEEK_MAX];

/* The probes by index: where each is, its hits, and how many were logged. */
static uint32_t g_nprobes;
static O2nPatch g_probe[O2N_PROBE_SLOTS];
static uint32_t g_probe_hits[O2N_PROBE_SLOTS];
static uint32_t g_probe_shown[O2N_PROBE_SLOTS];
/* A probe's condition, if g_cond_of says that it has one (not -1). */
static int8_t g_cond_of[O2N_PROBE_SLOTS];
static O2nPeekCond g_cond[O2N_PROBE_SLOTS];

/* A probe that logs a value only when it is new: the value, and those seen. */
static bool g_has_val[O2N_PROBE_SLOTS];
static O2nPeek g_val[O2N_PROBE_SLOTS];
static bool g_seen_lock[O2N_PROBE_SLOTS];
static uint32_t g_nseen[O2N_PROBE_SLOTS];
static uint64_t g_seen[O2N_PROBE_SLOTS][O2N_PROBE_VALUES];

/* Probes that change the game's register for the runtime: slot and register. */
static uint32_t g_gate_slot = O2N_PROBE_SLOTS;
static uint32_t g_gate_reg;
static uint32_t g_load_slot = O2N_PROBE_SLOTS;
static uint32_t g_load_reg;
static uint32_t g_steps_slot = O2N_PROBE_SLOTS;
static uint32_t g_steps_reg;

static bool read_word(void *ctx, uint64_t addr, uint64_t *out) {
    (void)ctx;
    if (!o2n_gate_readable(addr, 8u)) return false;
    const volatile uint8_t *p = (const volatile uint8_t *)(uintptr_t)addr;
    uint64_t v = 0;
    for (int i = 7; i >= 0; i--) v = (v << 8) | p[i];
    *out = v;
    return true;
}

static void log_peek(const O2nPeek *p, uint64_t addr) {
    MemoryInfo mi;
    u32 pi = 0;
    o2n_memset(&mi, 0, sizeof(mi));
    svcQueryMemory(&mi, &pi, addr);
    O2N_INFO("game:   dump %s: 0x%lx (memory state 0x%x, attr 0x%x, perm %u)",
             p->text, (unsigned long)addr, mi.type, mi.attr, mi.perm);

    uint32_t shown = p->size < 0x40u ? p->size : 0x40u;
    for (uint32_t row = 0; row < shown; row += 0x20u) {
        char line[160];
        size_t pos = (size_t)o2n_snprintf(line, sizeof(line), "+0x%02lx:", (unsigned long)row);
        for (uint32_t off = 0; off < 0x20u && row + off < shown; off += 8u) {
            uint64_t w = 0;
            int n;
            if (read_word(NULL, addr + row + off, &w))
                n = o2n_snprintf(line + pos, sizeof(line) - pos, " %016lx", (unsigned long)w);
            else
                n = o2n_snprintf(line + pos, sizeof(line) - pos, " ????????????????");
            if (n <= 0 || pos + (size_t)n >= sizeof(line)) break;
            pos += (size_t)n;
        }
        O2N_INFO("game:     %s", line);
    }

    if (p->size <= 0x40u) return;
    O2nSha256 sha;
    o2n_sha256_init(&sha);
    uint64_t done = 0;
    while (done < p->size) {
        uint64_t cur = addr + done;
        uint64_t pg_end = (cur | 0xFFFull) + 1u;
        uint64_t chunk = pg_end - cur;
        if (chunk > p->size - done) chunk = p->size - done;
        if (!o2n_gate_readable(cur, chunk)) break;
        o2n_sha256_update(&sha, (const void *)(uintptr_t)cur, (size_t)chunk);
        done += chunk;
    }
    uint8_t digest[32];
    o2n_sha256_final(&sha, digest);
    char hex[65];
    static const char k_hex[] = "0123456789abcdef";
    for (int i = 0; i < 32; i++) {
        hex[i * 2] = k_hex[digest[i] >> 4];
        hex[i * 2 + 1] = k_hex[digest[i] & 15u];
    }
    hex[64] = '\0';
    O2N_INFO("game:     sha256 of 0x%lx readable bytes of 0x%x: %s",
             (unsigned long)done, p->size, hex);
}

static bool peek_is_at(const O2nPeek *p, const char *at) {
    char buf[48];
    o2n_snprintf(buf, sizeof(buf), "%s+0x%x", p->module, p->offset);
    return o2n_strcmp(buf, at) == 0;
}

static void show_peeks(const char *at, const uint64_t *regs, uint32_t first,
                       uint32_t nregs, bool near_reads) {
    for (uint32_t i = 0; i < g_npeeks; i++) {
        const O2nPeek *p = &g_peeks[i];
        if (!peek_is_at(p, at)) continue;
        const uint32_t k = p->reg - first; /* wraps for one below first */
        if (k >= nregs) {
            O2N_INFO("game:   dump %s: x%u is not known here", p->text, p->reg);
            continue;
        }
        uint32_t failed = 0u;
        uint64_t addr = 0u;
        const bool there = o2n_peek_eval(p, regs[k], read_word, NULL, &addr, &failed);
        if (!there) {
            O2N_INFO("game:   dump %s: load %u failed", p->text, failed + 1u);
            continue;
        }
        log_peek(p, addr);
        if (near_reads && p->size > 0x40u) {
            uint64_t lo = addr > 0x400000ull ? (addr - 0x400000ull) : 0ull;
            o2n_romfs_io_log_recent(lo, addr + 0x400000ull, 24u, 8u);
        }
    }
}

static void run_peeks(const char *from, const uint64_t *cs) {
    bool any = false;
    for (uint32_t i = 0; i < g_npeeks; i++) {
        if (peek_is_at(&g_peeks[i], from)) { any = true; break; }
    }
    if (!any) return;
    uint32_t n = __atomic_fetch_add(&g_peeked, 1u, __ATOMIC_RELAXED) + 1u;
    if (n > O2N_GAME_LOG_PEEKED) return;
    show_peeks(from, cs, 19u, 10u, n <= 2u);
}

static void probe_value(uint32_t index, const uint64_t *regs, uint32_t hit) {
    const O2nPeek *v = &g_val[index];
    uint64_t val = 0;
    uint32_t failed = 0;
    bool ok = o2n_peek_eval(v, regs[v->reg], read_word, NULL, &val, &failed);
    if (!ok) val = ~0ull;

    while (__atomic_test_and_set(&g_seen_lock[index], __ATOMIC_ACQUIRE)) {}
    uint32_t n = g_nseen[index];
    uint32_t lim = n < O2N_PROBE_VALUES ? n : O2N_PROBE_VALUES;
    bool seen = false;
    for (uint32_t i = 0; i < lim; i++) {
        if (g_seen[index][i] == val) { seen = true; break; }
    }
    if (!seen) {
        if (n < O2N_PROBE_VALUES) g_seen[index][n] = val;
        g_nseen[index] = n + 1u;
    }
    __atomic_clear(&g_seen_lock[index], __ATOMIC_RELEASE);

    if (seen || n > O2N_PROBE_VALUES) return;

    const O2nPatch *p = &g_probe[index];
    char at[48];
    o2n_snprintf(at, sizeof(at), "%s+0x%x", p->module, p->offset);
    const char *note = p->note[0] ? p->note : "no note";
    if (n == O2N_PROBE_VALUES) {
        O2N_INFO("probe %s (%s): more than %u values; later new ones are not logged",
                 at, note, O2N_PROBE_VALUES);
        return;
    }
    char d[48], lr[48];
    if (ok) o2n_gate_describe(val, d, sizeof(d));
    else o2n_snprintf(d, sizeof(d), "unreadable (load %u)", failed + 1u);
    o2n_gate_describe(regs[30], lr, sizeof(lr));
    uint64_t t = 0;
    __asm__ volatile("mrs %0, cntpct_el0" : "=r"(t));
    O2N_INFO("probe %s (%s): value %u: %s = %s, hit %u, uptime %lu ms, lr %s",
             at, note, n + 1u, v->text, d, hit, (unsigned long)(t / 19200ull), lr);
}

uint32_t o2n_game_log_count(void) {
    return __atomic_load_n(&g_count, __ATOMIC_RELAXED);
}

void o2n_game_log_set_peeks(const O2nPeek *p, uint32_t n) {
    if (n > O2N_PEEK_MAX) n = O2N_PEEK_MAX;
    if (n) o2n_memcpy(g_peeks, p, (size_t)n * sizeof(*p));
    g_npeeks = n;
}

void o2n_probe_set(const O2nPatch *p, uint32_t n, const O2nPeekCond *c, uint32_t nc) {
    if (n > O2N_PROBE_SLOTS) n = O2N_PROBE_SLOTS;
    if (nc > O2N_PROBE_MAX) nc = O2N_PROBE_MAX;
    for (uint32_t i = 0; i < n; i++) {
        g_probe[i] = p[i];
        g_cond_of[i] = -1;
        for (uint32_t k = 0; k < nc; k++) {
            if (o2n_strcmp(c[k].at.module, p[i].module) == 0 && c[k].at.offset == p[i].offset) {
                g_cond[i] = c[k];
                g_cond_of[i] = (int8_t)k;
            }
        }
    }
    __atomic_store_n(&g_nprobes, n, __ATOMIC_RELEASE);
}

void o2n_probe_set_values(const O2nPeek *v, uint32_t nv) {
    if (nv > O2N_PROBE_MAX) nv = O2N_PROBE_MAX;
    uint32_t n = __atomic_load_n(&g_nprobes, __ATOMIC_ACQUIRE);
    for (uint32_t i = 0; i < n; i++) {
        for (uint32_t k = 0; k < nv; k++) {
            if (o2n_strcmp(v[k].module, g_probe[i].module) == 0 && v[k].offset == g_probe[i].offset) {
                g_val[i] = v[k];
                __atomic_store_n(&g_has_val[i], true, __ATOMIC_RELEASE);
            }
        }
    }
}

void o2n_probe_set_gate(uint32_t slot, uint32_t reg) {
    g_gate_reg = (reg <= 15u) ? reg : 0u;
    __atomic_store_n(&g_gate_slot, slot, __ATOMIC_RELEASE);
}

void o2n_probe_set_load(uint32_t slot, uint32_t reg) {
    g_load_reg = (reg <= 15u) ? reg : 0u;
    __atomic_store_n(&g_load_slot, slot, __ATOMIC_RELEASE);
}

void o2n_probe_set_steps(uint32_t slot, uint32_t reg) {
    g_steps_reg = (reg <= 15u) ? reg : 0u;
    __atomic_store_n(&g_steps_slot, slot, __ATOMIC_RELEASE);
}

uint32_t o2n_probe_hits(uint32_t *out, uint32_t max) {
    uint32_t n = __atomic_load_n(&g_nprobes, __ATOMIC_ACQUIRE);
    if (n > max) n = max;
    for (uint32_t i = 0; i < n; i++)
        out[i] = __atomic_load_n(&g_probe_shown[i], __ATOMIC_RELAXED);
    return n;
}

void o2n_probe_name(uint32_t i, char *out, size_t size) {
    if (i >= O2N_PROBE_SLOTS) {
        o2n_snprintf(out, size, "probe %u", i);
    } else if (g_probe[i].note[0]) {
        o2n_snprintf(out, size, "%s", g_probe[i].note);
    } else {
        o2n_snprintf(out, size, "%s+0x%x", g_probe[i].module, g_probe[i].offset);
    }
}

/* The register a probe of the runtime's own is for; NULL: index is not that probe. */
static uint64_t *own_probe(uint32_t index, const uint32_t *slot, const uint32_t *reg,
                           uint64_t *regs) {
    return __atomic_load_n(slot, __ATOMIC_ACQUIRE) == index ? &regs[*reg] : NULL;
}

void o2n_probe_frame(uint32_t index, uint64_t *regs) {
    if (index >= __atomic_load_n(&g_nprobes, __ATOMIC_ACQUIRE)) return;
    uint64_t *reg = own_probe(index, &g_gate_slot, &g_gate_reg, regs);
    if (reg) {
        o2n_nvn_present_gate(reg);
        return;
    }
    reg = own_probe(index, &g_load_slot, &g_load_reg, regs);
    if (reg) {
        o2n_nvn_scene_gpu_time(reg);
        return;
    }
    reg = own_probe(index, &g_steps_slot, &g_steps_reg, regs);
    if (reg) {
        o2n_nvn_frame_steps(reg);
        return;
    }

    uint32_t hit = __atomic_fetch_add(&g_probe_hits[index], 1u, __ATOMIC_RELAXED) + 1u;
    if (g_cond_of[index] >= 0) {
        bool yes = false;
        const O2nPeekCond *c = &g_cond[index];
        if (!o2n_peek_cond_eval(c, regs[c->at.reg], read_word, NULL, &yes) || !yes)
            return;
    }
    if (__atomic_load_n(&g_has_val[index], __ATOMIC_ACQUIRE)) {
        __atomic_fetch_add(&g_probe_shown[index], 1u, __ATOMIC_RELAXED);
        probe_value(index, regs, hit);
        return;
    }
    uint32_t shown = __atomic_fetch_add(&g_probe_shown[index], 1u, __ATOMIC_RELAXED) + 1u;
    if (shown > O2N_PROBE_SHOWN) return;

    const O2nPatch *p = &g_probe[index];
    char lr[48], at[48];
    o2n_gate_describe(regs[30], lr, sizeof(lr));
    o2n_snprintf(at, sizeof(at), "%s+0x%x", p->module, p->offset);
    O2N_INFO("probe %s (%s): hit %u%s%s, lr %s",
             at, p->note[0] ? p->note : "no note", hit,
             g_cond_of[index] >= 0 ? ", where " : "",
             g_cond_of[index] >= 0 ? g_cond[index].text : "",
             lr);
    static const char *const k_lbl[7] = { "x0", "x4", "x8", "x12", "x16", "x20", "x24" };
    for (int g = 0; g < 7; g++) {
        uint32_t r = (uint32_t)(g * 4);
        O2N_INFO("probe   %s.. %016lx %016lx %016lx %016lx", k_lbl[g],
                 (unsigned long)regs[r], (unsigned long)regs[r + 1u],
                 (unsigned long)regs[r + 2u], (unsigned long)regs[r + 3u]);
    }
    O2N_INFO("probe   x28 %016lx x29 %016lx x30 %016lx sp %016lx",
             (unsigned long)regs[28], (unsigned long)regs[29],
             (unsigned long)regs[30], (unsigned long)regs[31]);
    show_peeks(at, regs, 0u, 32u, shown == 1u);
}

void o2n_game_log_frame(const char *fmt, const uint64_t *gp, const uint64_t *cs,
                        uint64_t lr, uint64_t sp) {
    const uint32_t before = __atomic_fetch_add(&g_count, 1u, __ATOMIC_RELAXED);
    if (before == O2N_GAME_LOG_LINES)
        O2N_INFO("game: that was message %u; later ones are not logged", O2N_GAME_LOG_LINES);
    if (before >= O2N_GAME_LOG_LINES) return;
    char from[48];
    o2n_gate_describe(lr, from, sizeof(from));
    if (!fmt || !o2n_gate_readable((uint64_t)(uintptr_t)fmt, 1u)) {
        O2N_INFO("game: (unreadable format %p) (from %s)", (const void *)fmt, from);
        return;
    }
    Aapcs64VaList vl = {
        .stack = (void *)(uintptr_t)sp,
        .gr_top = (void *)(uintptr_t)(gp + 7),
        .vr_top = (void *)(uintptr_t)sp,
        .gr_offs = -56,
        .vr_offs = 0,
    };
    __builtin_va_list ap;
    o2n_memcpy(&ap, &vl, sizeof(ap));
    char msg[400];
    o2n_vsnprintf(msg, sizeof(msg), fmt, ap);
    size_t len = 0;
    while (msg[len]) len++;
    while (len > 0u && (msg[len - 1u] == '\n' || msg[len - 1u] == '\r'))
        msg[--len] = '\0';
    O2N_INFO("game: %s (from %s)", msg, from);
    if (g_npeeks) run_peeks(from, cs);
}
