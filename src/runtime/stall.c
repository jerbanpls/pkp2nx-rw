/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/*
 * What the game does when no frame comes: reports of a stall, short samples of
 * long frames, and (stall_prof.c) profiles of them. Runs on the supervisor.
 *
 * A game thread is paused only while its registers and frame chain are copied,
 * with kernel calls and reads of memory the kernel says is readable. Nothing
 * is logged until all threads run again: a paused one may hold any lock.
 */

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <switch.h>

#include "o2n/boot.h"
#include "o2n/commit.h"
#include "o2n/config.h"
#include "o2n/gate.h"
#include "o2n/gfx.h"
#include "o2n/log.h"
#include "o2n/reclaim.h"
#include "o2n/romfs_io.h"
#include "o2n/stall.h"
#include "o2n/util.h"
#include "stall_priv.h"

#define NS_PER_S 1000000000ull

/* A report after 15 s without a frame and another a minute later. */
#define REPORT_FIRST_NS (15 * NS_PER_S)
#define REPORT_AGAIN_NS (60 * NS_PER_S)
#define REPORTS_A_STALL 2u
#define REPORTS_MOST 4u

bool g_stall_armed;
uint32_t g_stall_base;

static uint32_t g_reports;

/* ---- Words of memory in the log ---- */

#define DUMP_WORDS 12
#define SAVED_REGS 10 /* x19..x28 */

/* Words read from one place. One that points at readable memory (an object's
   vtable, say) comes with the first word there. */
typedef struct {
    struct {
        uint64_t value, behind;
    } word[O2N_PEEK_SIZE_MAX / 8];
    uint32_t n;
    uint32_t points; /* a bit per word: behind was read */
} Words;

static bool readable_words(uint64_t at, uint64_t bytes)
{
    return !(at & 7) && o2n_gate_readable(at, bytes);
}

/* A small number is none, whatever is mapped there. */
static bool is_pointer(uint64_t v, uint64_t bytes)
{
    return v >= 0x10000 && readable_words(v, bytes);
}

static void words_push(Words *o, uint64_t value)
{
    if (is_pointer(value, 8)) {
        o->word[o->n].behind = load64(value);
        o->points |= 1u << o->n;
    }
    o->word[o->n++].value = value;
}

/* A line of the report as it grows; what does not fit is cut. */
typedef struct {
    size_t len;
    char text[200];
} Line;

static void line_text(Line *l, const char *s)
{
    const size_t room = sizeof(l->text) - l->len;
    const size_t wanted = o2n_strlcpy(l->text + l->len, s, room);
    l->len += wanted < room ? wanted : room - 1;
}

/* An address in a module by its name. */
static void line_place(Line *l, uint64_t addr)
{
    char place[48];
    o2n_gate_describe(addr, place, sizeof(place));
    line_text(l, place);
}

/* Four words a line, "=>" before the word behind one. reg: the register they
   hang off, "" for none. */
static void words_log(const Words *o, const char *indent, const char *reg)
{
    Line l;
    for (uint32_t i = 0; i < o->n; i++) {
        if (i % 4 == 0) {
            l.len = (size_t)o2n_snprintf(l.text, sizeof(l.text), "%s+0x%02x:", reg, i * 8);
        }
        line_text(&l, " ");
        line_place(&l, o->word[i].value);
        if (o->points >> i & 1) {
            line_text(&l, "=>");
            line_place(&l, o->word[i].behind);
        }
        if (i % 4 == 3 || i + 1 == o->n) {
            O2N_INFO("stall:%s%s", indent, l.text);
        }
    }
}

/* ---- A thread's state ---- */

#define FRAMES 16
#define MOST_THREADS (O2N_GATE_MAX_THREADS + 1) /* and the graphics service's */
#define MOST_DUMPS 8u

typedef struct {
    Handle handle;
    Result rc;
    uint64_t tid;
    s32 prio, ideal;
    u64 cores;
    uint64_t cpu; /* two samples of one gap tell work from waiting for a core */
    uint64_t pc, lr, x[4], x19;
    uint32_t word; /* the instruction at pc */
    /* Known when the thread is in the gate's SVC table: the arguments of the
       game's call, where it returns to in the game (0: not found) and, with
       that, the game's x19..x28. */
    bool in_gate;
    uint64_t args[4];
    uint64_t caller;
    uint64_t saved[SAVED_REGS];
    const Words *dump; /* what x19..x28 point at, for a thread that sleeps */
    uint32_t nret;
    uint64_t ret[FRAMES];
} Snap;

static Snap g_snap[MOST_THREADS];
static uint32_t g_nsnap;
static Words g_dump[MOST_DUMPS][SAVED_REGS];
static uint32_t g_ndump;

uint32_t stall_frames(uint64_t fp, uint64_t *ret, uint32_t most)
{
    uint32_t n = 0;
    /* The stack grows down, so each frame lies above the one before. */
    for (uint64_t below = 0; n < most && fp > below; n++) {
        if ((fp & 0xF) || !o2n_gate_readable(fp, 16)) {
            break;
        }
        ret[n] = load64(fp + 8);
        below = fp;
        fp = load64(fp);
    }
    return n;
}

static void dump_saved(Snap *s)
{
    Words *of_reg = g_dump[g_ndump++];
    memset(of_reg, 0, sizeof(g_dump[0]));
    for (int r = 0; r < SAVED_REGS; r++) {
        if (is_pointer(s->saved[r], DUMP_WORDS * 8)) {
            for (int i = 0; i < DUMP_WORDS; i++) {
                words_push(&of_reg[r], load64(s->saved[r] + (uint64_t)i * 8));
            }
        }
    }
    s->dump = of_reg;
}

static void peek_thread(const Snap *s);

/* In o2n_svc_invoke x19 points at the game's SVC registers: the trampoline's
   frame, or a copy of the first eight. Right above the frame the SVC site's
   stub left the game's x29 and x30. x30 names the function that made the
   call, which the frame chain misses when it keeps no record of its own. */
static void snap_gate(Snap *s)
{
    const uint64_t code = (uint64_t)(uintptr_t)&o2n_svc_invoke;
    s->in_gate = s->pc >= code && s->pc < code + 0x40 + O2N_SVC_TABLE_BYTES &&
                 o2n_gate_readable(s->x19, sizeof(s->args));
    s->caller = 0;
    s->dump = NULL;
    if (!s->in_gate) {
        return;
    }
    for (int i = 0; i < 4; i++) {
        s->args[i] = load64(s->x19 + (uint64_t)i * 8);
    }
    const uint64_t lr_at = s->x19 + sizeof(O2nGateFrame) + 8;
    const uint64_t saved_at = s->x19 + offsetof(O2nGateFrame, cs);
    if (!o2n_gate_readable(lr_at, 8) || !o2n_gate_readable(saved_at, sizeof(s->saved))) {
        return;
    }
    const uint64_t lr = load64(lr_at);
    if (lr < g_o2n_gate.modules_start || lr >= g_o2n_gate.modules_end) {
        return; /* no address of the game: x19 is a copy */
    }
    s->caller = lr;
    for (int i = 0; i < SAVED_REGS; i++) {
        s->saved[i] = load64(saved_at + (uint64_t)i * 8);
    }
    /* A thread that sleeps in a loop polls something its registers point at. */
    if (svc_number(s->word) == 0x0B && g_ndump < MOST_DUMPS) {
        dump_saved(s);
    }
    peek_thread(s);
}

/* What the paused thread's registers say. In an svc the kernel gives the svc's
   own address, and zeros for x0..x18. */
static void snap_registers(Snap *s, const ThreadContext *ctx)
{
    const CpuRegister *const x = ctx->cpu_gprs;
    s->x19 = x[19].x;
    for (int i = 0; i < 4; i++) {
        s->x[i] = x[i].x;
    }
    s->lr = ctx->lr;
    s->pc = ctx->pc.x;
    s->word = instruction_at(s->pc);
    snap_gate(s);
    s->nret = stall_frames(ctx->fp, s->ret, FRAMES);
}

/* What can be asked while it runs; what the kernel does not say stays as set here. */
static void snap_running(Snap *s)
{
    s->tid = 0;
    s->prio = -1;
    s->ideal = -9;
    s->cores = 0;
    svcGetThreadId(&s->tid, s->handle);
    svcGetThreadPriority(&s->prio, s->handle);
    svcGetThreadCoreMask(&s->ideal, &s->cores, s->handle);
    s->cpu = thread_cpu(s->handle, UINT64_MAX);
}

/* The rest, with the thread paused. Refused: it is gone, or not to be paused.
   Once paused it runs again whatever comes of the rest. */
static Result snap_paused(Snap *s)
{
    ThreadContext ctx;
    Result rc = svcSetThreadActivity(s->handle, ThreadActivity_Paused);
    if (R_SUCCEEDED(rc)) {
        rc = svcGetThreadContext3(&ctx, s->handle);
        if (R_SUCCEEDED(rc)) {
            snap_registers(s, &ctx);
        }
        svcSetThreadActivity(s->handle, ThreadActivity_Runnable);
    }
    return rc;
}

/* Every game thread; the graphics service first if it runs. Returns the place
   of the first game thread. */
static uint32_t snap_all(void)
{
    Handle h[O2N_GATE_MAX_THREADS];
    const uint32_t n = o2n_gate_threads(h, O2N_GATE_MAX_THREADS);
    const Handle service = o2n_gfx_service_handle();
    const uint32_t first = service != 0;
    g_snap[0].handle = service;
    for (uint32_t i = 0; i < n; i++) {
        g_snap[first + i].handle = h[i];
    }
    g_nsnap = first + n;
    o2n_pause_lock(); /* a memory reclaim has the game paused while it holds this */
    for (uint32_t i = 0; i < g_nsnap; i++) {
        snap_running(&g_snap[i]);
        g_snap[i].rc = snap_paused(&g_snap[i]);
    }
    o2n_pause_unlock();
    return first;
}

/* The registers that say most about where a thread is. */
static void line_registers(Line *l, const Snap *s, int svc)
{
    if (s->in_gate) {
        l->len = (size_t)o2n_snprintf(l->text, sizeof(l->text),
                                      "game args %lx %lx %lx %lx, game lr ", LU(s->args[0]),
                                      LU(s->args[1]), LU(s->args[2]), LU(s->args[3]));
        if (s->caller) {
            line_place(l, s->caller);
        } else {
            line_text(l, "?");
        }
    } else if (svc >= 0) {
        o2n_snprintf(l->text, sizeof(l->text), "x19 %lx", LU(s->x19));
    } else {
        o2n_snprintf(l->text, sizeof(l->text), "x0 %lx x1 %lx x2 %lx x3 %lx", LU(s->x[0]),
                     LU(s->x[1]), LU(s->x[2]), LU(s->x[3]));
    }
}

/* The callers, as many a line as fit whole. */
static void frames_log(const Snap *s)
{
    Line l = {0};
    for (uint32_t i = 0; i < s->nret; i++) {
        char place[48];
        o2n_gate_describe(s->ret[i], place, sizeof(place));
        if (l.len + strlen(place) > 148) {
            O2N_INFO("stall:   %s", l.text);
            l.len = 0;
        }
        line_text(&l, " ");
        line_text(&l, place);
    }
    if (l.len) {
        O2N_INFO("stall:   %s", l.text);
    }
}

static void state_log(const Snap *s, const char *who)
{
    char pc[48], lr[48], in[48] = "", cpu[32] = "cpu ?";
    Line regs;
    const int svc = svc_number(s->word);
    o2n_gate_describe(s->pc, pc, sizeof(pc));
    o2n_gate_describe(s->lr, lr, sizeof(lr));
    if (svc >= 0) {
        o2n_snprintf(in, sizeof(in), " in svc %02x %s", svc, o2n_gate_svc_name((uint32_t)svc));
    }
    if (s->cpu != UINT64_MAX) {
        o2n_snprintf(cpu, sizeof(cpu), "cpu %lu ms", LU(ticks_ms(s->cpu)));
    }
    line_registers(&regs, s, svc);
    O2N_INFO("stall: %s thread %lu prio %d core %d/0x%lx %s: pc %s%s lr %s %s", who, LU(s->tid),
             (int)s->prio, (int)s->ideal, LU(s->cores), cpu, pc, in, lr, regs.text);
}

/* What a snapshot knows; the last two only of a thread in the gate. */
static void snap_log(const Snap *s, const char *who)
{
    if (R_FAILED(s->rc)) {
        O2N_INFO("stall: %s thread %lu (handle 0x%x): not readable (0x%x; exited?)", who,
                 LU(s->tid), s->handle, s->rc);
        return;
    }
    state_log(s, who);
    frames_log(s);
    if (s->in_gate && s->caller) {
        const uint64_t *r = s->saved;
        O2N_INFO("stall:   game x19..x28: %lx %lx %lx %lx %lx %lx %lx %lx %lx %lx", LU(r[0]),
                 LU(r[1]), LU(r[2]), LU(r[3]), LU(r[4]), LU(r[5]), LU(r[6]), LU(r[7]), LU(r[8]),
                 LU(r[9]));
    }
    for (int r = 0; s->dump && r < SAVED_REGS; r++) {
        char reg[8];
        o2n_snprintf(reg, sizeof(reg), "x%d", 19 + r);
        words_log(&s->dump[r], "     ", reg);
    }
}

/* ---- The profile's stall_dump lines ----
   Each is read once a report, from the first thread that is at its place. More
   than O2N_PEEK_SIZE_MAX bytes go to a file instead of the log. */

#define DUMP_FILE "stall-dumps.bin" /* in the log folder */
#define DUMP_MAGIC 0x444E324Fu      /* "O2ND" */

/* What stands before the bytes of a dump, little-endian: */
enum {
    REC_MAGIC = 0x00,
    REC_HEADER = 0x04, /* REC_BYTES */
    REC_REPORT = 0x08, /* as the log numbers it */
    REC_LINE = 0x0C,   /* the stall_dump line, from 0 */
    REC_THREAD = 0x10, /* 8 bytes, as the next */
    REC_ADDR = 0x18,
    REC_WANTED = 0x20, /* bytes; and those that follow */
    REC_READ = 0x24,
    REC_TEXT = 0x28, /* of the line */
    REC_BYTES = REC_TEXT + O2N_PEEK_TEXT_MAX,
};

static struct {
    O2nPeek at;
    uint8_t *big; /* for a large one */
    /* in the current report */
    bool found, ok;
    uint64_t tid, addr;
    uint32_t failed_step, big_read;
    Words words;
} g_peek[O2N_PEEK_MAX];
static uint32_t g_npeek;

/* The buffers are made now: they are filled while a game thread is paused, and
   nothing may be allocated then. */
static void set_dumps(const O2nPeek *p, uint32_t n)
{
    for (g_npeek = 0; g_npeek < n && g_npeek < O2N_PEEK_MAX; g_npeek++) {
        const O2nPeek *one = &p[g_npeek];
        const bool to_file = one->size > O2N_PEEK_SIZE_MAX;
        uint8_t *big = to_file ? malloc(one->size) : NULL;
        g_peek[g_npeek].at = *one;
        g_peek[g_npeek].big = big;
        if (to_file && !big) {
            O2N_ERR("stall: no memory for the %u bytes of dump %s; it is left out", one->size,
                    one->text);
        }
    }
}

static bool peek_load(void *ctx, uint64_t addr, uint64_t *out)
{
    (void)ctx;
    const bool there = readable_words(addr, 8);
    if (there) {
        *out = load64(addr);
    }
    return there;
}

/* The number first: nearly every caller is somewhere else, and names are slow
   to compare while a thread stands still. */
static bool at_place(const O2nPeek *p, uint64_t caller)
{
    const uint64_t start = caller - p->offset;
    const O2nGateModule *m = g_o2n_gate.modules, *end = m + g_o2n_gate.module_count;
    /* An unloaded module keeps its name and its start, but its end is 0. */
    while (m < end && !(m->end && m->start == start && !strcmp(m->name, p->module))) {
        m++;
    }
    return m < end;
}

/* Copies up to the first page that is not readable. */
static uint32_t copy_readable(uint8_t *to, uint64_t from, uint32_t size)
{
    uint32_t done = 0;
    while (done < size) {
        const uint64_t a = from + done;
        const uint32_t in_page = 0x1000u - (uint32_t)(a & 0xFFF);
        const uint32_t n = in_page < size - done ? in_page : size - done;
        if (!o2n_gate_readable(a, n)) {
            break;
        }
        memcpy(to + done, (const void *)(uintptr_t)a, n);
        done += n;
    }
    return done;
}

/* While the thread is paused. Only x19..x28 are known at an svc; the other
   registers are for probes. */
static void peek_thread(const Snap *s)
{
    for (uint32_t i = 0; i < g_npeek; i++) {
        const O2nPeek *p = &g_peek[i].at;
        if (g_peek[i].found || !o2n_peek_callee_saved(p) || !at_place(p, s->caller)) {
            continue;
        }
        g_peek[i].found = true;
        g_peek[i].tid = s->tid;
        g_peek[i].ok = o2n_peek_eval(p, s->saved[p->reg - 19], peek_load, NULL, &g_peek[i].addr,
                                     &g_peek[i].failed_step);
        if (!g_peek[i].ok) {
            continue;
        }
        if (p->size > O2N_PEEK_SIZE_MAX) {
            if (g_peek[i].big) {
                g_peek[i].big_read = copy_readable(g_peek[i].big, g_peek[i].addr, p->size);
            }
            continue;
        }
        uint64_t v;
        for (uint32_t off = 0; off + 8 <= p->size && peek_load(NULL, g_peek[i].addr + off, &v);
             off += 8) {
            words_push(&g_peek[i].words, v);
        }
    }
}

static void peeks_reset(void)
{
    for (uint32_t i = 0; i < g_npeek; i++) {
        g_peek[i].found = g_peek[i].ok = false;
        g_peek[i].tid = g_peek[i].addr = 0;
        g_peek[i].failed_step = g_peek[i].big_read = 0;
        memset(&g_peek[i].words, 0, sizeof(g_peek[i].words));
    }
}

static void put32(uint8_t *to, uint32_t v)
{
    memcpy(to, &v, sizeof(v));
}

static void put64(uint8_t *to, uint64_t v)
{
    memcpy(to, &v, sizeof(v));
}

/* The record of dump i. */
static void peek_record(uint8_t rec[REC_BYTES], uint32_t i)
{
    const O2nPeek *p = &g_peek[i].at;
    memset(rec, 0, REC_BYTES);
    put32(rec + REC_MAGIC, DUMP_MAGIC);
    put32(rec + REC_HEADER, REC_BYTES);
    put32(rec + REC_REPORT, g_reports + 1);
    put32(rec + REC_LINE, i);
    put64(rec + REC_THREAD, g_peek[i].tid);
    put64(rec + REC_ADDR, g_peek[i].addr);
    put32(rec + REC_WANTED, p->size);
    put32(rec + REC_READ, g_peek[i].big_read);
    o2n_strlcpy((char *)rec + REC_TEXT, p->text, O2N_PEEK_TEXT_MAX);
}

/* Appends the record; the run's first one empties the file. */
static void peek_write(uint32_t i)
{
    static bool started;
    const O2nPeek *p = &g_peek[i].at;
    const uint32_t read = g_peek[i].big_read;
    if (o2n_log_get_level() == O2N_LOG_OFF) {
        return;
    }
    char path[O2N_PATH_MAX];
    o2n_log_path(path, sizeof(path), DUMP_FILE);
    FILE *f = fopen(path, started ? "ab" : "wb");
    if (!f) {
        O2N_ERR("stall: cannot open %s for dump %s", path, p->text);
        return;
    }
    started = true;
    fseek(f, 0, SEEK_END);
    const long at = ftell(f);
    uint8_t rec[REC_BYTES];
    peek_record(rec, i);
    bool ok = fwrite(rec, sizeof(rec), 1, f) == 1;
    ok = ok && (!read || fwrite(g_peek[i].big, read, 1, f) == 1);
    ok = !fclose(f) && ok;
    O2N_INFO("stall: dump %s (thread %lu): 0x%lx, %u of %u bytes readable; %s at +0x%lx of "
             "stall-dumps.bin%s",
             p->text, LU(g_peek[i].tid), LU(g_peek[i].addr), read, p->size,
             ok ? "record" : "a short record", LU(at), ok ? "" : " (write failed)");
}

static void peeks_log(void)
{
    for (uint32_t i = 0; i < g_npeek; i++) {
        const O2nPeek *p = &g_peek[i].at;
        const unsigned long tid = LU(g_peek[i].tid), addr = LU(g_peek[i].addr);
        if (!g_peek[i].found) {
            O2N_INFO("stall: dump %s: no thread is there", p->text);
        } else if (!g_peek[i].ok) {
            O2N_INFO("stall: dump %s (thread %lu): step %u could not load from 0x%lx", p->text, tid,
                     g_peek[i].failed_step + 1, addr);
        } else if (p->size <= O2N_PEEK_SIZE_MAX) {
            O2N_INFO("stall: dump %s (thread %lu): 0x%lx, %u of %u bytes readable", p->text, tid,
                     addr, g_peek[i].words.n * 8, p->size);
            words_log(&g_peek[i].words, "   ", "");
        } else if (g_peek[i].big) {
            peek_write(i);
        } else {
            O2N_INFO("stall: dump %s (thread %lu): 0x%lx; no buffer for it", p->text, tid, addr);
        }
    }
}

/* ---- The report ---- */

static uint64_t g_svc_seen[0x100];
static uint64_t g_svc_new[0x100]; /* calls in the last status interval */

static void count_svcs(void)
{
    for (uint32_t i = 0; i < 0x100; i++) {
        const uint64_t all = __atomic_load_n(&g_o2n_gate_stats.svc_by_num[i], __ATOMIC_RELAXED);
        g_svc_new[i] = all - g_svc_seen[i];
        g_svc_seen[i] = all;
    }
}

/* Up to ten, most called first. */
static void log_svcs(void)
{
    char line[200] = "";
    size_t len = 0;
    uint64_t below = UINT64_MAX; /* counts already written */
    for (uint32_t k = 0, after = 0; k < 10 && len <= 150; k++) {
        uint32_t best = 0x100;
        for (uint32_t i = 0; i < 0x100; i++) {
            const uint64_t c = g_svc_new[i];
            const bool open = c < below || (c == below && i > after);
            if (c && open && (best == 0x100 || c > g_svc_new[best])) {
                best = i;
            }
        }
        if (best == 0x100) {
            break;
        }
        below = g_svc_new[best];
        after = best;
        len += (size_t)o2n_snprintf(line + len, sizeof(line) - len, " %02x %s %lu", best,
                                    o2n_gate_svc_name(best), LU(below));
    }
    O2N_INFO("stall: game SVCs in the last 5 s:%s", len ? line : " none");
}

/* Waits up to a second for the graphics service to have nothing to do; *op: what
   it was at last. */
static bool graphics_idle(uint32_t *op)
{
    for (int waits = 100; o2n_gfx_busy(op); waits--) {
        if (!waits || o2n_gfx_stuck()) {
            return false;
        }
        svcSleepThread((s64)(10 * NS_PER_MS));
        o2n_reclaim_tick();
    }
    return true;
}

/* The renderer's own state, from the service thread. Only when that is idle: a
   call that overran would mark the service stuck, and graphics would stop for
   good. And not while a thread waits for memory: it gives up after 2 s, and
   this can take longer. */
static void log_graphics(void)
{
    uint32_t op = 0;
    if (__atomic_load_n(&g_o2n_commit.oom_want, __ATOMIC_ACQUIRE)) {
        O2N_INFO("stall: a thread waits for memory; no NVN report");
        return;
    }
    if (!graphics_idle(&op)) {
        O2N_INFO("stall: the graphics service mailbox is busy (last operation %u); no NVN "
                 "report",
                 op);
        return;
    }
    const uint32_t unanswered = o2n_gfx_run(o2n_nvn_health, NULL, 20000);
    if (unanswered) {
        O2N_INFO("stall: the graphics service did not answer (0x%x)", unanswered);
    }
}

/* On the supervisor, which also finds memory for threads that wait for it: so it
   looks after them between the parts, and the file is written once, at the end. */
static void report(void)
{
    log_svcs();
    log_graphics();
    g_ndump = 0;
    peeks_reset();
    const uint32_t first = snap_all();
    o2n_romfs_io_report();
    O2N_INFO("stall: %u game thread(s); each was paused only to copy its registers",
             g_nsnap - first);
    for (uint32_t i = 0; i < g_nsnap; i++) {
        snap_log(&g_snap[i], i < first ? "graphics service" : "game");
        o2n_reclaim_tick();
    }
    peeks_log();
    o2n_logfile_pump();
    g_reports++;
}

/* While the game presents, with Diagnostics on: one report this long after its
   first frame and one more later. A game stuck in a loop on one screen shows
   the same code in both. */
static uint64_t g_sample_at_ns[] = {60 * NS_PER_S, 150 * NS_PER_S};
#define SAMPLES (sizeof(g_sample_at_ns) / sizeof(g_sample_at_ns[0]))

static void set_samples(const uint32_t at_s[2])
{
    if (at_s[0] && at_s[1] > at_s[0]) {
        g_sample_at_ns[0] = at_s[0] * NS_PER_S;
        g_sample_at_ns[1] = at_s[1] * NS_PER_S;
    }
}

void o2n_stall_setup(const O2nPeek *dumps, uint32_t n, const uint32_t sample_s[2])
{
    set_dumps(dumps, n);
    set_samples(sample_s);
}

static uint32_t g_tick_frames;
static u64 g_last_new; /* when the last tick with a new frame was */

void o2n_stall_arm(void)
{
    g_stall_base = g_tick_frames = __atomic_load_n(&g_o2n_gfx.frames, __ATOMIC_RELAXED);
    g_last_new = armGetSystemTick();
    count_svcs();
    __atomic_store_n(&g_stall_armed, true, __ATOMIC_RELEASE);
}

/* Every status interval (5 s). */
void o2n_stall_tick(void)
{
    static uint32_t samples, this_stall;
    static u64 first_frame;
    if (!g_stall_armed) {
        return;
    }
    count_svcs();
    const uint32_t f = __atomic_load_n(&g_o2n_gfx.frames, __ATOMIC_RELAXED);
    const u64 now = armGetSystemTick();
    if (f == g_tick_frames) {
        const uint64_t idle = armTicksToNs(now - g_last_new);
        if (f != g_stall_base && g_reports < REPORTS_MOST && this_stall < REPORTS_A_STALL &&
            idle >= REPORT_FIRST_NS + REPORT_AGAIN_NS * this_stall) {
            O2N_INFO("stall: no frame presented for %lu s (%u frames since game entry); report %u",
                     LU(idle / NS_PER_S), f - g_stall_base, g_reports + 1);
            this_stall++;
            report();
        }
        return;
    }
    const uint32_t recent = f - g_tick_frames;
    g_tick_frames = f;
    g_last_new = now;
    this_stall = 0;
    if (!first_frame) {
        first_frame = now;
    }
    const uint64_t since = armTicksToNs(now - first_frame);
    if (g_o2n_gfx.diagnostics && samples < SAMPLES && since >= g_sample_at_ns[samples] &&
        g_reports < REPORTS_MOST) {
        samples++;
        O2N_INFO("stall: sample %u, %lu s after the game's first frame: it presents (%u "
                 "frames since game entry, %u in the last 5 s); report %u",
                 samples, LU(since / NS_PER_S), f - g_stall_base, recent, g_reports + 1);
        report();
    }
}

/* ---- Long frames ---- */

/* A line per busy thread at these ages of a frame. Loading must not use up all
   samples, so each stretch of frames has its own few. */
static const uint16_t k_gap_ms[] = {300, 1000, 3000};
#define GAP_STEPS (sizeof(k_gap_ms) / sizeof(k_gap_ms[0]))
#define GAP_MOST 60u
#define GAP_STRETCH_FRAMES 600u
#define GAP_STRETCH_MOST 6u
#define GAP_THREADS 12u

static uint64_t g_main_tid;

void o2n_stall_set_main(uint64_t tid)
{
    g_main_tid = tid;
}

static void gap_sample(uint32_t gap, uint64_t ms, uint32_t frame)
{
    const uint64_t presenter = __atomic_load_n(&g_o2n_gfx.present_tid, __ATOMIC_RELAXED);
    g_ndump = MOST_DUMPS; /* no memory dumps here */
    const u64 before = armGetSystemTick();
    const uint32_t first = snap_all();
    const uint64_t took = armTicksToNs(armGetSystemTick() - before);
    uint32_t busy = 0, asleep = 0;
    for (const Snap *s = g_snap + first; s < g_snap + g_nsnap; s++) {
        const int svc = svc_number(s->word);
        busy += R_SUCCEEDED(s->rc) && !svc_parks(svc);
        asleep += R_SUCCEEDED(s->rc) && svc == 0x0B;
    }
    O2N_INFO("stall: freeze sample: gap %u, no new frame for %lu ms after frame %u (uptime %lu "
             "ms); of %u game threads %u busy (not parked in a wait), %u in SleepThread; the "
             "snapshots took %lu us",
             gap, LU(ms), frame, LU(ticks_ms(armGetSystemTick())), g_nsnap - first, busy, asleep,
             LU(took / 1000));
    uint32_t left = GAP_THREADS;
    for (uint32_t i = 0; i < g_nsnap && left; i++) {
        const Snap *s = &g_snap[i];
        const char *who = i < first                              ? "graphics service"
                          : g_main_tid && s->tid == g_main_tid ? "main"
                          : presenter && s->tid == presenter   ? "presenting"
                          : !svc_parks(svc_number(s->word))    ? "busy"
                                                               : NULL;
        if (who && R_SUCCEEDED(s->rc)) {
            snap_log(s, who);
            left--;
        }
    }
    o2n_logfile_pump();
}

/* ms into a frame that is still to come. */
static void gap_check(uint32_t *step, uint32_t *stretch_used, uint64_t ms, uint32_t frame)
{
    static uint32_t gaps, samples;
    if (*step == GAP_STEPS || samples == GAP_MOST || *stretch_used == GAP_STRETCH_MOST ||
        ms < k_gap_ms[*step]) {
        return;
    }
    gaps += *step == 0;
    ++*step;
    ++*stretch_used;
    samples++;
    gap_sample(gaps, ms, frame);
}

/* Every supervisor round. Pausing game threads costs time, so everything here
   needs the Diagnostics setting. */
void o2n_stall_gap_tick(void)
{
    static uint32_t frame, step, stretch, stretch_used;
    static u64 since; /* when `frame` was first seen */
    if (!g_stall_armed) {
        return;
    }
    const uint32_t f = __atomic_load_n(&g_o2n_gfx.frames, __ATOMIC_RELAXED);
    const u64 now = armGetSystemTick();
    const uint64_t age = armTicksToNs(now - since);
    if (f != frame) {
        prof_new_frame(f);
    }
    prof_maybe_report(f, g_stall_base);
    if (f != g_stall_base && age < PROF_FROM_MS * NS_PER_MS) {
        prof_play(f, g_stall_base);
    }
    if (f != frame || f == g_stall_base) {
        frame = f;
        since = now;
        step = 0;
        prof_look_again();
        if (f - stretch >= GAP_STRETCH_FRAMES) {
            stretch = f;
            stretch_used = 0;
        }
        return;
    }
    if (g_o2n_gfx.diagnostics) {
        const uint64_t ms = age / NS_PER_MS;
        prof_long_frame(f, g_stall_base, ms);
        gap_check(&step, &stretch_used, ms, f - g_stall_base);
    }
}

uint64_t o2n_stall_wait_ns(void)
{
    const bool play = g_stall_armed && g_o2n_gfx.diagnostics;
    return play || prof_wants_samples() ? PROF_EVERY_NS : 100 * NS_PER_MS;
}

void o2n_stall_final(void)
{
    relief_final();
    prof_final(g_stall_base);
}
