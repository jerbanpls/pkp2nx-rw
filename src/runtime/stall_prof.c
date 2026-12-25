/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/*
 * Two sampling profiles for the Diagnostics setting, both on the supervisor.
 * Every 5 ms a thread is paused for as long as it takes to read its registers
 * and walk its frame chain, and what was found is counted.
 *
 * The freeze profile samples the busy game threads during frames of
 * PROF_FROM_MS or more. The play profile samples the graphics service, the
 * presenting thread and the busiest others while frames come, and shows where
 * the time goes when no core is full.
 */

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
#include "o2n/util.h"
#include "stall_priv.h"

#define SVCS (O2N_SVC_TABLE_BYTES / 8u)

/* ---- Counted addresses ---- */

#define DEPTH 6u /* lr and five frames; further out they are all the same */

/* What an address was. Return addresses count apart by depth. */
enum {
    AT_BLOCK,                    /* the pc's 64-byte block */
    AT_RETURN,                   /* + depth, 0: lr */
    AT_PC = AT_RETURN + DEPTH,   /* the exact pc: which instruction waits */
    AT_REGION,                   /* its 1 KiB region (play only) */
    AT_SVC_RETURN,               /* + depth, of samples at an svc (play only) */
    AT_KINDS = AT_SVC_RETURN + DEPTH,
};

typedef struct {
    uint64_t addr;
    uint32_t n;
    uint8_t slot; /* the thread's place in the profile */
    uint8_t kind;
} Hit;

/* An open-addressed table; ranking it ends its use as one until it is
   cleared. */
typedef struct {
    Hit *hit;
    uint32_t size; /* a power of two */
    uint32_t lost;
} Hits;

static void hits_clear(Hits *t)
{
    memset(t->hit, 0, t->size * sizeof(Hit));
    t->lost = 0;
}

static void hits_add(Hits *t, uint32_t slot, uint32_t kind, uint64_t addr)
{
    const uint64_t key = (addr >> 2 ^ (uint64_t)(slot << 5 | kind) << 54) * 0x9E3779B97F4A7C15ull;
    uint32_t at = (uint32_t)(key >> 40);
    for (uint32_t tries = 32; tries; tries--, at++) {
        Hit *h = &t->hit[at & (t->size - 1)];
        if (!h->n) {
            *h = (Hit){addr, 1, (uint8_t)slot, (uint8_t)kind};
            return;
        }
        if (h->addr == addr && h->slot == slot && h->kind == kind) {
            h->n++;
            return;
        }
    }
    t->lost++;
}

static void hits_add_returns(Hits *t, uint32_t slot, uint32_t kind, const uint64_t *ret, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        if (ret[i]) {
            hits_add(t, slot, kind + i, ret[i]);
        }
    }
}

static int most_first(const void *a, const void *b)
{
    const Hit *x = a, *y = b;
    return (x->n < y->n) - (x->n > y->n);
}

static void hits_rank(Hits *t)
{
    qsort(t->hit, t->size, sizeof(Hit), most_first);
}

/* One line of a ranked table: `most` addresses after the first `skip`, each
   with its share of total. */
static void hits_line(const Hits *t, uint32_t slot, uint32_t kind, uint32_t skip, uint32_t most,
                      uint32_t total, const char *what)
{
    char line[256];
    size_t len = 0;
    for (const Hit *h = t->hit; most && h < t->hit + t->size && h->n; h++) {
        if (h->slot != slot || h->kind != kind) {
            continue;
        }
        if (skip) {
            skip--;
            continue;
        }
        char where[48], item[72];
        o2n_gate_describe(h->addr, where, sizeof(where));
        const uint64_t permille = (uint64_t)h->n * 1000u / total;
        o2n_snprintf(item, sizeof(item), "%s%s %u.%u%%", len ? ", " : "", where,
                     (unsigned)(permille / 10), (unsigned)(permille % 10));
        const size_t n = strlen(item);
        if (len + n >= sizeof(line) - 1) {
            break;
        }
        memcpy(line + len, item, n + 1);
        len += n;
        most--;
    }
    if (len) {
        O2N_INFO("stall:   %s: %s", what, line);
    }
}

static uint32_t percent(uint64_t part, uint64_t all)
{
    return all ? (uint32_t)(part * 100u / all) : 0;
}

/* The place of the largest count not taken yet (the first of equals), n when
   only zeros are left. taken: a bit each, n is at most 128. */
static uint32_t next_most(const uint32_t *count, uint32_t n, uint64_t taken[2])
{
    uint32_t best = n;
    for (uint32_t i = 0; i < n; i++) {
        if (count[i] && !(taken[i / 64] >> (i % 64) & 1) &&
            (best == n || count[i] > count[best])) {
            best = i;
        }
    }
    if (best < n) {
        taken[best / 64] |= 1ull << (best % 64);
    }
    return best;
}

/* ---- One sample ---- */

typedef struct {
    uint64_t pc; /* 0: not readable */
    uint32_t word;
    uint32_t nret;
    uint64_t ret[DEPTH];
} Sample;

/* Pauses the thread for the time it takes. False if that failed. */
static bool take_sample(Handle h, Sample *s)
{
    s->pc = 0;
    if (R_FAILED(svcSetThreadActivity(h, ThreadActivity_Paused))) {
        return false;
    }
    ThreadContext ctx;
    if (R_SUCCEEDED(svcGetThreadContext3(&ctx, h))) {
        s->pc = ctx.pc.x;
        s->word = instruction_at(s->pc);
        s->ret[0] = ctx.lr;
        s->nret = 1 + stall_frames(ctx.fp, s->ret + 1, DEPTH - 1);
    }
    svcSetThreadActivity(h, ThreadActivity_Runnable);
    return s->pc != 0;
}

static bool same_thread(Handle h, uint64_t tid)
{
    u64 now;
    return h && R_SUCCEEDED(svcGetThreadId(&now, h)) && now == tid;
}

/* ---- Where the samples of a freeze were ----
   All its threads together: the lines per thread cannot say how much of the
   freeze was waiting and how much was the game's own work. */

enum { IN_SVC, IN_GATE, IN_RUNTIME, IN_SDK, IN_GAME, IN_OTHER, PLACES };

static uint32_t place_of(const Sample *s)
{
    const uint64_t pc = s->pc, svcs = (uint64_t)(uintptr_t)o2n_svc_table;
    if (pc >= svcs && pc < svcs + O2N_SVC_TABLE_BYTES) {
        return IN_SVC;
    }
    if (pc >= g_o2n_self_start && pc < g_o2n_self_end) {
        for (uint32_t i = 0; i < s->nret; i++) {
            if (s->ret[i] == (uint64_t)(uintptr_t)o2n_svc_trampoline_ret) {
                return IN_GATE;
            }
        }
        return IN_RUNTIME; /* called by the game: the NVN recorder, say */
    }
    const O2nGateConfig *g = &g_o2n_gate;
    for (uint32_t i = 0; i < g->module_count; i++) {
        const O2nGateModule *m = &g->modules[i];
        if (pc >= m->start && pc < m->end) {
            return strncmp(m->name, "sdk", 3) ? IN_GAME : IN_SDK;
        }
    }
    for (uint32_t i = 0; i < g->hidden_count; i++) {
        if (pc >= g->hidden[i].start && pc < g->hidden[i].end) {
            return IN_GAME;
        }
    }
    return pc >= g->cave_start && pc < g->cave_end ? IN_GAME : IN_OTHER; /* patch code */
}

/* ---- Freeze profile ----
   Long frames close together share one profile, so that a job the game does in
   steps over several frames (a save, say) is seen whole. A thread stays in it
   through all of them; threads found busy in a later frame join. */

#define FREEZE_THREADS 6u
#define FREEZE_SAMPLES 6000u /* 30 s */
#define FREEZE_MOST 150u
#define LOOK_EVERY_MS 100u
#define LOOK_UNTIL_MS 5000u /* nothing busy by then: a wait for a file, the GPU, HOME */
#define JOIN_FRAMES 3u

typedef struct {
    Handle handle; /* 0: it ended */
    uint64_t tid;
    uint32_t samples;
    /* CPU time and time passed between two samples of the same long frame. One
       that shares its core runs only part of the time. */
    uint32_t period; /* of the last sample */
    uint64_t cpu0, tick0, cpu, wall;
} FreezeThread;

static Hit g_freeze_hits[8192];
static struct {
    Hits hits;
    bool sampling; /* in a long frame now */
    bool open;     /* has samples that are not logged yet */
    uint32_t number, period;
    uint32_t first_frame, end_frame; /* the latter as the runtime counts */
    uint32_t frames, rounds, failed;
    uint64_t from_ms, sampled_ms;
    u64 since;
    uint64_t look_ms; /* the frame's age at the next look for busy threads */
    uint32_t nthreads;
    FreezeThread thread[FREEZE_THREADS];
    uint32_t place[PLACES];
    uint32_t svc[SVCS];
} g_fr = {.hits = {g_freeze_hits, 8192, 0}};

bool prof_wants_samples(void)
{
    return g_fr.sampling && g_fr.rounds < FREEZE_SAMPLES;
}

void prof_look_again(void)
{
    g_fr.look_ms = PROF_FROM_MS;
}

/* Paused for a moment: is the thread at work? */
static bool is_busy(Handle h)
{
    if (R_FAILED(svcSetThreadActivity(h, ThreadActivity_Paused))) {
        return false;
    }
    ThreadContext ctx;
    uint32_t word = 0;
    if (R_SUCCEEDED(svcGetThreadContext3(&ctx, h))) {
        word = instruction_at(ctx.pc.x);
    }
    svcSetThreadActivity(h, ThreadActivity_Runnable);
    return word && !svc_parks(svc_number(word));
}

static void freeze_join(Handle h)
{
    u64 tid = 0;
    svcGetThreadId(&tid, h);
    for (uint32_t i = 0; i < g_fr.nthreads; i++) {
        if (g_fr.thread[i].tid == tid) {
            g_fr.thread[i].handle = h;
            return;
        }
    }
    if (g_fr.nthreads < FREEZE_THREADS) {
        FreezeThread *t = &g_fr.thread[g_fr.nthreads++];
        t->handle = h;
        t->tid = tid;
    }
}

/* Looks for busy threads, ms into a long frame; sampling starts when there is
   one. */
static void freeze_begin(uint32_t frame, uint64_t ms)
{
    Handle h[O2N_GATE_MAX_THREADS];
    const uint32_t n = o2n_gate_threads(h, O2N_GATE_MAX_THREADS);
    if (!g_fr.open) {
        hits_clear(&g_fr.hits);
        memset(g_fr.thread, 0, sizeof(g_fr.thread));
        memset(g_fr.place, 0, sizeof(g_fr.place));
        memset(g_fr.svc, 0, sizeof(g_fr.svc));
        g_fr.nthreads = g_fr.frames = g_fr.rounds = g_fr.failed = 0;
        g_fr.sampled_ms = 0;
        g_fr.from_ms = ms;
        g_fr.first_frame = frame;
    }
    bool any = false;
    o2n_pause_lock();
    for (uint32_t i = 0; i < n; i++) {
        if (is_busy(h[i])) {
            any = true;
            freeze_join(h[i]);
        }
    }
    o2n_pause_unlock();
    if (!any) {
        return;
    }
    g_fr.number += !g_fr.open;
    g_fr.open = g_fr.sampling = true;
    g_fr.frames++;
    g_fr.period++; /* 1 at first, so that a new thread's 0 never matches */
    g_fr.since = armGetSystemTick();
}

static void freeze_sample(uint32_t slot)
{
    FreezeThread *t = &g_fr.thread[slot];
    if (!same_thread(t->handle, t->tid)) {
        t->handle = 0; /* it ended; the handle may name another one */
        return;
    }
    Sample s;
    if (!take_sample(t->handle, &s)) {
        g_fr.failed++;
        return;
    }
    const uint64_t cpu = thread_cpu(t->handle, UINT64_MAX), now = armGetSystemTick();
    if (cpu != UINT64_MAX) {
        if (t->period == g_fr.period && cpu >= t->cpu0) {
            t->cpu += cpu - t->cpu0;
            t->wall += now - t->tick0;
        }
        t->period = g_fr.period;
        t->cpu0 = cpu;
        t->tick0 = now;
    }
    t->samples++;
    const uint32_t place = place_of(&s);
    g_fr.place[place]++;
    if (place == IN_SVC) {
        g_fr.svc[(s.pc - (uint64_t)(uintptr_t)o2n_svc_table) / 8u]++;
    }
    hits_add(&g_fr.hits, slot, AT_BLOCK, s.pc & ~63ull);
    hits_add(&g_fr.hits, slot, AT_PC, s.pc);
    hits_add_returns(&g_fr.hits, slot, AT_RETURN, s.ret, s.nret);
}

void prof_long_frame(uint32_t frame, uint32_t base, uint64_t ms)
{
    if (g_fr.sampling) {
        if (!prof_wants_samples()) {
            return;
        }
        g_fr.rounds++;
        o2n_pause_lock();
        for (uint32_t i = 0; i < g_fr.nthreads; i++) {
            freeze_sample(i);
        }
        o2n_pause_unlock();
    } else if (ms >= g_fr.look_ms && ms < LOOK_UNTIL_MS &&
               (g_fr.open || g_fr.number < FREEZE_MOST)) {
        g_fr.look_ms = ms + LOOK_EVERY_MS;
        freeze_begin(frame - base, ms);
    }
}

void prof_new_frame(uint32_t frame)
{
    if (g_fr.sampling) {
        g_fr.sampling = false;
        g_fr.sampled_ms += ticks_ms(armGetSystemTick() - g_fr.since);
        g_fr.end_frame = frame;
    }
}

static void freeze_places(void)
{
    const uint32_t *in = g_fr.place;
    uint32_t all = 0;
    for (uint32_t i = 0; i < PLACES; i++) {
        all += in[i];
    }
    if (!all) {
        return;
    }
    char svcs[160] = "";
    size_t len = 0;
    uint64_t taken[2] = {0};
    for (uint32_t k = 0; k < 4 && len < sizeof(svcs) - 1; k++) {
        const uint32_t n = next_most(g_fr.svc, SVCS, taken);
        if (n == SVCS) {
            break;
        }
        len += (size_t)o2n_snprintf(svcs + len, sizeof(svcs) - len, "%s%s %u%%", len ? ", " : "",
                                    o2n_gate_svc_name(n), percent(g_fr.svc[n], all));
    }
    O2N_INFO("stall: freeze profile %u, all %u samples of its threads: at an SVC %u%% (%s), in "
             "the call gate %u%%, elsewhere in the runtime %u%% (the NVN recorder and the like), "
             "in the SDK %u%%, in the game %u%%, elsewhere %u%%",
             g_fr.number, all, percent(in[IN_SVC], all), svcs[0] ? svcs : "none",
             percent(in[IN_GATE], all), percent(in[IN_RUNTIME], all), percent(in[IN_SDK], all),
             percent(in[IN_GAME], all), percent(in[IN_OTHER], all));
}

static void freeze_report(uint32_t last_frame)
{
    g_fr.open = false;
    hits_rank(&g_fr.hits);
    freeze_places();
    for (uint32_t i = 0; i < g_fr.nthreads; i++) {
        const FreezeThread *t = &g_fr.thread[i];
        if (!t->samples) {
            continue;
        }
        O2N_INFO("stall: freeze profile %u (no frame after frame %u, until frame %u; %u long "
                 "frame(s) of %lu ms or more): thread %lu, %u samples in %lu ms (every %lu ms "
                 "from %lu ms into the first freeze; %u lost, %u not readable)",
                 g_fr.number, g_fr.first_frame, last_frame, g_fr.frames, LU(PROF_FROM_MS),
                 LU(t->tid), t->samples, LU(g_fr.sampled_ms), LU(PROF_EVERY_NS / NS_PER_MS),
                 LU(g_fr.from_ms), g_fr.hits.lost, g_fr.failed);
        if (t->wall) {
            const uint64_t ran = ticks_ms(t->cpu), wall = ticks_ms(t->wall);
            O2N_INFO("stall:   thread %lu ran %lu ms of the %lu ms between its samples (%lu%%)",
                     LU(t->tid), LU(ran), LU(wall), LU(wall ? ran * 100u / wall : 0));
        }
        hits_line(&g_fr.hits, i, AT_BLOCK, 0, 10, t->samples, "pc (64-byte blocks)");
        hits_line(&g_fr.hits, i, AT_PC, 0, 10, t->samples, "pc (exact)");
        hits_line(&g_fr.hits, i, AT_RETURN, 0, 6, t->samples, "lr");
        for (uint32_t d = 1; d < DEPTH; d++) {
            char what[24];
            o2n_snprintf(what, sizeof(what), "frame %u", d);
            hits_line(&g_fr.hits, i, AT_RETURN + d, 0, 6, t->samples, what);
        }
    }
    o2n_logfile_pump();
}

/* Logs an open profile once JOIN_FRAMES frames passed without a long one. */
void prof_maybe_report(uint32_t frame, uint32_t base)
{
    if (g_fr.open && !g_fr.sampling && frame - g_fr.end_frame >= JOIN_FRAMES) {
        freeze_report(g_fr.end_frame - base);
    }
}

void prof_final(uint32_t base)
{
    if (!g_fr.open) {
        return;
    }
    prof_new_frame(__atomic_load_n(&g_o2n_gfx.frames, __ATOMIC_RELAXED));
    O2N_INFO("stall: the freeze profile below was still open at the stop");
    freeze_report(g_fr.end_frame - base);
}

/* ---- Play profile ----
   A window of PLAY_FRAMES frames each time. A sample at an svc counts by the
   svc and, apart from the others, by its callers up to five frames out: that
   far out the service thread's waits for the game's fences and those for a
   screen image differ. The other samples also count by module, which splits
   the runtime's share from the game's when every core is full. */

#define PLAY_FRAMES 600u
#define PLAY_BUSY 4u /* game threads besides the presenting one */
#define PLAY_MODULES 6u
#define PLAY_FILE "play-profile.txt" /* in o2n_log_dir() */

enum { SERVICE, PRESENTER, BUSY, PLAY_THREADS = BUSY + PLAY_BUSY };

typedef struct {
    Handle handle; /* 0: none */
    uint64_t tid;
    uint64_t cpu0;
    struct {
        uint32_t samples, at_svc;
        uint32_t svc[SVCS]; /* [0]: numbers past the table too */
        uint32_t module[PLAY_MODULES], other;
        char name[PLAY_MODULES][12];
    } in;
} PlayThread;

static Hit g_play_hits[16384];
static struct {
    Hits hits;
    bool on;
    uint32_t from, failed;
    u64 since;
    PlayThread thread[PLAY_THREADS];
    O2nCpuTable seen;
} g_pl = {.hits = {g_play_hits, 16384, 0}};

/* By the module's name, what o2n_gate_describe writes before the "+". */
static void play_module(PlayThread *t, uint64_t pc)
{
    char where[48];
    o2n_gate_describe(pc, where, sizeof(where));
    char *plus = strchr(where, '+');
    if (plus && plus - where < (ptrdiff_t)sizeof(t->in.name[0])) {
        *plus = 0;
        for (uint32_t i = 0; i < PLAY_MODULES; i++) {
            if (!t->in.module[i]) {
                o2n_strlcpy(t->in.name[i], where, sizeof(t->in.name[i]));
            } else if (strcmp(t->in.name[i], where)) {
                continue;
            }
            t->in.module[i]++;
            return;
        }
    }
    t->in.other++;
}

static void play_sample(uint32_t slot)
{
    PlayThread *t = &g_pl.thread[slot];
    Sample s;
    if (!take_sample(t->handle, &s)) {
        g_pl.failed++;
        return;
    }
    t->in.samples++;
    const int svc = svc_number(s.word);
    if (svc >= 0) {
        t->in.at_svc++;
        t->in.svc[svc < (int)SVCS ? svc : 0]++;
        hits_add_returns(&g_pl.hits, slot, AT_SVC_RETURN, s.ret, s.nret);
        return;
    }
    play_module(t, s.pc);
    hits_add(&g_pl.hits, slot, AT_REGION, s.pc & ~1023ull);
    hits_add(&g_pl.hits, slot, AT_BLOCK, s.pc & ~63ull);
    hits_add(&g_pl.hits, slot, AT_PC, s.pc);
    hits_add_returns(&g_pl.hits, slot, AT_RETURN, s.ret, s.nret);
}

/* The service thread and the presenting one; the latter may change or end. */
static void play_find(void)
{
    g_pl.thread[SERVICE].handle = o2n_gfx_service_handle();
    PlayThread *t = &g_pl.thread[PRESENTER];
    const uint64_t tid = __atomic_load_n(&g_o2n_gfx.present_tid, __ATOMIC_RELAXED);
    if (tid == t->tid && same_thread(t->handle, tid)) {
        return;
    }
    t->handle = 0;
    t->tid = tid;
    Handle h[O2N_GATE_MAX_THREADS];
    const uint32_t n = tid ? o2n_gate_threads(h, O2N_GATE_MAX_THREADS) : 0;
    for (uint32_t i = 0; i < n; i++) {
        if (same_thread(h[i], tid)) {
            t->handle = h[i];
            t->cpu0 = thread_cpu(h[i], 0);
            return;
        }
    }
}

/* The other game threads that ran most since the last window began. */
static void play_pick_busy(void)
{
    Handle h[O2N_GATE_MAX_THREADS];
    const uint32_t n = o2n_gate_threads(h, O2N_GATE_MAX_THREADS);
    O2nTopItem top[PLAY_BUSY];
    uint32_t found = 0;
    o2n_cpu_begin(&g_pl.seen);
    for (uint32_t i = 0; i < n; i++) {
        u64 tid = 0;
        const uint64_t cpu = thread_cpu(h[i], UINT64_MAX);
        if (cpu == UINT64_MAX || R_FAILED(svcGetThreadId(&tid, h[i]))) {
            continue;
        }
        const uint64_t ran = o2n_cpu_delta(&g_pl.seen, tid, cpu);
        if (ran && tid != g_pl.thread[PRESENTER].tid) {
            o2n_top_add(top, PLAY_BUSY, &found, (O2nTopItem){tid, ran, h[i]});
        }
    }
    for (uint32_t i = 0; i < PLAY_BUSY; i++) {
        PlayThread *t = &g_pl.thread[BUSY + i];
        t->handle = i < found ? (Handle)top[i].extra : 0;
        t->tid = i < found ? top[i].id : 0;
    }
}

static void play_begin(uint32_t frame)
{
    hits_clear(&g_pl.hits);
    g_pl.failed = 0;
    g_pl.from = frame;
    g_pl.on = true;
    play_find();
    play_pick_busy();
    g_pl.since = armGetSystemTick();
    for (uint32_t i = 0; i < PLAY_THREADS; i++) {
        PlayThread *t = &g_pl.thread[i];
        memset(&t->in, 0, sizeof(t->in));
        t->cpu0 = t->handle ? thread_cpu(t->handle, 0) : 0;
    }
}

static void play_modules_line(const PlayThread *t)
{
    const uint32_t run = t->in.samples - t->in.at_svc;
    if (!run) {
        return;
    }
    char line[192] = "";
    size_t len = 0;
    uint64_t taken[2] = {0};
    for (uint32_t k; (k = next_most(t->in.module, PLAY_MODULES, taken)) < PLAY_MODULES;) {
        o2n_snprintf(line + len, sizeof(line) - len, "%s%s %u%%", len ? ", " : "", t->in.name[k],
                     percent(t->in.module[k], run));
        len = strlen(line);
    }
    if (t->in.other) {
        o2n_snprintf(line + len, sizeof(line) - len, "%sother %u%%", len ? ", " : "",
                     percent(t->in.other, run));
    }
    O2N_INFO("stall:   samples away from an SVC (%u) by module: %s", run, line);
}

/* The rows of a thread's report; `on` rows go on where the one before ends. */
static const struct {
    uint8_t kind, skip, most;
    const char *what;
} k_play_rows[] = {
    {AT_REGION, 0, 10, "pc (1 KiB regions)"},
    {AT_REGION, 10, 10, "pc (1 KiB regions, on)"},
    {AT_BLOCK, 0, 10, "pc (64-byte blocks)"},
    {AT_BLOCK, 10, 10, "pc (64-byte blocks, on)"},
    {AT_PC, 0, 10, "pc (exact)"},
    {AT_RETURN, 0, 10, "lr"},
    {AT_RETURN + 1, 0, 8, "frame 1"},
    {AT_RETURN + 2, 0, 8, "frame 2"},
    {AT_RETURN + 3, 0, 8, "frame 3"},
    {AT_SVC_RETURN, 0, 8, "at an SVC, lr"},
    {AT_SVC_RETURN + 1, 0, 8, "at an SVC, frame 1"},
    {AT_SVC_RETURN + 2, 0, 8, "at an SVC, frame 2"},
    {AT_SVC_RETURN + 3, 0, 8, "at an SVC, frame 3"},
    {AT_SVC_RETURN + 4, 0, 8, "at an SVC, frame 4"},
    {AT_SVC_RETURN + 5, 0, 8, "at an SVC, frame 5"},
};

static void play_thread_report(uint32_t slot, uint32_t from, uint32_t to, uint64_t wall)
{
    const PlayThread *t = &g_pl.thread[slot];
    const uint32_t total = t->in.samples;
    if (!total) {
        return;
    }
    const uint64_t cpu = t->handle ? thread_cpu(t->handle, 0) : 0;
    const uint32_t ran = t->cpu0 && cpu >= t->cpu0 ? percent(cpu - t->cpu0, wall) : 0;
    char svcs[96] = "", name[64];
    size_t len = 0;
    uint64_t taken[2] = {0};
    for (uint32_t k = 0; k < 4; k++) {
        const uint32_t n = next_most(t->in.svc, SVCS, taken);
        if (n == SVCS) {
            break;
        }
        o2n_snprintf(svcs + len, sizeof(svcs) - len, "%s0x%x %u%%", len ? ", " : "", n,
                     percent(t->in.svc[n], total));
        len = strlen(svcs);
    }
    if (slot < BUSY) {
        o2n_strlcpy(name, slot == SERVICE ? "the graphics service thread"
                                          : "the presenting game thread", sizeof(name));
    } else {
        s32 prio = -1;
        svcGetThreadPriority(&prio, t->handle);
        o2n_snprintf(name, sizeof(name), "game thread %lu (priority %d, busy #%u)", LU(t->tid),
                     prio, slot - BUSY + 1);
    }
    O2N_INFO("stall: play profile, frames %u-%u: %s ran %u%% of the time; %u samples every "
             "%lu ms, %u%% at an SVC (%s; 0: number 0x%x or more); %u lost, %u not "
             "readable",
             from, to, name, ran, total, LU(PROF_EVERY_NS / NS_PER_MS),
             percent(t->in.at_svc, total), len ? svcs : "none", (unsigned)SVCS, g_pl.hits.lost,
             g_pl.failed);
    play_modules_line(t);
    for (size_t i = 0; i < sizeof(k_play_rows) / sizeof(k_play_rows[0]); i++) {
        hits_line(&g_pl.hits, slot, k_play_rows[i].kind, k_play_rows[i].skip, k_play_rows[i].most,
                  total, k_play_rows[i].what);
    }
}

/* Every 64-byte block of the window, to be summed by function: the log has
   room for the most sampled only. The run's first window empties the file. */
static void play_write_file(uint32_t from, uint32_t to)
{
    static bool started;
    if (o2n_log_get_level() == O2N_LOG_OFF) {
        return;
    }
    char path[O2N_PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s", o2n_log_dir(), PLAY_FILE);
    FILE *f = fopen(path, started ? "a" : "w");
    if (!f) {
        return;
    }
    started = true;
    for (uint32_t i = 0; i < PLAY_THREADS; i++) {
        const PlayThread *t = &g_pl.thread[i];
        fprintf(f, "window frames %u-%u thread %u samples %u at_svc %u tid %lu\n", from, to, i,
                t->in.samples, t->in.at_svc, LU(i >= BUSY ? t->tid : 0));
        for (const Hit *h = g_pl.hits.hit; h < g_pl.hits.hit + g_pl.hits.size && h->n; h++) {
            if (h->slot == i && h->kind == AT_BLOCK) {
                char where[48];
                o2n_gate_describe(h->addr, where, sizeof(where));
                fprintf(f, "%s %u\n", where, h->n);
            }
        }
    }
    fclose(f);
}

static void play_report(uint32_t from, uint32_t to)
{
    const uint64_t wall = armGetSystemTick() - g_pl.since;
    g_pl.thread[SERVICE].handle = o2n_gfx_service_handle();
    hits_rank(&g_pl.hits);
    for (uint32_t i = 0; i < PLAY_THREADS; i++) {
        play_thread_report(i, from, to, wall);
    }
    play_write_file(from, to);
    o2n_logfile_pump();
}

void prof_play(uint32_t frame, uint32_t base)
{
    if (!g_o2n_gfx.diagnostics || g_fr.sampling) {
        return;
    }
    frame -= base;
    if (g_pl.on && frame - g_pl.from >= PLAY_FRAMES) {
        play_report(g_pl.from + 1, frame);
        g_pl.on = false;
    }
    if (!g_pl.on) {
        play_begin(frame);
    }
    play_find();
    o2n_pause_lock();
    for (uint32_t i = 0; i < PLAY_THREADS; i++) {
        const PlayThread *t = &g_pl.thread[i];
        if (t->handle && (i < BUSY || same_thread(t->handle, t->tid))) {
            play_sample(i);
        }
    }
    o2n_pause_unlock();
}
