/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#include "o2n/boot.h"
#include "o2n/config.h"
#include "o2n/cpuload.h"
#include "o2n/gate.h"
#include "o2n/gfx.h"
#include "o2n/log.h"
#include "o2n/reclaim.h"
#include "o2n/romfs_io.h"
#include "o2n/stall.h"
#include "o2n/util.h"

/* Stall reporting and sampling intervals */
#define STALL_FIRST_NS     (15ull * 1000000000ull)
#define STALL_AGAIN_NS     (60ull * 1000000000ull)
#define STALL_MAX_REPORTS  4u
#define STALL_FRAMES       16u
#define STALL_THREADS      (O2N_GATE_MAX_THREADS + 1u)
#define STALL_SAMPLES      2u
#define DUMP_WORDS         12u
#define STALL_DUMPS        8u
#define DUMP_NAME          "stall-dumps.bin"
#define DUMP_MAGIC         0x444E324Fu

/* Gap snapshot limits */
#define GAP_SAMPLES_MAX    60u
#define GAP_WINDOW_SAMPLES 6u
#define GAP_WINDOW_FRAMES  600u
#define GAP_THREADS_SHOWN  12u
#define GAP_STEPS          3u

/* Freeze profile limits */
#define PROF_THREADS       6u
#define PROF_SLOTS         8192u
#define PROF_DEPTH         6u
#define PROF_EXACT         (PROF_DEPTH + 1u)
#define PROF_SHOWN_PC      10u
#define PROF_SHOWN_RET     6u
#define PROF_EVERY_NS      (5ull * 1000000ull)
#define PROF_MAX_SAMPLES   6000u
#define PROF_MAX_FREEZES   150u
#define PROF_RETRY_MS      100ull
#define PROF_RETRY_UNTIL_MS 5000ull
#define PROF_FROM_MS       100ull
#define PROF_JOIN_FRAMES   3u

/* Play profile limits */
#define PLAY_BUSY          4u
#define PLAY_THREADS       (2u + PLAY_BUSY)
#define PLAY_SLOTS         16384u
#define PLAY_MODS          6u
#define PLAY_FRAMES        600u
#define PLAY_REGION        8u
#define PLAY_SVC_RET       9u
#define PLAY_SVCS          0x80u
#define PLAY_NAME          "play-profile.txt"

_Static_assert(PLAY_SVC_RET + PROF_DEPTH <= 32, "play profile kind fits in 5 bits");

/* Starvation relief parameters */
#define RELIEF_FROM_MS      80ull
#define RELIEF_EVERY_NS     (20ull * 1000000ull)
#define RELIEF_FIRST_LOOK_MS (RELIEF_FROM_MS - 20ull)
#define RELIEF_PAUSE_NS     (2ull * 1000000ull)
#define RELIEF_PAUSE_MAX_NS (10ull * 1000000ull)
#define RELIEF_GROW_AFTER   3u
#define RELIEF_LINES        8u

#define A64_SVC_MASK       0xFFE0001Fu
#define A64_SVC_OP         0xD4000001u
#define A64_SVC_SLEEP      (A64_SVC_OP | (0x0Bu << 5))

enum {
    PCAT_SVC = 0,
    PCAT_GATE,
    PCAT_RUNTIME,
    PCAT_SDK,
    PCAT_GAME,
    PCAT_OTHER,
    PCAT_N
};

typedef struct Dump {
    uint16_t ok;
    uint16_t deref[10];
    uint64_t w[10][DUMP_WORDS];
    uint64_t d[10][DUMP_WORDS];
} Dump;

typedef struct Snap {
    uint32_t handle;
    Result rc;
    uint64_t tid;
    int32_t prio;
    int32_t ideal;
    uint64_t mask;
    uint64_t cpu;
    uint64_t pc;
    uint64_t lr;
    uint64_t sp;
    uint64_t fp;
    uint64_t x[4];
    uint64_t x19;
    uint32_t word;
    bool gate_args;
    uint64_t args[4];
    uint64_t game_lr;
    bool game_cs;
    uint64_t cs[10];
    Dump *dump;
    uint32_t nret;
    uint64_t ret[STALL_FRAMES];
} Snap;

typedef struct PeekOut {
    bool done;
    bool ok;
    uint64_t tid;
    uint64_t addr;
    uint32_t failed_step;
    uint32_t words;
    uint32_t deref;
    uint64_t w[O2N_PEEK_SIZE_MAX / 8];
    uint64_t d[O2N_PEEK_SIZE_MAX / 8];
    uint8_t *big;
    uint32_t big_read;
} PeekOut;

typedef struct DumpRecord {
    uint32_t magic;
    uint32_t header_size;
    uint32_t report;
    uint32_t index;
    uint64_t tid;
    uint64_t addr;
    uint32_t size;
    uint32_t read;
    char text[O2N_PEEK_TEXT_MAX];
} DumpRecord;

_Static_assert(sizeof(DumpRecord) == 0x68, "DumpRecord ABI size");

typedef struct ProfSlot {
    uint64_t addr;
    uint32_t n;
    uint8_t t;
    uint8_t kind;
} ProfSlot;

static uint64_t k_sample_ns[STALL_SAMPLES] = {
    60ull * 1000000000ull,
    150ull * 1000000000ull,
};

static const uint64_t k_gap_ms[GAP_STEPS] = { 300ull, 1000ull, 3000ull };

/* Stall / peek state */
static bool g_armed;
static uint32_t g_base_frames;
static uint32_t g_last_frames;
static uint64_t g_last_change;
static uint32_t g_reports_this_stall;
static uint32_t g_reports;
static uint32_t g_samples;
static uint64_t g_first_frame;
static uint64_t g_prev_svc[0x100];
static uint64_t g_delta_svc[0x100];
static Snap g_snaps[STALL_THREADS];
static Dump g_dumps[STALL_DUMPS];
static uint32_t g_ndumps;
static O2nPeek g_peek[O2N_PEEK_MAX];
static uint32_t g_npeek;
static PeekOut g_peek_out[O2N_PEEK_MAX];
static uint8_t *g_peek_big[O2N_PEEK_MAX];
static bool g_dump_file_started;

/* Gap sample state */
static uint32_t g_gap_frames;
static uint32_t g_gap_step;
static uint32_t g_gap_samples;
static uint32_t g_gap_no;
static uint32_t g_gap_win_frame;
static uint32_t g_gap_win_used;
static uint64_t g_gap_since;
static uint64_t g_main_tid;

/* Freeze profile state */
static ProfSlot g_prof[PROF_SLOTS];
static uint32_t g_prof_handle[PROF_THREADS];
static uint64_t g_prof_tid[PROF_THREADS];
static uint32_t g_prof_nthreads;
static uint32_t g_prof_samples[PROF_THREADS];
static uint32_t g_prof_lost;
static uint32_t g_prof_failed;
static uint32_t g_prof_freezes;
static uint32_t g_prof_frame;
static uint32_t g_prof_ticks;
static bool g_prof_on;
static bool g_prof_open;
static uint64_t g_prof_start;
static uint64_t g_prof_from_ms;
static uint64_t g_prof_next_ms;
static uint64_t g_prof_ms;
static uint32_t g_prof_long;
static uint32_t g_prof_end;
static uint32_t g_prof_period;
static uint32_t g_prof_seen[PROF_THREADS];
static uint64_t g_prof_cpu0[PROF_THREADS];
static uint64_t g_prof_tick0[PROF_THREADS];
static uint64_t g_prof_cpu[PROF_THREADS];
static uint64_t g_prof_wall[PROF_THREADS];
static uint32_t g_prof_cat[PCAT_N];
static uint32_t g_prof_svc_n[0x80];

/* Play profile state */
static ProfSlot g_play[PLAY_SLOTS];
static uint32_t g_play_samples[PLAY_THREADS];
static uint32_t g_play_at_svc[PLAY_THREADS];
static uint32_t g_play_svc[PLAY_THREADS][PLAY_SVCS];
static uint32_t g_play_lost;
static uint32_t g_play_failed;
static uint32_t g_play_from;
static bool g_play_started;
static uint32_t g_play_game;
static uint64_t g_play_game_tid;
static bool g_play_file_started;
static uint64_t g_play_tick0;
static uint64_t g_play_cpu0[PLAY_THREADS];
static uint32_t g_play_busy[PLAY_THREADS];
static uint64_t g_play_busy_tid[PLAY_THREADS];
static O2nCpuTable g_play_seen;
static char g_play_mod[PLAY_THREADS][PLAY_MODS][12];
static uint32_t g_play_mod_n[PLAY_THREADS][PLAY_MODS];
static uint32_t g_play_mod_other[PLAY_THREADS];

/* Starvation relief state */
static uint32_t g_rl_handle[O2N_GATE_MAX_THREADS];
static uint64_t g_rl_cpu[O2N_GATE_MAX_THREADS];
static uint32_t g_rl_n;
static uint32_t g_rl_lines;
static uint32_t g_rl_run;
static uint64_t g_rl_at;
static bool g_rl_told;
static uint64_t g_rl_pauses;
static uint64_t g_rl_frames;
static Thread g_rl_thread;
static uint32_t g_rl_flag;

void o2n_stall_set_samples(uint32_t s1, uint32_t s2) {
    if (s1 && s2 > s1) {
        k_sample_ns[0] = (uint64_t)s1 * 1000000000ull;
        k_sample_ns[1] = (uint64_t)s2 * 1000000000ull;
    }
}

void o2n_stall_set_dumps(const O2nPeek *p, uint32_t n) {
    if (n > O2N_PEEK_MAX) n = O2N_PEEK_MAX;
    g_npeek = n;
    for (uint32_t i = 0; i < n; i++) {
        g_peek[i] = p[i];
        if (g_peek[i].size > O2N_PEEK_SIZE_MAX) {
            g_peek_big[i] = (uint8_t *)malloc(g_peek[i].size);
            if (!g_peek_big[i]) {
                O2N_ERR("stall: no memory for the %u bytes of dump %s; it is left out",
                        g_peek[i].size, g_peek[i].text);
            }
        } else {
            g_peek_big[i] = NULL;
        }
    }
}

void o2n_stall_set_main(uint64_t tid) {
    g_main_tid = tid;
}

static void snap_svc(void) {
    for (uint32_t n = 0; n < 0x100; n++) {
        uint64_t c = __atomic_load_n(&g_o2n_gate_stats.svc_by_num[n], __ATOMIC_RELAXED);
        g_delta_svc[n] = c - g_prev_svc[n];
        g_prev_svc[n] = c;
    }
}

void o2n_stall_arm(void) {
    uint32_t f = __atomic_load_n(&g_o2n_gfx.frames, __ATOMIC_RELAXED);
    g_base_frames = f;
    g_last_frames = f;
    g_last_change = armGetSystemTick();
    snap_svc();
    __atomic_store_n(&g_armed, true, __ATOMIC_RELEASE);
}

static bool pointer_like(uint64_t v, uint64_t size) {
    return v >= 0x10000ull && !(v & 7ull) && o2n_gate_readable(v, size);
}

static bool peek_read(void *ctx, uint64_t addr, uint64_t *out) {
    (void)ctx;
    if ((addr & 7ull) || !o2n_gate_readable(addr, 8)) return false;
    *out = *(volatile const uint64_t *)(uintptr_t)addr;
    return true;
}

static uint64_t module_addr(const char *name, uint64_t off) {
    for (uint32_t i = 0; i < g_o2n_gate.module_count; i++) {
        if (strcmp(g_o2n_gate.modules[i].name, name) == 0)
            return g_o2n_gate.modules[i].start + off;
    }
    return 0;
}

static void peek_thread(const Snap *s) {
    for (uint32_t i = 0; i < g_npeek; i++) {
        const O2nPeek *p = &g_peek[i];
        PeekOut *o = &g_peek_out[i];
        if (o->done || !o2n_peek_callee_saved(p)) continue;
        if (s->game_lr != module_addr(p->module, p->offset)) continue;
        memset(o, 0, sizeof(*o));
        o->done = true;
        o->tid = s->tid;
        o->ok = o2n_peek_eval(p, s->cs[p->reg - 19], peek_read, NULL,
                              &o->addr, &o->failed_step);
        if (!o->ok) continue;
        if (p->size > O2N_PEEK_SIZE_MAX) {
            o->big = g_peek_big[i];
            if (!o->big) continue;
            uint32_t got = 0;
            while (got < p->size) {
                uint64_t a = o->addr + got;
                uint32_t chunk = 0x1000u - (uint32_t)(a & 0xFFFu);
                if (chunk > p->size - got) chunk = p->size - got;
                if (!o2n_gate_readable(a, chunk)) break;
                memcpy(o->big + got, (const void *)(uintptr_t)a, chunk);
                got += chunk;
            }
            o->big_read = got;
        } else {
            uint32_t nw = p->size / 8u;
            for (uint32_t k = 0; k < nw; k++) {
                uint64_t x = 0;
                if (!peek_read(NULL, o->addr + k * 8ull, &x)) break;
                o->w[k] = x;
                o->words++;
                if (pointer_like(x, 8)) {
                    o->d[k] = *(volatile const uint64_t *)(uintptr_t)x;
                    o->deref |= (1u << k);
                }
            }
        }
    }
}

static void dump_regs(const Snap *s, Dump *d) {
    memset(d, 0, sizeof(*d));
    for (uint32_t r = 0; r < 10; r++) {
        uint64_t base = s->cs[r];
        if (!pointer_like(base, DUMP_WORDS * 8ull)) continue;
        d->ok |= (uint16_t)(1u << r);
        for (uint32_t i = 0; i < DUMP_WORDS; i++) {
            uint64_t x = *(volatile const uint64_t *)(uintptr_t)(base + i * 8ull);
            d->w[r][i] = x;
            if (pointer_like(x, 8)) {
                d->d[r][i] = *(volatile const uint64_t *)(uintptr_t)x;
                d->deref[r] |= (uint16_t)(1u << i);
            }
        }
    }
}

static void log_big(uint32_t i, const O2nPeek *p, const PeekOut *o) {
    if (!o->big) {
        O2N_INFO("stall: dump %s (thread %lu): 0x%lx; no buffer for it",
                 p->text, (unsigned long)o->tid, (unsigned long)o->addr);
        return;
    }
    if (o2n_log_get_level() == O2N_LOG_OFF) return;
    char path[O2N_PATH_MAX];
    o2n_snprintf(path, sizeof(path), "%s/%s", o2n_log_dir(), DUMP_NAME);
    FILE *fp = fopen(path, g_dump_file_started ? "ab" : "wb");
    if (!fp) {
        O2N_ERR("stall: could not open %s for dump %s", path, p->text);
        return;
    }
    g_dump_file_started = true;
    DumpRecord rec;
    memset(&rec, 0, sizeof(rec));
    rec.magic = DUMP_MAGIC;
    rec.header_size = sizeof(rec);
    rec.report = g_reports + 1u;
    rec.index = i;
    rec.tid = o->tid;
    rec.addr = o->addr;
    rec.size = p->size;
    rec.read = o->big_read;
    o2n_strlcpy(rec.text, p->text, sizeof(rec.text));
    size_t wh = fwrite(&rec, 1, sizeof(rec), fp);
    size_t wb = o->big_read ? fwrite(o->big, 1, o->big_read, fp) : 0;
    fclose(fp);
    if (wh == sizeof(rec) && wb == o->big_read) {
        O2N_INFO("stall: dump %s (thread %lu): wrote %u of %u bytes from 0x%lx to %s",
                 p->text, (unsigned long)o->tid, o->big_read, p->size,
                 (unsigned long)o->addr, DUMP_NAME);
    } else {
        O2N_ERR("stall: dump %s (thread %lu): short write to %s",
                p->text, (unsigned long)o->tid, DUMP_NAME);
    }
}

static void log_peeks(void) {
    for (uint32_t i = 0; i < g_npeek; i++) {
        const O2nPeek *p = &g_peek[i];
        const PeekOut *o = &g_peek_out[i];
        if (!o->done) {
            O2N_INFO("stall: dump %s: no thread was there", p->text);
            continue;
        }
        if (!o->ok) {
            O2N_INFO("stall: dump %s (thread %lu): step %u could not load",
                     p->text, (unsigned long)o->tid, o->failed_step);
            continue;
        }
        if (p->size > O2N_PEEK_SIZE_MAX) {
            log_big(i, p, o);
            continue;
        }
        O2N_INFO("stall: dump %s (thread %lu): 0x%lx (%u words)",
                 p->text, (unsigned long)o->tid, (unsigned long)o->addr, o->words);
        for (uint32_t k = 0; k < o->words; k += 4) {
            char line[256];
            size_t pos = (size_t)o2n_snprintf(line, sizeof(line), "+0x%02x:", k * 8u);
            for (uint32_t j = 0; j < 4 && k + j < o->words; j++) {
                uint32_t idx = k + j;
                char desc[64];
                if (o->deref & (1u << idx)) {
                    o2n_gate_describe(o->d[idx], desc, sizeof(desc));
                    pos += (size_t)o2n_snprintf(line + pos, sizeof(line) - pos,
                                                " %016lx=>%s", (unsigned long)o->w[idx], desc);
                } else {
                    o2n_gate_describe(o->w[idx], desc, sizeof(desc));
                    pos += (size_t)o2n_snprintf(line + pos, sizeof(line) - pos,
                                                " %s", desc);
                }
            }
            O2N_INFO("stall:   %s", line);
        }
    }
}

static uint32_t frame_walk(uint64_t fp, uint64_t *ret, uint32_t max) {
    uint32_t n = 0;
    while (n < max && fp && !(fp & 0xFull) && o2n_gate_readable(fp, 16)) {
        const volatile uint64_t *fr = (const volatile uint64_t *)(uintptr_t)fp;
        uint64_t next = fr[0];
        ret[n++] = fr[1];
        if (next <= fp) break;
        fp = next;
    }
    return n;
}

static void snap_thread(Snap *s) {
    u64 tid = 0;
    s32 prio = -1;
    s32 ideal = -9;
    u64 mask = 0;
    u64 cpu = ~0ull;
    svcGetThreadId(&tid, s->handle);
    svcGetThreadPriority(&prio, s->handle);
    svcGetThreadCoreMask(&ideal, &mask, s->handle);
    if (R_FAILED(svcGetInfo(&cpu, InfoType_ThreadTickCount, s->handle, UINT64_MAX)))
        cpu = ~0ull;
    s->tid = tid;
    s->prio = prio;
    s->ideal = ideal;
    s->mask = mask;
    s->cpu = cpu;
    s->word = 0;
    s->gate_args = false;
    s->game_lr = 0;
    s->game_cs = false;
    s->dump = NULL;
    s->nret = 0;

    s->rc = svcSetThreadActivity(s->handle, ThreadActivity_Paused);
    if (R_FAILED(s->rc)) return;

    ThreadContext ctx;
    memset(&ctx, 0, sizeof(ctx));
    s->rc = svcGetThreadContext3(&ctx, s->handle);
    if (R_SUCCEEDED(s->rc)) {
        s->pc = ctx.pc.x;
        s->lr = ctx.lr;
        s->sp = ctx.sp;
        s->fp = ctx.fp;
        s->x[0] = ctx.cpu_gprs[0].x;
        s->x[1] = ctx.cpu_gprs[1].x;
        s->x[2] = ctx.cpu_gprs[2].x;
        s->x[3] = ctx.cpu_gprs[3].x;
        s->x19 = ctx.cpu_gprs[19].x;

        if (!(s->pc & 3ull) && o2n_gate_readable(s->pc, 4))
            s->word = *(volatile const uint32_t *)(uintptr_t)s->pc;

        uint64_t inv = (uint64_t)(uintptr_t)&o2n_svc_invoke;
        if (s->pc >= inv && s->pc < inv + 0x40ull + 0x80ull * 8ull &&
            o2n_gate_readable(s->x19, 32)) {
            const volatile uint64_t *a = (const volatile uint64_t *)(uintptr_t)s->x19;
            for (int i = 0; i < 4; i++) s->args[i] = a[i];
            s->gate_args = true;
        }

        uint64_t glr_addr = s->x19 + sizeof(O2nGateFrame) + 8ull;
        if (o2n_gate_readable(glr_addr, 8)) {
            uint64_t glr = *(const volatile uint64_t *)(uintptr_t)glr_addr;
            if (glr >= g_o2n_gate.modules_start && glr < g_o2n_gate.modules_end) {
                s->game_lr = glr;
                uint64_t cs_addr = s->x19 + offsetof(O2nGateFrame, cs);
                if (o2n_gate_readable(cs_addr, sizeof(s->cs))) {
                    memcpy(s->cs, (const void *)(uintptr_t)cs_addr, sizeof(s->cs));
                    s->game_cs = true;
                    if (s->word == A64_SVC_SLEEP && g_ndumps < STALL_DUMPS) {
                        s->dump = &g_dumps[g_ndumps++];
                        dump_regs(s, s->dump);
                    }
                    peek_thread(s);
                }
            }
        }

        s->nret = frame_walk(s->fp, s->ret, STALL_FRAMES);
    }
    svcSetThreadActivity(s->handle, ThreadActivity_Runnable);
}

static void log_snap(const Snap *s, const char *who) {
    if (R_FAILED(s->rc)) {
        O2N_INFO("stall: %s thread %lu prio %d core %d/0x%lx: could not read (rc 0x%x)",
                 who, (unsigned long)s->tid, s->prio, s->ideal,
                 (unsigned long)s->mask, s->rc);
        return;
    }
    char pc_s[64], lr_s[64], svc_s[48], regs[160], cpu_s[32];
    o2n_gate_describe(s->pc, pc_s, sizeof(pc_s));
    o2n_gate_describe(s->lr, lr_s, sizeof(lr_s));
    svc_s[0] = '\0';
    if ((s->word & A64_SVC_MASK) == A64_SVC_OP) {
        uint32_t num = (s->word >> 5) & 0xFFFFu;
        o2n_snprintf(svc_s, sizeof(svc_s), " in svc %02x %s", num, o2n_gate_svc_name(num));
    }
    if (s->gate_args) {
        char glr_s[64];
        o2n_gate_describe(s->game_lr, glr_s, sizeof(glr_s));
        o2n_snprintf(regs, sizeof(regs), "game args %lx %lx %lx %lx, game lr %s",
                     (unsigned long)s->args[0], (unsigned long)s->args[1],
                     (unsigned long)s->args[2], (unsigned long)s->args[3], glr_s);
    } else if (s->game_cs) {
        o2n_snprintf(regs, sizeof(regs), "x19 0x%lx", (unsigned long)s->x19);
    } else {
        o2n_snprintf(regs, sizeof(regs), "x0..x3 %lx %lx %lx %lx",
                     (unsigned long)s->x[0], (unsigned long)s->x[1],
                     (unsigned long)s->x[2], (unsigned long)s->x[3]);
    }
    if (s->cpu == ~0ull)
        o2n_strlcpy(cpu_s, "cpu ?", sizeof(cpu_s));
    else
        o2n_snprintf(cpu_s, sizeof(cpu_s), "cpu %lu ms",
                     (unsigned long)(armTicksToNs(s->cpu) / 1000000ull));

    O2N_INFO("stall: %s thread %lu prio %d core %d/0x%lx %s: pc %s%s lr %s %s",
             who, (unsigned long)s->tid, s->prio, s->ideal,
             (unsigned long)s->mask, cpu_s, pc_s, svc_s, lr_s, regs);

    if (s->nret) {
        char line[200];
        size_t pos = 0;
        for (uint32_t i = 0; i < s->nret; i++) {
            char d[64];
            o2n_gate_describe(s->ret[i], d, sizeof(d));
            if (pos > 0 && pos + 1 + strlen(d) > 150) {
                O2N_INFO("stall:   frames: %s", line);
                pos = 0;
            }
            pos += (size_t)o2n_snprintf(line + pos, sizeof(line) - pos,
                                        pos ? " %s" : "%s", d);
        }
        if (pos) O2N_INFO("stall:   frames: %s", line);
    }

    if (s->game_cs) {
        O2N_INFO("stall:   game x19..x28: %lx %lx %lx %lx %lx %lx %lx %lx %lx %lx",
                 (unsigned long)s->cs[0], (unsigned long)s->cs[1],
                 (unsigned long)s->cs[2], (unsigned long)s->cs[3],
                 (unsigned long)s->cs[4], (unsigned long)s->cs[5],
                 (unsigned long)s->cs[6], (unsigned long)s->cs[7],
                 (unsigned long)s->cs[8], (unsigned long)s->cs[9]);
    }

    if (s->dump) {
        const Dump *dm = s->dump;
        for (uint32_t r = 0; r < 10; r++) {
            if (!(dm->ok & (1u << r))) continue;
            for (uint32_t i = 0; i < DUMP_WORDS; i += 4) {
                char line[220];
                size_t pos = (size_t)o2n_snprintf(line, sizeof(line),
                                                  "x%u+0x%02x:", 19u + r, i * 8u);
                for (uint32_t j = 0; j < 4 && i + j < DUMP_WORDS; j++) {
                    uint32_t idx = i + j;
                    if (dm->deref[r] & (1u << idx)) {
                        pos += (size_t)o2n_snprintf(line + pos, sizeof(line) - pos,
                                                    " %016lx=>%016lx",
                                                    (unsigned long)dm->w[r][idx],
                                                    (unsigned long)dm->d[r][idx]);
                    } else {
                        pos += (size_t)o2n_snprintf(line + pos, sizeof(line) - pos,
                                                    " %016lx",
                                                    (unsigned long)dm->w[r][idx]);
                    }
                }
                O2N_INFO("stall:   %s", line);
            }
        }
    }
}

static void report(void) {
    char svcs[200];
    svcs[0] = '\0';
    size_t pos = 0;
    bool used[0x100];
    memset(used, 0, sizeof(used));
    for (int k = 0; k < 10; k++) {
        uint32_t best = 0;
        uint64_t best_n = 0;
        for (uint32_t n = 0; n < 0x100; n++) {
            if (!used[n] && g_delta_svc[n] > best_n) {
                best_n = g_delta_svc[n];
                best = n;
            }
        }
        if (!best_n) break;
        used[best] = true;
        int w = o2n_snprintf(svcs + pos, sizeof(svcs) - pos,
                             pos ? ", %02x %s=%lu" : " %02x %s=%lu",
                             best, o2n_gate_svc_name(best), (unsigned long)best_n);
        if (w <= 0 || pos + (size_t)w > 150) break;
        pos += (size_t)w;
    }
    O2N_INFO("stall: game SVCs in the last 5 s:%s", pos ? svcs : " none");

    uint32_t op = 0;
    int waited = 0;
    while (waited < 100 && o2n_gfx_busy(&op) && !o2n_gfx_stuck()) {
        svcSleepThread(10000000ll);
        waited++;
    }
    if (o2n_gfx_busy(&op) && !o2n_gfx_stuck()) {
        O2N_INFO("stall: gfx service is still busy (op %u); skipped health check", op);
    } else {
        Result hrc = o2n_gfx_run(o2n_nvn_health, NULL, 20000);
        if (R_FAILED(hrc))
            O2N_INFO("stall: gfx health check failed (rc 0x%x)", hrc);
    }

    uint32_t count = 0;
    Handle svc_h = o2n_gfx_service_handle();
    bool has_svc = false;
    if (svc_h) {
        g_snaps[count++].handle = svc_h;
        has_svc = true;
    }
    uint32_t handles[O2N_GATE_MAX_THREADS];
    uint32_t ng = o2n_gate_threads(handles, O2N_GATE_MAX_THREADS);
    for (uint32_t i = 0; i < ng && count < STALL_THREADS; i++)
        g_snaps[count++].handle = handles[i];

    g_ndumps = 0;
    memset(g_peek_out, 0, sizeof(g_peek_out));
    o2n_pause_lock();
    for (uint32_t i = 0; i < count; i++) snap_thread(&g_snaps[i]);
    o2n_pause_unlock();

    o2n_romfs_io_report();
    O2N_INFO("stall: %u game thread(s); each was paused only to copy its registers", ng);
    for (uint32_t i = 0; i < count; i++) {
        log_snap(&g_snaps[i], (has_svc && i == 0) ? "service" : "game");
        o2n_logfile_pump();
    }
    log_peeks();
}

void o2n_stall_tick(void) {
    if (!__atomic_load_n(&g_armed, __ATOMIC_ACQUIRE)) return;
    snap_svc();
    uint32_t f = __atomic_load_n(&g_o2n_gfx.frames, __ATOMIC_RELAXED);
    uint64_t now = armGetSystemTick();
    if (f != g_last_frames) {
        if (!g_first_frame) g_first_frame = now;
        g_last_frames = f;
        g_last_change = now;
        g_reports_this_stall = 0;
        if (g_o2n_gfx.diagnostics && g_samples < STALL_SAMPLES && g_reports < STALL_MAX_REPORTS) {
            uint64_t since = armTicksToNs(now - g_first_frame);
            if (since >= k_sample_ns[g_samples]) {
                O2N_INFO("stall: sample %u, %lu s after the game's first frame: it presents (%u frames since game entry, %u in the last 5 s); report %u",
                         g_samples + 1u, (unsigned long)(since / 1000000000ull),
                         f - g_base_frames, 0u, g_reports + 1u);
                report();
                g_samples++;
                g_reports++;
            }
        }
        return;
    }
    if (f == g_base_frames || g_reports >= STALL_MAX_REPORTS || g_reports_this_stall >= 2u)
        return;
    uint64_t idle = armTicksToNs(now - g_last_change);
    if (idle >= STALL_FIRST_NS + STALL_AGAIN_NS * g_reports_this_stall) {
        O2N_INFO("stall: no frame presented for %lu s (%u frames since game entry); report %u",
                 (unsigned long)(idle / 1000000000ull),
                 f - g_base_frames, g_reports + 1u);
        report();
        g_reports_this_stall++;
        g_reports++;
    }
}

static bool snap_waiting(const Snap *s) {
    if ((s->word & A64_SVC_MASK) != A64_SVC_OP) return false;
    uint32_t num = (s->word >> 5) & 0xFFFFu;
    return num == 0x0B || num == 0x18 || num == 0x1A ||
           num == 0x1C || num == 0x34 || num == 0x43;
}

static void gap_sample(uint32_t gap, uint64_t ms, uint32_t frame) {
    uint64_t t0 = armGetSystemTick();
    uint32_t count = 0;
    Handle svc_h = o2n_gfx_service_handle();
    bool has_svc = false;
    if (svc_h) {
        g_snaps[count++].handle = svc_h;
        has_svc = true;
    }
    uint32_t handles[O2N_GATE_MAX_THREADS];
    uint32_t ng = o2n_gate_threads(handles, O2N_GATE_MAX_THREADS);
    for (uint32_t i = 0; i < ng && count < STALL_THREADS; i++)
        g_snaps[count++].handle = handles[i];

    g_ndumps = STALL_DUMPS;
    o2n_pause_lock();
    for (uint32_t i = 0; i < count; i++) snap_thread(&g_snaps[i]);
    o2n_pause_unlock();

    uint64_t took_us = armTicksToNs(armGetSystemTick() - t0) / 1000ull;
    uint32_t busy = 0, sleeping = 0;
    uint32_t start = has_svc ? 1u : 0u;
    for (uint32_t i = start; i < count; i++) {
        if (R_SUCCEEDED(g_snaps[i].rc) && !snap_waiting(&g_snaps[i])) busy++;
        if (g_snaps[i].word == A64_SVC_SLEEP) sleeping++;
    }
    O2N_INFO("stall: freeze sample: gap %u, no new frame for %lu ms after frame %u (uptime %lu ms); of %u game threads %u busy (not parked in a wait), %u in SleepThread; the snapshots took %lu us",
             gap, (unsigned long)ms, frame,
             (unsigned long)(armTicksToNs(armGetSystemTick()) / 1000000ull),
             ng, busy, sleeping, (unsigned long)took_us);

    uint64_t ptid = __atomic_load_n(&g_o2n_gfx.present_tid, __ATOMIC_RELAXED);
    uint32_t shown = 0;
    for (uint32_t i = 0; i < count && shown < GAP_THREADS_SHOWN; i++) {
        bool is_svc = has_svc && i == 0;
        bool is_main = g_main_tid && g_snaps[i].tid == g_main_tid;
        bool is_pres = ptid && g_snaps[i].tid == ptid;
        bool is_busy = R_SUCCEEDED(g_snaps[i].rc) && !snap_waiting(&g_snaps[i]);
        if (!is_svc && !is_main && !is_pres && !is_busy) continue;
        log_snap(&g_snaps[i], is_svc ? "service" : (is_main ? "main" : (is_pres ? "present" : "game")));
        shown++;
    }
    o2n_logfile_pump();
}

static uint32_t prof_cat(uint64_t pc, const uint64_t *ret, uint32_t nret) {
    uint64_t tab = (uint64_t)(uintptr_t)&o2n_svc_table;
    if (pc >= tab && pc < tab + O2N_SVC_TABLE_BYTES) {
        uint32_t n = (uint32_t)((pc - tab) / 8ull);
        if (n < 0x80u) g_prof_svc_n[n]++;
        return PCAT_SVC;
    }
    uint64_t self_s = (uint64_t)(uintptr_t)g_o2n_self_start;
    uint64_t self_e = (uint64_t)(uintptr_t)g_o2n_self_end;
    if (pc >= self_s && pc < self_e) {
        uint64_t tret = (uint64_t)(uintptr_t)&o2n_svc_trampoline_ret;
        for (uint32_t i = 0; i < nret; i++) {
            if (ret[i] == tret) return PCAT_GATE;
        }
        return PCAT_RUNTIME;
    }
    for (uint32_t i = 0; i < g_o2n_gate.module_count; i++) {
        const O2nGateModule *m = &g_o2n_gate.modules[i];
        if (pc >= m->start && pc < m->end)
            return strncmp(m->name, "sdk", 3) == 0 ? PCAT_SDK : PCAT_GAME;
    }
    for (uint32_t i = 0; i < g_o2n_gate.hidden_count; i++) {
        if (pc >= g_o2n_gate.hidden[i].start && pc < g_o2n_gate.hidden[i].end)
            return PCAT_GAME;
    }
    if (pc >= g_o2n_gate.cave_start && pc < g_o2n_gate.cave_end)
        return PCAT_GAME;
    return PCAT_OTHER;
}

static void prof_cat_line(void) {
    uint32_t total = 0;
    for (int i = 0; i < PCAT_N; i++) total += g_prof_cat[i];
    if (!total) return;
    char top[128];
    top[0] = '\0';
    size_t pos = 0;
    bool used[0x80];
    memset(used, 0, sizeof(used));
    for (int k = 0; k < 4; k++) {
        uint32_t best = 0, bn = 0;
        for (uint32_t n = 0; n < 0x80u; n++) {
            if (!used[n] && g_prof_svc_n[n] > bn) {
                bn = g_prof_svc_n[n];
                best = n;
            }
        }
        if (!bn) break;
        used[best] = true;
        pos += (size_t)o2n_snprintf(top + pos, sizeof(top) - pos,
                                    pos ? " %02x:%u" : "%02x:%u", best, bn);
    }
    O2N_INFO("stall: freeze profile %u, all %u samples of its threads: at an SVC %u%% (%s), in the call gate %u%%, elsewhere in the runtime %u%% (the NVN recorder and the like), in the SDK %u%%, in the game %u%%, elsewhere %u%%",
             g_prof_freezes, total,
             g_prof_cat[PCAT_SVC] * 100u / total, pos ? top : "none",
             g_prof_cat[PCAT_GATE] * 100u / total,
             g_prof_cat[PCAT_RUNTIME] * 100u / total,
             g_prof_cat[PCAT_SDK] * 100u / total,
             g_prof_cat[PCAT_GAME] * 100u / total,
             g_prof_cat[PCAT_OTHER] * 100u / total);
}

static void slot_add(ProfSlot *tab, uint32_t slots, uint32_t *lost,
                     uint8_t t, uint8_t kind, uint64_t addr) {
    uint64_t h = ((addr >> 2) ^ ((uint64_t)t << 56) ^ ((uint64_t)kind << 59))
                 * 0x9E3779B97F4A7C15ull;
    uint32_t mask = slots - 1u;
    uint32_t idx = (uint32_t)(h >> 40) & mask;
    for (uint32_t p = 0; p < 32u; p++) {
        ProfSlot *sl = &tab[(idx + p) & mask];
        if (!sl->n) {
            sl->addr = addr;
            sl->t = t;
            sl->kind = kind;
            sl->n = 1;
            return;
        }
        if (sl->addr == addr && sl->t == t && sl->kind == kind) {
            sl->n++;
            return;
        }
    }
    (*lost)++;
}

static bool prof_line(const ProfSlot *tab, uint32_t slots, uint8_t t, uint8_t kind,
                      uint32_t skip, uint32_t most, uint32_t total, const char *what) {
    if (!total) return false;
    char line[256];
    size_t pos = 0;
    uint32_t seen = 0, shown = 0;
    for (uint32_t i = 0; i < slots && tab[i].n && shown < most; i++) {
        if (tab[i].t != t || tab[i].kind != kind) continue;
        if (seen++ < skip) continue;
        char d[64];
        o2n_gate_describe(tab[i].addr, d, sizeof(d));
        uint32_t tenths = (uint32_t)((uint64_t)tab[i].n * 1000ull / total);
        int w = o2n_snprintf(line + pos, sizeof(line) - pos,
                             pos ? ", %s %u.%u%%" : "%s %u.%u%%",
                             d, tenths / 10u, tenths % 10u);
        if (w <= 0 || pos + (size_t)w >= sizeof(line)) break;
        pos += (size_t)w;
        shown++;
    }
    if (!shown) return false;
    O2N_INFO("stall:   %s: %s", what, line);
    return true;
}

static void prof_sample(uint32_t t) {
    Handle h = g_prof_handle[t];
    if (!h) return;
    u64 tid = 0;
    if (R_FAILED(svcGetThreadId(&tid, h)) || tid != g_prof_tid[t]) {
        g_prof_handle[t] = 0;
        return;
    }
    if (R_FAILED(svcSetThreadActivity(h, ThreadActivity_Paused))) {
        g_prof_failed++;
        return;
    }
    u64 cpu = 0;
    if (R_SUCCEEDED(svcGetInfo(&cpu, InfoType_ThreadTickCount, h, UINT64_MAX))) {
        uint64_t now = armGetSystemTick();
        if (g_prof_seen[t] == g_prof_period && cpu >= g_prof_cpu0[t]) {
            g_prof_cpu[t] += cpu - g_prof_cpu0[t];
            g_prof_wall[t] += now - g_prof_tick0[t];
        }
        g_prof_cpu0[t] = cpu;
        g_prof_tick0[t] = now;
        g_prof_seen[t] = g_prof_period;
    }
    ThreadContext ctx;
    memset(&ctx, 0, sizeof(ctx));
    Result rc = svcGetThreadContext3(&ctx, h);
    uint64_t ret[PROF_DEPTH];
    uint32_t nret = 0;
    if (R_SUCCEEDED(rc)) {
        ret[nret++] = ctx.lr;
        nret += frame_walk(ctx.fp, ret + 1, PROF_DEPTH - 1u);
    }
    svcSetThreadActivity(h, ThreadActivity_Runnable);
    if (R_FAILED(rc)) {
        g_prof_failed++;
        return;
    }
    g_prof_samples[t]++;
    uint32_t cat = prof_cat(ctx.pc.x, ret, nret);
    g_prof_cat[cat]++;
    slot_add(g_prof, PROF_SLOTS, &g_prof_lost, (uint8_t)t, 0, ctx.pc.x & ~63ull);
    slot_add(g_prof, PROF_SLOTS, &g_prof_lost, (uint8_t)t, PROF_EXACT, ctx.pc.x);
    for (uint32_t i = 0; i < nret; i++) {
        if (ret[i])
            slot_add(g_prof, PROF_SLOTS, &g_prof_lost, (uint8_t)t, (uint8_t)(1u + i), ret[i]);
    }
}

static void prof_start(uint32_t frame, uint64_t ms) {
    bool fresh = !g_prof_open;
    if (fresh) {
        memset(g_prof, 0, sizeof(g_prof));
        memset(g_prof_handle, 0, sizeof(g_prof_handle));
        memset(g_prof_tid, 0, sizeof(g_prof_tid));
        memset(g_prof_samples, 0, sizeof(g_prof_samples));
        memset(g_prof_seen, 0, sizeof(g_prof_seen));
        memset(g_prof_cpu, 0, sizeof(g_prof_cpu));
        memset(g_prof_wall, 0, sizeof(g_prof_wall));
        memset(g_prof_cat, 0, sizeof(g_prof_cat));
        memset(g_prof_svc_n, 0, sizeof(g_prof_svc_n));
        g_prof_nthreads = 0;
        g_prof_lost = 0;
        g_prof_failed = 0;
        g_prof_ticks = 0;
        g_prof_ms = 0;
        g_prof_long = 0;
        g_prof_from_ms = ms;
        g_prof_frame = frame;
    }

    uint32_t handles[O2N_GATE_MAX_THREADS];
    uint32_t ng = o2n_gate_threads(handles, O2N_GATE_MAX_THREADS);
    uint32_t busy = 0;
    o2n_pause_lock();
    for (uint32_t i = 0; i < ng; i++) {
        Snap s;
        memset(&s, 0, sizeof(s));
        s.handle = handles[i];
        snap_thread(&s);
        if (R_FAILED(s.rc) || snap_waiting(&s)) continue;
        busy++;
        int found = -1;
        for (uint32_t t = 0; t < g_prof_nthreads; t++) {
            if (g_prof_tid[t] == s.tid) {
                g_prof_handle[t] = s.handle;
                found = (int)t;
                break;
            }
        }
        if (found < 0 && g_prof_nthreads < PROF_THREADS) {
            g_prof_tid[g_prof_nthreads] = s.tid;
            g_prof_handle[g_prof_nthreads] = s.handle;
            g_prof_nthreads++;
        }
    }
    o2n_pause_unlock();

    g_prof_on = busy > 0;
    if (g_prof_on) {
        if (fresh) {
            g_prof_open = true;
            g_prof_freezes++;
        }
        g_prof_long++;
        g_prof_period++;
        g_prof_start = armGetSystemTick();
    }
}

static void prof_stop(uint32_t f) {
    g_prof_on = false;
    g_prof_ms += armTicksToNs(armGetSystemTick() - g_prof_start) / 1000000ull;
    g_prof_end = f;
}

static int prof_cmp(const void *a, const void *b) {
    const ProfSlot *x = (const ProfSlot *)a;
    const ProfSlot *y = (const ProfSlot *)b;
    if (x->n > y->n) return -1;
    if (x->n < y->n) return 1;
    return 0;
}

static void prof_report(uint32_t frame) {
    (void)frame;
    g_prof_open = false;
    qsort(g_prof, PROF_SLOTS, sizeof(ProfSlot), prof_cmp);
    prof_cat_line();
    for (uint32_t t = 0; t < g_prof_nthreads; t++) {
        if (!g_prof_samples[t]) continue;
        O2N_INFO("stall: freeze profile %u (no frame after frame %u, until frame %u; %u long frame(s) of %lu ms or more): thread %lu, %u samples in %lu ms (every %lu ms from %lu ms into the first freeze; %u lost, %u not readable)",
                 g_prof_freezes, g_prof_frame - g_base_frames, g_prof_end - g_base_frames,
                 g_prof_long, (unsigned long)PROF_FROM_MS,
                 (unsigned long)g_prof_tid[t], g_prof_samples[t],
                 (unsigned long)g_prof_ms,
                 (unsigned long)(PROF_EVERY_NS / 1000000ull),
                 (unsigned long)g_prof_from_ms, g_prof_lost, g_prof_failed);
        if (g_prof_wall[t]) {
            uint64_t cms = armTicksToNs(g_prof_cpu[t]) / 1000000ull;
            uint64_t wms = armTicksToNs(g_prof_wall[t]) / 1000000ull;
            O2N_INFO("stall:   cpu %lu ms of %lu ms wall (%lu%%)",
                     (unsigned long)cms, (unsigned long)wms,
                     (unsigned long)(g_prof_cpu[t] * 100ull / g_prof_wall[t]));
        }
        prof_line(g_prof, PROF_SLOTS, (uint8_t)t, 0, 0, PROF_SHOWN_PC, g_prof_samples[t], "pc (64B)");
        prof_line(g_prof, PROF_SLOTS, (uint8_t)t, PROF_EXACT, 0, PROF_SHOWN_PC, g_prof_samples[t], "pc (exact)");
        prof_line(g_prof, PROF_SLOTS, (uint8_t)t, 1, 0, PROF_SHOWN_RET, g_prof_samples[t], "lr");
        for (uint32_t d = 1; d < PROF_DEPTH; d++) {
            char lbl[16];
            o2n_snprintf(lbl, sizeof(lbl), "frame %u", d);
            prof_line(g_prof, PROF_SLOTS, (uint8_t)t, (uint8_t)(1u + d), 0,
                      PROF_SHOWN_RET, g_prof_samples[t], lbl);
        }
    }
    memset(g_prof, 0, sizeof(g_prof));
    o2n_logfile_pump();
}

static void prof_tick(void) {
    if (!g_prof_on || g_prof_ticks >= PROF_MAX_SAMPLES) return;
    g_prof_ticks++;
    o2n_pause_lock();
    for (uint32_t t = 0; t < g_prof_nthreads; t++) prof_sample(t);
    o2n_pause_unlock();
}

static void play_mod(uint32_t t, uint64_t pc) {
    char desc[64];
    o2n_gate_describe(pc, desc, sizeof(desc));
    size_t len = strcspn(desc, "+");
    if (len > 11) len = 11;
    char name[12];
    memcpy(name, desc, len);
    name[len] = '\0';
    for (uint32_t i = 0; i < PLAY_MODS; i++) {
        if (!g_play_mod[t][i][0]) {
            memcpy(g_play_mod[t][i], name, len + 1);
            g_play_mod_n[t][i] = 1;
            return;
        }
        if (strcmp(g_play_mod[t][i], name) == 0) {
            g_play_mod_n[t][i]++;
            return;
        }
    }
    g_play_mod_other[t]++;
}

static uint64_t play_cpu(Handle h) {
    if (!h) return 0;
    u64 cpu = 0;
    if (R_FAILED(svcGetInfo(&cpu, InfoType_ThreadTickCount, h, UINT64_MAX)))
        return 0;
    return cpu;
}

static void play_sample(uint32_t t, Handle h) {
    if (!h) return;
    if (R_FAILED(svcSetThreadActivity(h, ThreadActivity_Paused))) {
        g_play_failed++;
        return;
    }
    ThreadContext ctx;
    memset(&ctx, 0, sizeof(ctx));
    Result rc = svcGetThreadContext3(&ctx, h);
    uint32_t word = 0;
    uint64_t ret[PROF_DEPTH];
    uint32_t nret = 0;
    if (R_SUCCEEDED(rc)) {
        if (!(ctx.pc.x & 3ull) && o2n_gate_readable(ctx.pc.x, 4))
            word = *(volatile const uint32_t *)(uintptr_t)ctx.pc.x;
        ret[nret++] = ctx.lr;
        nret += frame_walk(ctx.fp, ret + 1, PROF_DEPTH - 1u);
    }
    svcSetThreadActivity(h, ThreadActivity_Runnable);
    if (R_FAILED(rc)) {
        g_play_failed++;
        return;
    }
    g_play_samples[t]++;
    if ((word & A64_SVC_MASK) == A64_SVC_OP) {
        uint32_t n = (word >> 5) & 0xFFFFu;
        g_play_at_svc[t]++;
        g_play_svc[t][n < PLAY_SVCS ? n : 0]++;
        for (uint32_t i = 0; i < nret; i++) {
            if (ret[i])
                slot_add(g_play, PLAY_SLOTS, &g_play_lost, (uint8_t)t,
                         (uint8_t)(PLAY_SVC_RET + i), ret[i]);
        }
    } else {
        play_mod(t, ctx.pc.x);
        slot_add(g_play, PLAY_SLOTS, &g_play_lost, (uint8_t)t, PLAY_REGION, ctx.pc.x & ~1023ull);
        slot_add(g_play, PLAY_SLOTS, &g_play_lost, (uint8_t)t, 0, ctx.pc.x & ~63ull);
        slot_add(g_play, PLAY_SLOTS, &g_play_lost, (uint8_t)t, PROF_EXACT, ctx.pc.x);
        for (uint32_t i = 0; i < nret; i++) {
            if (ret[i])
                slot_add(g_play, PLAY_SLOTS, &g_play_lost, (uint8_t)t, (uint8_t)(1u + i), ret[i]);
        }
    }
}

static Handle play_handle(uint32_t t) {
    if (t == 0) return o2n_gfx_service_handle();
    if (t == 1) return g_play_game;
    return g_play_busy[t];
}

static void play_file(uint32_t from, uint32_t to) {
    if (o2n_log_get_level() == O2N_LOG_OFF) return;
    char path[O2N_PATH_MAX];
    o2n_snprintf(path, sizeof(path), "%s/%s", o2n_log_dir(), PLAY_NAME);
    FILE *fp = fopen(path, g_play_file_started ? "a" : "w");
    if (!fp) return;
    g_play_file_started = true;
    for (uint32_t t = 0; t < PLAY_THREADS; t++) {
        if (!g_play_samples[t]) continue;
        uint64_t tid = 0;
        Handle h = play_handle(t);
        if (h) svcGetThreadId(&tid, h);
        fprintf(fp, "window frames %u-%u thread %u samples %u at_svc %u tid %lu\n",
                from, to, t, g_play_samples[t], g_play_at_svc[t], (unsigned long)tid);
        for (uint32_t i = 0; i < PLAY_SLOTS && g_play[i].n; i++) {
            if (g_play[i].t != t || g_play[i].kind != 0) continue;
            char d[64];
            o2n_gate_describe(g_play[i].addr, d, sizeof(d));
            fprintf(fp, "%s %u\n", d, g_play[i].n);
        }
    }
    fclose(fp);
}

static void play_mod_line(uint32_t t) {
    uint32_t tot = g_play_mod_other[t];
    for (uint32_t i = 0; i < PLAY_MODS; i++) tot += g_play_mod_n[t][i];
    if (!tot) return;
    char line[200];
    size_t pos = 0;
    bool used[PLAY_MODS];
    memset(used, 0, sizeof(used));
    for (uint32_t k = 0; k < PLAY_MODS; k++) {
        int best = -1;
        uint32_t bn = 0;
        for (uint32_t i = 0; i < PLAY_MODS; i++) {
            if (!used[i] && g_play_mod[t][i][0] && g_play_mod_n[t][i] > bn) {
                bn = g_play_mod_n[t][i];
                best = (int)i;
            }
        }
        if (best < 0) break;
        used[best] = true;
        pos += (size_t)o2n_snprintf(line + pos, sizeof(line) - pos,
                                    pos ? ", %s %u%%" : "%s %u%%",
                                    g_play_mod[t][best], bn * 100u / tot);
    }
    if (g_play_mod_other[t]) {
        o2n_snprintf(line + pos, sizeof(line) - pos,
                     pos ? ", other %u%%" : "other %u%%",
                     g_play_mod_other[t] * 100u / tot);
    }
    O2N_INFO("stall:   modules (non-SVC): %s", line);
}

static void play_report(uint32_t from, uint32_t to) {
    uint64_t wall = armGetSystemTick() - g_play_tick0;
    qsort(g_play, PLAY_SLOTS, sizeof(ProfSlot), prof_cmp);
    for (uint32_t t = 0; t < PLAY_THREADS; t++) {
        if (!g_play_samples[t]) continue;
        Handle h = play_handle(t);
        uint64_t cpu = play_cpu(h);
        uint32_t pct = (wall && cpu >= g_play_cpu0[t])
                       ? (uint32_t)((cpu - g_play_cpu0[t]) * 100ull / wall) : 0;
        char svcs[128];
        svcs[0] = '\0';
        size_t pos = 0;
        bool used[PLAY_SVCS];
        memset(used, 0, sizeof(used));
        for (int k = 0; k < 4; k++) {
            uint32_t best = 0, bn = 0;
            for (uint32_t n = 0; n < PLAY_SVCS; n++) {
                if (!used[n] && g_play_svc[t][n] > bn) {
                    bn = g_play_svc[t][n];
                    best = n;
                }
            }
            if (!bn) break;
            used[best] = true;
            pos += (size_t)o2n_snprintf(svcs + pos, sizeof(svcs) - pos,
                                        pos ? " %02x:%u" : "%02x:%u", best, bn);
        }
        char who[32];
        if (t == 0) o2n_strlcpy(who, "service", sizeof(who));
        else if (t == 1) o2n_strlcpy(who, "present", sizeof(who));
        else o2n_snprintf(who, sizeof(who), "busy %lu", (unsigned long)g_play_busy_tid[t]);
        uint32_t svc_pct = g_play_at_svc[t] * 100u / g_play_samples[t];
        O2N_INFO("stall: play profile, frames %u-%u: %s ran %u%% of the time; %u samples every %lu ms, %u%% at an SVC (%s; 0: number 0x%x or more); %u lost, %u not readable",
                 from, to, who, pct, g_play_samples[t],
                 (unsigned long)(PROF_EVERY_NS / 1000000ull),
                 svc_pct, pos ? svcs : "none", PLAY_SVCS, g_play_lost, g_play_failed);
        play_mod_line(t);
        prof_line(g_play, PLAY_SLOTS, (uint8_t)t, PLAY_REGION, 0, 10, g_play_samples[t], "region (1K)");
        prof_line(g_play, PLAY_SLOTS, (uint8_t)t, PLAY_REGION, 10, 10, g_play_samples[t], "region (1K +10)");
        prof_line(g_play, PLAY_SLOTS, (uint8_t)t, 0, 0, 10, g_play_samples[t], "pc (64B)");
        prof_line(g_play, PLAY_SLOTS, (uint8_t)t, 0, 10, 10, g_play_samples[t], "pc (64B +10)");
        prof_line(g_play, PLAY_SLOTS, (uint8_t)t, PROF_EXACT, 0, 10, g_play_samples[t], "pc (exact)");
        prof_line(g_play, PLAY_SLOTS, (uint8_t)t, 1, 0, 10, g_play_samples[t], "lr");
        for (uint32_t d = 1; d < 4; d++) {
            char lbl[16];
            o2n_snprintf(lbl, sizeof(lbl), "frame %u", d);
            prof_line(g_play, PLAY_SLOTS, (uint8_t)t, (uint8_t)(1u + d), 0, 8, g_play_samples[t], lbl);
        }
        prof_line(g_play, PLAY_SLOTS, (uint8_t)t, PLAY_SVC_RET, 0, 8, g_play_samples[t], "svc lr");
        for (uint32_t d = 1; d < PROF_DEPTH; d++) {
            char lbl[16];
            o2n_snprintf(lbl, sizeof(lbl), "svc frame %u", d);
            prof_line(g_play, PLAY_SLOTS, (uint8_t)t, (uint8_t)(PLAY_SVC_RET + d), 0, 8, g_play_samples[t], lbl);
        }
    }
    play_file(from, to);
    o2n_logfile_pump();
}

static void play_pick_busy(void) {
    for (uint32_t t = 2; t < PLAY_THREADS; t++) {
        g_play_busy[t] = 0;
        g_play_busy_tid[t] = 0;
    }
    uint32_t handles[O2N_GATE_MAX_THREADS];
    uint32_t ng = o2n_gate_threads(handles, O2N_GATE_MAX_THREADS);
    o2n_cpu_begin(&g_play_seen);
    O2nTopItem top[PLAY_BUSY];
    memset(top, 0, sizeof(top));
    uint32_t have = 0;
    for (uint32_t i = 0; i < ng; i++) {
        u64 tid = 0;
        if (R_FAILED(svcGetThreadId(&tid, handles[i])) || tid == g_play_game_tid)
            continue;
        uint64_t cpu = play_cpu(handles[i]);
        uint64_t delta = o2n_cpu_delta(&g_play_seen, tid, cpu);
        o2n_top_add(top, PLAY_BUSY, &have, tid, delta, handles[i]);
    }
    for (uint32_t k = 0; k < PLAY_BUSY; k++) {
        if (!top[k].id) continue;
        g_play_busy_tid[2u + k] = top[k].id;
        g_play_busy[2u + k] = (uint32_t)top[k].extra;
    }
}

static void play_begin(uint32_t f) {
    memset(g_play, 0, sizeof(g_play));
    memset(g_play_samples, 0, sizeof(g_play_samples));
    memset(g_play_at_svc, 0, sizeof(g_play_at_svc));
    memset(g_play_svc, 0, sizeof(g_play_svc));
    memset(g_play_mod, 0, sizeof(g_play_mod));
    memset(g_play_mod_n, 0, sizeof(g_play_mod_n));
    memset(g_play_mod_other, 0, sizeof(g_play_mod_other));
    g_play_lost = 0;
    g_play_failed = 0;
    g_play_from = f;
    play_pick_busy();
    g_play_tick0 = armGetSystemTick();
    for (uint32_t t = 0; t < PLAY_THREADS; t++)
        g_play_cpu0[t] = play_cpu(play_handle(t));
    g_play_started = true;
}

static bool play_busy_ok(uint32_t t) {
    if (!g_play_busy[t]) return false;
    u64 tid = 0;
    if (R_FAILED(svcGetThreadId(&tid, g_play_busy[t])) || tid != g_play_busy_tid[t]) {
        g_play_busy[t] = 0;
        return false;
    }
    return true;
}

static void play_find_game(void) {
    uint64_t ptid = __atomic_load_n(&g_o2n_gfx.present_tid, __ATOMIC_RELAXED);
    if (!ptid) {
        g_play_game = 0;
        g_play_game_tid = 0;
        return;
    }
    if (ptid == g_play_game_tid && g_play_game) {
        u64 cur = 0;
        if (R_SUCCEEDED(svcGetThreadId(&cur, g_play_game)) && cur == ptid) return;
    }
    uint32_t handles[O2N_GATE_MAX_THREADS];
    uint32_t ng = o2n_gate_threads(handles, O2N_GATE_MAX_THREADS);
    for (uint32_t i = 0; i < ng; i++) {
        u64 tid = 0;
        if (R_SUCCEEDED(svcGetThreadId(&tid, handles[i])) && tid == ptid) {
            g_play_game = handles[i];
            g_play_game_tid = ptid;
            g_play_cpu0[1] = play_cpu(g_play_game);
            return;
        }
    }
    g_play_game = 0;
    g_play_game_tid = 0;
}

static void play_tick(uint32_t f) {
    if (!g_o2n_gfx.diagnostics) return;
    if (!g_play_started) {
        play_begin(f);
    } else if (f - g_play_from >= PLAY_FRAMES) {
        play_report(g_play_from - g_base_frames, f - g_base_frames);
        play_begin(f);
    }
    play_find_game();
    o2n_pause_lock();
    play_sample(0, o2n_gfx_service_handle());
    if (g_play_game) play_sample(1, g_play_game);
    for (uint32_t t = 2; t < PLAY_THREADS; t++) {
        if (play_busy_ok(t)) play_sample(t, g_play_busy[t]);
    }
    o2n_pause_unlock();
}

/* Starvation relief */
static uint64_t relief_cpu(Handle h) {
    u64 c = 0;
    if (R_FAILED(svcGetInfo(&c, InfoType_ThreadTickCount, h, UINT64_MAX)))
        return UINT64_MAX;
    return c;
}

static uint32_t relief_look(const uint32_t *h, uint32_t n, uint64_t pause_ns) {
    static uint32_t held[O2N_GATE_MAX_THREADS];
    static uint64_t cpu[O2N_GATE_MAX_THREADS];
    if (n > O2N_GATE_MAX_THREADS) n = O2N_GATE_MAX_THREADS;
    uint64_t now = armGetSystemTick();
    uint64_t span = g_rl_at ? (now - g_rl_at) : 0;
    uint32_t holds = 0;
    for (uint32_t i = 0; i < n; i++) {
        cpu[i] = relief_cpu(h[i]);
        if (!span || cpu[i] == UINT64_MAX) continue;
        for (uint32_t j = 0; j < g_rl_n; j++) {
            if (g_rl_handle[j] != h[i] || g_rl_cpu[j] == UINT64_MAX) continue;
            if (cpu[i] >= g_rl_cpu[j] && (cpu[i] - g_rl_cpu[j]) * 4ull >= span * 3ull) {
                held[holds++] = h[i];
            }
            break;
        }
    }
    if (holds > 0) {
        static uint32_t paused[O2N_GATE_MAX_THREADS];
        uint32_t np = 0;
        o2n_pause_lock();
        for (uint32_t i = 0; i < holds; i++) {
            if (R_SUCCEEDED(svcSetThreadActivity(held[i], ThreadActivity_Paused)))
                paused[np++] = held[i];
        }
        svcSleepThread((s64)pause_ns);
        for (uint32_t i = 0; i < np; i++)
            svcSetThreadActivity(paused[i], ThreadActivity_Runnable);
        o2n_pause_unlock();
        for (uint32_t i = 0; i < n; i++) cpu[i] = relief_cpu(h[i]);
    }
    for (uint32_t i = 0; i < n; i++) {
        g_rl_handle[i] = h[i];
        g_rl_cpu[i] = cpu[i];
    }
    g_rl_n = n;
    g_rl_at = holds ? armGetSystemTick() : now;
    return holds;
}

static void relief_tick(uint64_t ms) {
    uint64_t now = armGetSystemTick();
    if (g_rl_at && armTicksToNs(now - g_rl_at) < RELIEF_EVERY_NS) return;
    uint32_t handles[O2N_GATE_MAX_THREADS];
    uint32_t ng = o2n_gate_threads(handles, O2N_GATE_MAX_THREADS);
    uint32_t grow = g_rl_run / RELIEF_GROW_AFTER;
    uint64_t pause = grow < 3u ? (RELIEF_PAUSE_NS << grow) : RELIEF_PAUSE_MAX_NS;
    if (pause > RELIEF_PAUSE_MAX_NS) pause = RELIEF_PAUSE_MAX_NS;
    uint32_t holds = relief_look(handles, ng, pause);
    if (!holds) return;
    g_rl_run++;
    __atomic_fetch_add(&g_rl_pauses, 1, __ATOMIC_RELAXED);
    if (!g_rl_told) {
        g_rl_told = true;
        g_rl_frames++;
        if (g_rl_lines < RELIEF_LINES) {
            g_rl_lines++;
            O2N_INFO("stall: no frame for %lu ms and %u game thread(s) kept their cores: paused for %u ms after every %u from here on (up to %u ms while it lasts), so that the threads below them run (frame %lu of the run that needed it)",
                     (unsigned long)ms, holds,
                     (unsigned int)(pause / 1000000ull),
                     (unsigned int)(RELIEF_EVERY_NS / 1000000ull),
                     (unsigned int)(RELIEF_PAUSE_MAX_NS / 1000000ull),
                     (unsigned long)g_rl_frames);
        }
    }
}

static void relief_main(void *arg) {
    (void)arg;
    uint32_t last_f = 0;
    uint64_t since = armGetSystemTick();
    while (__atomic_load_n(&g_o2n_stop.reason, __ATOMIC_ACQUIRE) == O2N_STOP_NONE) {
        svcSleepThread((s64)RELIEF_EVERY_NS);
        if (!__atomic_load_n(&g_armed, __ATOMIC_ACQUIRE)) continue;
        uint32_t f = __atomic_load_n(&g_o2n_gfx.frames, __ATOMIC_RELAXED);
        if (f != last_f || f == g_base_frames) {
            last_f = f;
            since = armGetSystemTick();
            g_rl_at = 0;
            g_rl_run = 0;
            g_rl_told = false;
            continue;
        }
        uint64_t ms = armTicksToNs(armGetSystemTick() - since) / 1000000ull;
        if (ms >= RELIEF_FIRST_LOOK_MS) relief_tick(ms);
    }
}

void o2n_stall_relief_start(int prio) {
    Result rc = threadCreate(&g_rl_thread, relief_main, NULL, NULL, 0x4000, prio, -2);
    if (R_FAILED(rc))
        rc = threadCreate(&g_rl_thread, relief_main, NULL, NULL, 0x4000, prio + 2, -2);
    if (R_FAILED(rc)) {
        O2N_ERR("stall: starvation relief threadCreate failed (rc 0x%x)", rc);
        return;
    }
    svcSetThreadCoreMask(g_rl_thread.handle, -3, 0x7);
    rc = threadStart(&g_rl_thread);
    if (R_FAILED(rc)) {
        O2N_ERR("stall: starvation relief threadStart failed (rc 0x%x)", rc);
        threadClose(&g_rl_thread);
        return;
    }
    o2n_gate_note_own_thread("relief", g_rl_thread.handle);
    O2N_INFO("stall: starvation relief thread started");
}

static void test_spin(void *arg) {
    (void)arg;
    while (!__atomic_load_n(&g_rl_flag, __ATOMIC_ACQUIRE)) {}
}

static void test_set(void *arg) {
    (void)arg;
    __atomic_store_n(&g_rl_flag, 1u, __ATOMIC_RELEASE);
}

void o2n_stall_relief_self_test(void) {
    s32 prio = 0;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    __atomic_store_n(&g_rl_flag, 0u, __ATOMIC_RELEASE);
    Thread spin, set;
    memset(&spin, 0, sizeof(spin));
    memset(&set, 0, sizeof(set));
    if (R_FAILED(threadCreate(&spin, test_spin, NULL, NULL, 0x2000, prio + 1, 2)) ||
        R_FAILED(threadCreate(&set, test_set, NULL, NULL, 0x2000, prio + 2, 2))) {
        O2N_ERR("self-test: starvation relief: could not create test threads");
        return;
    }
    threadStart(&spin);
    threadStart(&set);
    svcSleepThread(10000000ll);
    bool starved = !__atomic_load_n(&g_rl_flag, __ATOMIC_ACQUIRE);
    uint64_t t0 = armGetSystemTick();
    uint32_t looks = 0, pauses = 0;
    g_rl_at = 0;
    g_rl_n = 0;
    for (; looks < 50u && !__atomic_load_n(&g_rl_flag, __ATOMIC_ACQUIRE); looks++) {
        uint32_t h = spin.handle;
        if (relief_look(&h, 1, RELIEF_PAUSE_NS)) pauses++;
        svcSleepThread((s64)RELIEF_EVERY_NS);
    }
    uint64_t waited_ms = armTicksToNs(armGetSystemTick() - t0) / 1000000ull;
    bool ran = __atomic_load_n(&g_rl_flag, __ATOMIC_ACQUIRE) != 0;
    threadWaitForExit(&spin);
    threadWaitForExit(&set);
    threadClose(&spin);
    threadClose(&set);
    g_rl_at = 0;
    g_rl_n = 0;
    if (ran && pauses && starved) {
        O2N_INFO("self-test: starvation relief: a thread below a spinning one on its core did not run in 10 ms, and ran %lu ms after the looks began (%u looks, %u pauses)",
                 (unsigned long)waited_ms, looks, pauses);
    } else {
        O2N_ERR("self-test: starvation relief failed (starved=%d ran=%d looks=%u pauses=%u)",
                (int)starved, (int)ran, looks, pauses);
    }
}

uint64_t o2n_stall_relief_pauses(void) {
    return __atomic_load_n(&g_rl_pauses, __ATOMIC_RELAXED);
}

uint64_t o2n_stall_wait_ns(void) {
    if ((g_prof_on && g_prof_ticks < PROF_MAX_SAMPLES) ||
        (g_armed && g_o2n_gfx.diagnostics))
        return PROF_EVERY_NS;
    return 100ull * 1000000ull;
}

void o2n_stall_gap_tick(void) {
    if (!__atomic_load_n(&g_armed, __ATOMIC_ACQUIRE)) return;
    uint32_t f = __atomic_load_n(&g_o2n_gfx.frames, __ATOMIC_RELAXED);
    uint64_t now = armGetSystemTick();

    if (g_prof_on && f != g_gap_frames) prof_stop(f);
    if (g_prof_open && !g_prof_on && f - g_prof_end >= PROF_JOIN_FRAMES) prof_report(f);

    uint64_t ms = g_gap_since ? armTicksToNs(now - g_gap_since) / 1000000ull : 0;
    if (f != g_base_frames && ms < PROF_FROM_MS) play_tick(f);

    if (f != g_gap_frames || f == g_base_frames) {
        g_gap_frames = f;
        g_gap_since = now;
        g_gap_step = 0;
        g_prof_next_ms = PROF_FROM_MS;
        if (f - g_gap_win_frame >= GAP_WINDOW_FRAMES) {
            g_gap_win_frame = f;
            g_gap_win_used = 0;
        }
        return;
    }
    if (!g_o2n_gfx.diagnostics) return;

    if (g_prof_on) {
        prof_tick();
    } else if (ms >= g_prof_next_ms && ms <= PROF_RETRY_UNTIL_MS) {
        if (g_prof_open || g_prof_freezes < PROF_MAX_FREEZES) prof_start(f, ms);
        g_prof_next_ms = ms + PROF_RETRY_MS;
    }

    if (g_gap_step < GAP_STEPS && ms >= k_gap_ms[g_gap_step] &&
        g_gap_samples < GAP_SAMPLES_MAX && g_gap_win_used < GAP_WINDOW_SAMPLES) {
        if (g_gap_step == 0) g_gap_no++;
        gap_sample(g_gap_no, ms, f - g_base_frames);
        g_gap_step++;
        g_gap_samples++;
        g_gap_win_used++;
    }
}

void o2n_stall_final(void) {
    uint64_t p = __atomic_load_n(&g_rl_pauses, __ATOMIC_RELAXED);
    if (p) {
        O2N_INFO("stall: starvation relief paused game threads %lu time(s) in %lu frame(s)",
                 (unsigned long)p, (unsigned long)g_rl_frames);
    }
    if (g_prof_open) {
        if (g_prof_on) prof_stop(g_gap_frames);
        O2N_INFO("stall: the freeze profile below was still open at the stop");
        prof_report(g_prof_end - g_base_frames);
    }
}
