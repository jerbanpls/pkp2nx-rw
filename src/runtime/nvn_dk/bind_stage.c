/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- raw global memory --------------------------------------------------------
 *
 * A shader may load an address from memory and go through it (the
 * translator's GlobalToStorage.TryGenerateRawStorageOp). That address is
 * the game's: the CPU address of pool memory, which on a Switch 2 is the GPU
 * one too, or an address in a virtual pool's GPU range. The translated code
 * looks for the block it is in in a table, adds that block's delta, and
 * accesses the sum in one large storage buffer, the window
 * (IGpuAccessor.QueryHostRawWindow).
 *
 * The table is RAW_ENTRIES RawRow, sorted by start; row 0 is empty, rows not
 * used start at ~0. What it holds:
 *  - pool memory by CPU address: a pool with one block over all of it gives
 *    one row, any other a row for each run of windows on the same partial
 *    block, clipped to that run so that no two rows overlap;
 *  - by the GPU addresses the runtime itself hands out (GetBufferAddress,
 *    BufferGetAddress): whole-pool blocks, partial blocks, virtual pools.
 *
 * A storage buffer reaches 4 GiB. Window 0 starts at the lowest block.
 * Window 1 (O2N_PACK_SBUF_RAW2) starts at the lowest block that window 0
 * does not hold to its end; its rows' deltas have 1 << 32 added, so the high
 * word of the moved address picks the window. What neither holds is left
 * out: accesses there do nothing. For shaders translated for one window a
 * second table leaves window 1's rows out as well.
 *
 * Tables are made again when GPU blocks came or went, once a frame at most,
 * each time in the next of RAW_SLOTS places: the GPU may still read the
 * last ones. */
enum {
    RAW_ENTRIES = 1 << 13, /* what the translated shaders search */
    RAW_SLOTS = 4,
    RAW_TABLES = 2 * RAW_SLOTS, /* place s: table s, and RAW_SLOTS + s for one window */
};
#define RAW_TABLE (RAW_ENTRIES * sizeof(RawRow))
#define RAW_WINDOW (1ull << 32)

/* As the shaders read it; end is exclusive. */
typedef struct {
    uint64_t start, end, delta;
    uint32_t hint, unused; /* hint 0: none */
} RawRow;
_Static_assert(sizeof(RawRow) == 32, "raw table row");

typedef struct {
    uint64_t lo, hi, gpu; /* the addresses, and where the GPU has them */
    uint32_t win;
} RawEnt;

/* A table in the making. */
typedef struct {
    RawEnt *e;
    uint32_t n, lost;
    uint64_t base[2]; /* where the windows start; [1] 0: not needed */
} RawList;

static struct {
    DkMemBlock mem;  /* all tables, then the write log */
    bool failed;     /* there is no memory for it, for good */
    uint32_t built;  /* g_raw_gen as the tables in use have it */
    uint64_t frame;  /* the presents at that build */
    uint32_t place;  /* where those tables are */
    uint64_t base[2];         /* their windows (RawList) */
    uint32_t rows[RAW_TABLES]; /* rows in use of each table */
} g_raw = {.frame = ~0ull};

static void raw_add(RawList *l, uint64_t lo, uint64_t size, uint64_t gpu)
{
    if (!size || lo + size < lo) {
        return;
    }
    if (l->n == RAW_ENTRIES - 1) {
        l->lost++;
        return;
    }
    l->e[l->n++] = (RawEnt){.lo = lo, .hi = lo + size, .gpu = gpu};
}

static int raw_by_start(const void *one, const void *other)
{
    const uint64_t x = ((const RawEnt *)one)->lo, y = ((const RawEnt *)other)->lo;
    return (x > y) - (x < y);
}

static RawRow *raw_table(uint32_t s)
{
    return (RawRow *)dkMemBlockGetCpuAddr(g_raw.mem) + (size_t)s * RAW_ENTRIES;
}

/* The rows of one pool. */
static void raw_add_pool(RawList *l, const NvnPoolHost *h)
{
    const uint64_t cpu = (uint64_t)(uintptr_t)h->cpu;
    const bool whole = __atomic_load_n(&h->state, __ATOMIC_ACQUIRE) == 1 && h->gpu;
    if (whole) {
        raw_add(l, h->gpu, h->size, h->gpu);
    }
    if (!cpu || (h->flags & NVN_POOL_VIRTUAL)) {
        return;
    }
    for (const NvnRange *r = h->part.list; r; r = r->next) {
        raw_add(l, r->gpu, r->hi - r->lo, r->gpu);
    }
    if (whole) {
        raw_add(l, cpu, h->size, h->gpu);
        return;
    }
    NvnRange **win = __atomic_load_n(&h->part.win, __ATOMIC_ACQUIRE);
    const uint32_t nwin = win ? h->part.nwin : 0;
    for (uint32_t w = 0, next; w < nwin; w = next) {
        const NvnRange *r = __atomic_load_n(&win[w], __ATOMIC_ACQUIRE);
        next = w + 1;
        while (next < nwin && __atomic_load_n(&win[next], __ATOMIC_ACQUIRE) == r) {
            next++;
        }
        if (!r) {
            continue;
        }
        uint64_t lo = (uint64_t)w << NVN_RANGE_SHIFT, hi = (uint64_t)next << NVN_RANGE_SHIFT;
        lo = lo < r->lo ? r->lo : lo;
        hi = hi > r->hi ? r->hi : hi;
        if (lo < hi) {
            raw_add(l, cpu + lo, hi - lo, r->gpu + (lo - r->lo));
        }
    }
}

/* Places the windows and drops what is in neither. Returns how many rows
   are window 1's. */
static uint32_t raw_windows(RawList *l)
{
    uint64_t b0 = ~0ull, b1 = ~0ull;
    for (uint32_t k = 0; k < l->n; k++) {
        b0 = l->e[k].gpu < b0 ? l->e[k].gpu : b0;
    }
    for (uint32_t k = 0; k < l->n; k++) {
        const RawEnt *e = &l->e[k];
        if (e->gpu - b0 + (e->hi - e->lo) > RAW_WINDOW && e->gpu < b1) {
            b1 = e->gpu;
        }
    }
    uint32_t kept = 0, second = 0;
    for (uint32_t k = 0; k < l->n; k++) {
        RawEnt e = l->e[k];
        const uint64_t size = e.hi - e.lo;
        e.win = e.gpu - b0 + size > RAW_WINDOW;
        if (e.win && e.gpu - b1 + size > RAW_WINDOW) {
            l->lost++;
            continue;
        }
        second += e.win;
        l->e[kept++] = e;
    }
    l->base[0] = l->n ? b0 : 0;
    l->base[1] = second ? b1 : 0;
    l->n = kept;
    return second;
}

/* Writes the sorted rows to table s, window 1's only with both. */
static void raw_write(uint32_t s, const RawList *l, bool both)
{
    RawRow *row = raw_table(s);
    uint32_t n = 0;
    for (uint32_t k = 0; k < l->n; k++) {
        const RawEnt *e = &l->e[k];
        if (e->win && !both) {
            continue;
        }
        n++;
        row[n].start = e->lo;
        row[n].end = e->hi;
        row[n].delta = e->gpu - e->lo - (e->win ? l->base[1] - RAW_WINDOW : l->base[0]);
    }
    /* Rows the table had more of before. */
    for (uint32_t k = n + 1; k <= g_raw.rows[s]; k++) {
        row[k].start = ~0ull;
        row[k].end = 0;
        row[k].delta = 0;
    }
    g_raw.rows[s] = n;
}

/* Every block a shader may reach, sorted by address. */
static void raw_collect(RawList *l)
{
    const uint32_t top = nvn_pools_top();
    for (uint32_t i = 0; i < top; i++) {
        const NvnPoolHost *h = &g_nvn.pools[i];
        if (__atomic_load_n(&h->used, __ATOMIC_ACQUIRE) && !(h->flags & NVN_POOL_SHADER_CODE)) {
            raw_add_pool(l, h);
        }
    }
}

static void raw_overlaps_check(const RawList *l)
{
    uint32_t overlaps = 0;
    for (uint32_t k = 1; k < l->n; k++) {
        overlaps += l->e[k].lo < l->e[k - 1].hi;
    }
    if (overlaps) {
        ONCE("NVN: raw global memory: in the pool table %u entries begin inside the one before "
             "them (GPU and CPU addresses of pools collide); a lookup there can go wrong",
             overlaps);
    }
}

/* Makes the tables for the blocks there are now, in the next place, and
   lets the bindings from here on use them. */
static SELDOM void raw_build(DkCmdBuf cb)
{
    RawList l = {.e = malloc(sizeof(RawEnt) * (RAW_ENTRIES - 1))};
    if (!l.e) {
        return;
    }
    raw_collect(&l);
    const uint32_t second = raw_windows(&l);
    qsort(l.e, l.n, sizeof(*l.e), raw_by_start);
    raw_overlaps_check(&l);
    const uint32_t place = (g_raw.place + 1) % RAW_SLOTS;
    raw_write(place, &l, true);
    raw_write(RAW_SLOTS + place, &l, false);
    /* It was in use RAW_SLOTS builds ago and may be in the L2. */
    l2_barrier(cb, DkInvalidateFlags_Shader);
    g_raw.place = place;
    memcpy(g_raw.base, l.base, sizeof(g_raw.base));
    static uint32_t told;
    if (l.n > told) {
        told = l.n * 2;
        O2N_INFO("NVN: raw global memory: shaders can reach %u block(s) by address; the first "
                 "window begins at GPU 0x%lx, the second, with %u of them, at 0x%lx",
                 l.n, LU(l.base[0]), second, LU(l.base[1]));
    }
    if (l.lost) {
        ONCE("NVN: raw global memory: %u block(s) are out of reach for shaders, as the table ends "
             "at %u or as they lie outside both windows of 4 GiB; what a shader does there has no "
             "effect",
             l.lost, RAW_ENTRIES - 1);
    }
    free(l.e);
}

/* Memory for the tables, empty; behind them the write log. */
static SELDOM bool raw_alloc(void)
{
    const uint32_t size = RAW_TABLES * RAW_TABLE + DK_MEMBLOCK_ALIGNMENT;
    DkMemBlockMaker mk;
    dkMemBlockMakerDefaults(&mk, g_nvn.dev, size);
    g_raw.mem = memblock_create(&mk);
    if (!g_raw.mem) {
        O2N_ERR("NVN: raw global memory: the tables of pools did not get memory; what shaders do "
                "at addresses they load has no effect");
        return false;
    }
    memset(dkMemBlockGetCpuAddr(g_raw.mem), 0, size);
    /* Rows not used sort behind all others; each table's row 0 stays 0. */
    RawRow *const rows = raw_table(0);
    for (size_t k = 0; k < (size_t)RAW_TABLES * RAW_ENTRIES; k++) {
        rows[k].start = k % RAW_ENTRIES ? ~0ull : 0;
    }
    return true;
}

/* Brings the tables up to date (g_raw.built names the build in use): made at
   the first need, then again after GPU blocks came or went, at most once a
   frame. False: there is no memory for them. */
static bool raw_refresh(DkCmdBuf cb)
{
    if (!g_raw.mem) {
        g_raw.failed = g_raw.failed || !raw_alloc();
        if (g_raw.failed) {
            return false;
        }
    }
    /* Before the build: a change during it asks for another one. */
    const uint32_t blocks = __atomic_load_n(&g_raw_gen, __ATOMIC_ACQUIRE);
    if (blocks != g_raw.built && g_pres.seen != g_raw.frame) {
        g_raw.built = blocks;
        g_raw.frame = g_pres.seen;
        raw_build(cb);
    }
    return true;
}

/* A window as a storage buffer can have it. */
static DkBufExtents raw_window(uint64_t base)
{
    return (DkBufExtents){base, base ? UINT32_MAX - 3 : 0};
}

/* What goes behind a raw binding slot (nvn_pack.h O2N_PACK_SBUF_POOLS,
   _POOL_LOG, _RAW, _RAW2); {0, 0} without memory for the tables. two: the
   shader knows window 1. */
static DkBufExtents raw_stage(DkCmdBuf cb, uint32_t slot, bool two)
{
    if (!raw_refresh(cb)) {
        return (DkBufExtents){0, 0};
    }
    const DkGpuAddr tables = dkMemBlockGetGpuAddr(g_raw.mem);
    switch (slot) {
    case O2N_PACK_SBUF_POOLS:
        return (DkBufExtents){tables + (two ? 0 : RAW_SLOTS) * RAW_TABLE + g_raw.place * RAW_TABLE,
                              RAW_TABLE};
    case O2N_PACK_SBUF_POOL_LOG:
        /* Shaders set a bit here for each row they stored through. Nobody
           reads it. */
        return (DkBufExtents){tables + RAW_TABLES * RAW_TABLE, DK_MEMBLOCK_ALIGNMENT};
    case O2N_PACK_SBUF_RAW2:
        /* Not needed: anything bound does, as no row leads there. */
        return raw_window(g_raw.base[1] ? g_raw.base[1] : g_raw.base[0]);
    default:
        return raw_window(g_raw.base[0]);
    }
}

/* Whether game address a is in a row of table s. */
static bool raw_find(uint32_t s, uint64_t a)
{
    const RawRow *row = raw_table(s);
    uint32_t below = 0, above = g_raw.rows[s] + 1; /* below starts at or before a */
    while (above - below > 1) {
        const uint32_t mid = below + (above - below) / 2;
        if (row[mid].start <= a) {
            below = mid;
        } else {
            above = mid;
        }
    }
    return below && a < row[below].end;
}

/* Diagnostics: takes the first storage buffer of a shader with raw global
   memory as a list of 8-byte addresses and logs how many of them the pool
   table has. Such a buffer can list indirect draw records that the shader
   resets through raw memory: one the table does not have keeps its old
   contents. */
static SELDOM void raw_note(const NvnReplayState *rs, const NvnShader *s, uint32_t ns)
{
    const uint64_t *list = NULL;
    uint32_t n = 0;
    for (uint32_t j = 0; j < s->nsbuf && !list && g_raw.mem; j++) {
        const uint32_t slot = s->sbuf[j].slot;
        const uint64_t *buf = slot < 16 ? rs->bound.ssbo[ns][slot] : NULL;
        if (buf && buf[0] && buf[1] >= 8) {
            n = (uint32_t)((buf[1] < (512u << 10) ? buf[1] : (512u << 10)) / 8);
            list = (const uint64_t *)gpu_cpu_any(buf[0], (uint64_t)n * 8);
        }
    }
    uint32_t used = 0, missing = 0;
    uint64_t first = 0;
    for (uint32_t i = 0; list && i < n; i++) {
        const uint64_t a = list[i];
        used += a != 0;
        if (a && !raw_find(g_raw.place, a)) {
            first = missing++ ? first : a;
        }
    }
    O2N_INFO("NVN: frame %lu, shader %016lx (raw global memory): its first storage buffer %s %u "
             "words that are not 0; %u of them are in the pool table and %u in no entry (first "
             "0x%lx); the table has %u entries",
             LU(g_pres.seen), LU(s->key), list ? "has" : "is not readable:", used,
             used - missing, missing, LU(first), g_raw.rows[g_raw.place]);
}

/* --- the bindings of a stage --------------------------------------------------
 *
 * From the replay's state to the bindings of shader s (deko3d stage st, NVN
 * stage ns). w: gathered there (a graphics stage); NULL: sent one by one
 * (compute). */

/* Bindings with nothing behind them: the first of each kind are logged. */
#define UNBOUND_LOGGED 8u
static struct {
    uint32_t cbufs, sbufs;
} g_unbound_told;

/* Shader s reads a constant bank without one: the reason. */
static SELDOM void unbound_cbuf_log(const NvnShader *s, uint32_t bank)
{
    if (g_unbound_told.cbufs == UNBOUND_LOGGED) {
        return;
    }
    g_unbound_told.cbufs++;
    const char *why = "at that slot (bank - 3) no uniform buffer of the game is bound";
    if (bank == O2N_PACK_CBUF_OWN) {
        why = "its own constants were not kept";
    } else if (bank == O2N_PACK_CBUF_C2) {
        why = "the block for it failed";
    }
    O2N_INFO("NVN: shader %016lx (deko3d stage %u) reads constant bank %u: %s", LU(s->key),
             s->dk_stage, bank, why);
}

/* One of the banks the game does not bind. {0, 0}: no such bank, or it has no
   memory. */
static inline DkBufExtents stage_bank(DkCmdBuf cb, NvnReplayState *rs, const NvnShader *s,
                                      DkStage st, uint32_t ns, uint32_t bank)
{
    switch (bank) {
    case 0:
        return c0_stage(cb, rs, st, ns);
    case O2N_PACK_CBUF_OWN:
        return (DkBufExtents){s->c1_gpu, s->c1_size};
    case O2N_PACK_CBUF_C2:
        return c2_stage(cb, rs, st, ns);
    case O2N_PACK_CBUF_PUSH:
        return push_stage(cb, rs, st);
    }
    return (DkBufExtents){0, 0};
}

/* A shader's bindings on their way to deko3d. */
typedef struct {
    DkCmdBuf cb;
    NvnReplayState *rs;
    StageBinds *w; /* gathered here, NULL: each sent at once (compute) */
    NvnShader *s;
    DkStage st;
    uint32_t ns;   /* the same stage as NVN counts them */
    MkTex *mk;     /* gpu_marks notes the handles here, NULL: nobody does */
} StageJob;

/* A buffer slot of the game's, no larger than the GPU takes. */
static inline DkBufExtents game_buffer(const uint64_t slot[2], uint32_t most)
{
    return (DkBufExtents){slot[0], slot[1] < most ? (uint32_t)slot[1] : most};
}

static inline void emit_cbufs(const StageJob *j)
{
    const NvnBind *const end = j->s->cbuf + j->s->ncbuf;
    for (const NvnBind *b = j->s->cbuf; b < end; b++) {
        /* The slot is the bank the original code reads (nvn_pack.h): from
           O2N_PACK_CBUF_GAME on a uniform buffer of the game's, else one of
           the driver's, which we keep. */
        const uint32_t bank = b->slot;
        const bool game = bank - O2N_PACK_CBUF_GAME < 16;
        const DkBufExtents e =
            game ? game_buffer(j->rs->bound.ubo[j->ns][bank - O2N_PACK_CBUF_GAME], 0x10000)
                 : stage_bank(j->cb, j->rs, j->s, j->st, j->ns, bank);
        if (!e.addr || !e.size) {
            if (bank) {
                unbound_cbuf_log(j->s, bank);
            }
            continue;
        }
        if (game) {
            note_uncached_buf(e.addr, 3, "uniform");
        }
        bind_ubo(j->cb, j->w, j->st, b->binding, e);
        if (!b->binding) {
            /* No pack does that: the support buffer's place is taken. */
            j->rs->own.support_sent &= (uint8_t)~(1u << j->st);
        }
    }
}

/* The storage bindings of raw global memory (nvn_pack.h). */
static inline bool sbuf_is_raw(uint32_t slot)
{
    return slot >= O2N_PACK_SBUF_POOLS && slot <= O2N_PACK_SBUF_RAW2;
}

static SELDOM void emit_raw(const StageJob *j, const NvnBind *b)
{
    bool two = false;
    for (uint32_t i = 0; i < j->s->nsbuf; i++) {
        two |= j->s->sbuf[i].slot == O2N_PACK_SBUF_RAW2;
    }
    const DkBufExtents e = raw_stage(j->cb, b->slot, two);
    if (e.addr && e.size) {
        bind_sbuf(j->cb, j->w, j->st, b->binding, e);
    }
    /* 8 notes a run, 300 frames apart or more. */
    static uint32_t left = 8;
    static uint64_t next;
    if (b->slot == O2N_PACK_SBUF_POOLS && g_o2n_gfx.diagnostics && left &&
        g_pres.seen >= next) {
        left--;
        next = g_pres.seen + 300;
        raw_note(j->rs, j->s, j->ns);
    }
}

static SELDOM void unbound_sbuf_log(const NvnShader *s, uint32_t slot, bool uniform,
                                    const DkBufExtents *e)
{
    g_unbound_told.sbufs++;
    O2N_INFO("NVN: %s slot %u, which shader %016lx (deko3d stage %u) reads, has %s from the game "
             "(size %lu)",
             uniform ? "uniform" : "storage", slot, LU(s->key), s->dk_stage,
             e->addr ? "a buffer of size 0" : "no buffer", LU(e->size));
}

/* False: a storage buffer has neither the game's buffer nor the stand-in, so
   the draw or dispatch must not run (sbuf_skip). */
static inline bool emit_sbufs(const StageJob *j)
{
    NvnShader *const s = j->s;
    const NvnBind *const end = s->sbuf + s->nsbuf;
    bool all = true;
    for (const NvnBind *b = s->sbuf; b < end; b++) {
        if (sbuf_is_raw(b->slot)) {
            emit_raw(j, b);
            continue;
        }
        /* A game slot, or a uniform buffer the shader reads through global
           memory (nvn_pack.h O2N_PACK_SBUF_FROM_UBO). */
        const uint32_t slot = b->slot & 15u, from = b->slot - slot;
        const bool uniform = from == O2N_PACK_SBUF_FROM_UBO;
        if (from && !uniform) {
            continue; /* O2N_SBUF_NONE */
        }
        DkBufExtents e = game_buffer(
            (uniform ? j->rs->bound.ubo : j->rs->bound.ssbo)[j->ns][slot], UINT32_MAX);
        /* An address with size 0 is bound like any other: code for the
           Switch 2 does not look at the size either. */
        if ((!e.addr || !e.size) && g_unbound_told.sbufs < UNBOUND_LOGGED) {
            unbound_sbuf_log(s, slot, uniform, &e);
        }
        if (!e.addr) {
            /* Shaders often touch an unbound slot only if their constants
               say so: a block of zeros takes its place. */
            e.addr = standin_block();
            e.size = STANDIN_SIZE;
        }
        if (!e.addr) {
            all = false;
            continue;
        }
        /* The address goes out as the game gave it, aligned or not: the
           translated code counts its offsets from there, those it knows and
           those it finds in bank 0's table (c0_stage). (Packs from before
           the latter rule round such an access down to 16 bytes:
           third_party/ryujinx-shader/README.md.) */
        const int pool = g_o2n_gfx.diagnostics ? note_pool(e.addr) : 0;
        if (pool > 0) {
            /* Atomics on storage buffers run in the GPU's L2. */
            note_uncached((uint32_t)pool, s->key ^ (uint64_t)b->binding << 40,
                          "storage binding %u of shader %016lx at 0x%lx", b->binding, LU(s->key),
                          LU(e.addr));
        }
        bind_sbuf(j->cb, j->w, j->st, b->binding, e);
    }
    return all;
}

/* The handle a shader puts together from words of bank 2 (nvn_pack.h
   O2N_PACK_C2_*): a texture word alone, or with a sampler from elsewhere. */
static inline uint32_t c2_handle(const NvnReplayState *rs, uint32_t ns, const NvnC2Tex *t)
{
    const uint32_t tex = c2_word(rs, ns, t->tex);
    switch (t->kind) {
    case O2N_PACK_C2_SAMPLER:
        return tex | c2_word(rs, ns, t->samp);
    case O2N_PACK_C2_SAMP_ID:
        return tex | c2_word(rs, ns, t->samp) << 20;
    case O2N_PACK_C2_SAMP_IMM:
        return tex | (uint32_t)t->samp << 20;
    default:
        return tex;
    }
}

/* What is noted of a texture or image binding before it goes out. slot: the
   game's, or 0x100 and a word of bank 2. */
static inline void handle_note(const StageJob *j, uint32_t binding, uint32_t slot, uint32_t h,
                               bool image)
{
    if (g_o2n_gfx.diagnostics) {
        handle_check(j->rs, j->s, binding, slot, h, image);
        if (!image) {
            note_pitch(j->rs, j->s, binding, h);
        }
    }
    if (j->mk) {
        mk_handle(j->mk, h, image);
    }
}

static inline void emit_handles(const StageJob *j)
{
    NvnShader *const s = j->s;
    for (uint32_t i = 0; i < s->ntex; i++) {
        const NvnBind b = s->tex[i];
        const DkResHandle h = tex_handle(j->rs, j->ns, b.slot);
        handle_note(j, b.binding, b.slot, (uint32_t)h, false);
        bind_tex(j->cb, j->w, j->st, b.binding, h);
    }
    for (uint32_t i = 0; i < s->nc2tex; i++) {
        const NvnC2Tex *const t = &s->c2tex[i];
        const uint32_t h = c2_handle(j->rs, j->ns, t);
        handle_note(j, t->binding, 0x100u | t->tex, h, false);
        bind_tex(j->cb, j->w, j->st, t->binding, h);
    }
    for (uint32_t i = 0; i < s->nimg; i++) {
        const NvnBind b = s->img[i];
        const DkResHandle h = (DkResHandle)j->rs->bound.img[j->ns][b.slot & 7];
        if (h && g_img_notes < IMG_NOTES_MAX) {
            note_image(s, i, h);
        }
        handle_note(j, b.binding, b.slot, (uint32_t)h, true);
        bind_img(j->cb, j->w, j->st, b.binding, h);
    }
}

/* The support buffer has binding 0 of every shader to itself. */
static DkBufExtents support_extents(void)
{
    return (DkBufExtents){dkMemBlockGetGpuAddr(g_support), SUPPORT_SIZE};
}

/* All a dispatch needs, each time: it may run on another queue than the last
   one. cb: the queue's command buffer, or the big-scratch queue's; mk: where
   gpu_marks notes the handles, or NULL. The caller has set g_cs_owner. */
static void emit_compute(DkCmdBuf cb, NvnReplayState *rs, MkTex *mk)
{
    rs->sbuf_missing &= (uint8_t)~NVN_DIRTY_COMPUTE;
    const StageJob j = {.cb = cb,
                        .rs = rs,
                        .s = prog_stage_shader(rs->prog.compute, DkStage_Compute),
                        .st = DkStage_Compute,
                        .ns = NVN_STAGE_COMPUTE,
                        .mk = mk};
    if (!j.s) {
        return;
    }
    if (g_support) {
        bind_ubo(cb, NULL, DkStage_Compute, 0, support_extents());
    }
    emit_cbufs(&j);
    if (!emit_sbufs(&j)) {
        rs->sbuf_missing |= NVN_DIRTY_COMPUTE;
    }
    emit_handles(&j);
}

/* Before a dispatch on q's own command buffer. */
static void bind_compute(NvnQueueHost *q)
{
    const uint32_t qi = queue_index(q);
    q->rs.dirty &= ~NVN_DIRTY_COMPUTE;
    /* Noted ahead of the bindings: should the ring of their slots come round
       meanwhile, the first of them count as gone (cs_bound_by). */
    g_cs_owner = g_cs_last_q = qi;
    g_cs_last_round = g_cs_round;
    emit_compute(q->cb, &q->rs, mk_handles_begin(qi, true));
}

/* The bindings of one graphics stage with a shader. */
static void emit_stage(DkCmdBuf cb, NvnReplayState *rs, DkStage st, MkTex *mk)
{
    const uint8_t bit = (uint8_t)(1u << st);
    StageBinds w;
    w.ubo_m = w.sbuf_m = w.tex_m = w.img_m = 0;
    const StageJob j = {cb, rs, &w, rs->prog.shader[st], st, k_nvn_stage[st], mk};
    /* Once a submit has bound the support buffer, it stays: its viewport
       fields change through the 3D engine, not with a bind. */
    if (g_support && !(rs->own.support_sent & bit)) {
        rs->own.support_sent |= bit;
        bind_ubo(cb, &w, st, 0, support_extents());
    }
    emit_cbufs(&j);
    if (!emit_sbufs(&j)) {
        rs->prog.no_sbuf |= bit;
    }
    emit_handles(&j);
    bc_send(cb, st, &w);
}

/* Before a draw of q: the stages in prog.dirty, which a bind or another
   program touched; the GPU still has the rest. draw_ready ran before and
   put each stage's shader into prog.shader. */
static void bind_graphics(NvnQueueHost *q)
{
    NvnReplayState *const rs = &q->rs;
    const DkCmdBuf cb = q->cb;
    MkTex *const mk = mk_handles_begin(queue_index(q), false);
    /* gpu_marks lists all textures of each draw */
    uint32_t todo = mk ? (1u << DkStage_MaxGraphics) - 1u : rs->prog.dirty;
    rs->dirty &= ~NVN_DIRTY_GFX;
    rs->prog.dirty = 0;
    /* New raw tables: also the stages that read the old ones. Refreshed here,
       ahead of all, so every stage gets the same build. */
    if (rs->prog.raw && raw_refresh(cb) && rs->prog.raw_seen != g_raw.built) {
        rs->prog.raw_seen = g_raw.built;
        todo |= rs->prog.raw;
    }
    g_cs_owner = queue_index(q);
    rs->prog.no_sbuf &= (uint8_t)~todo;
    for (; todo; todo &= todo - 1) {
        const DkStage st = (DkStage)__builtin_ctz(todo);
        if (rs->prog.shader[st]) {
            emit_stage(cb, rs, st, mk);
        }
    }
    rs->sbuf_missing = (uint8_t)((rs->sbuf_missing & ~NVN_DIRTY_GFX) |
                                 (rs->prog.no_sbuf ? NVN_DIRTY_GFX : 0));
}
