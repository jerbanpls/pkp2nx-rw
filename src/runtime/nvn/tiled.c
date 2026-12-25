/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn.c, which includes it. */

/* --- Switch 2 tiled data the CPU writes --------------------------------------------
 *
 * The game's asset files are tiled for the Switch 2. Its GOBs are those of
 * the X1 except that offset bits 5 and 6 trade places: in every 128 bytes the
 * 32-byte chunks at +32 and +64 are swapped (known from an emulator's decoder,
 * NativeGobOffset). Block heights and level offsets are taken to be the same,
 * as the runtime gives textures NVN's block heights. The game writes such data
 * straight into a texture's storage and flushes it, so the runtime swaps the
 * chunks there, in place.
 *
 * Who is converted: block-linear textures the CPU can reach that are not
 * render targets (COMPRESSIBLE, DISPLAY). Each is a candidate from
 * nvnTextureInitialize until all its storage is converted, the GPU writes it
 * (copy, WriteTexels, render target or image binding) or it is finalized.
 *
 * When, at a flush (tiled_flush): the part of the storage it covers. The
 * candidate keeps the range done, so no byte is swapped twice. A part where
 * the swap changes nothing (zeros, say) does not count as done.
 * When, at init (tiled_init): asset textures whose storage has data already;
 * the game may never flush it again. All of it at once.
 *
 * Swapping is its own inverse, so data converted once must not be taken for
 * new data. After a whole conversion the storage gets a mark (TiledMark). A
 * candidate converted at init keeps it, so that a later flush of the same
 * data does nothing and a flush of rewritten data converts it. And a table by
 * CPU address (g_done) keeps it past the texture's life, for textures made
 * again over the same memory, also through another pool. Conversions by
 * flushes are noted there too: a game may load a texture several times into
 * one place (make it, write the file, flush). The init then finds the old
 * converted copy and leaves it, and the flush sees the new one by the mark.
 *
 * Levels left out at the start of the storage (texture_size, tex_cut) are
 * never read or converted: their memory is given back, and a read would map
 * it again as zeros. Candidates and the table still know where the whole
 * storage starts, so that textures over the same memory find each other. */

#define TILED_MAX 4096u
#define TILED_LINES 8u       /* log lines of the common events */
#define TILED_LINES_RARE 32u /* and of the rarer ones */

/* How converted storage reads. Samples alone cannot tell it from the same
   data written again in Switch 2 order where the two chunks of a unit are
   equal (flat colour), so up to two pairs of words that do differ are kept
   too: written again, they read the other way round. Without any such pair
   the swap changes nothing, and the mark never matches (mark_holds). */
#define MARK_NONE 0xFFFFFFFFu
typedef struct MarkPair {
    uint32_t at;   /* word index of a word in a chunk at +32; MARK_NONE: no pair */
    uint32_t a, b; /* that word, and the one 32 bytes on */
} MarkPair;
typedef struct {
    uint64_t sig; /* spread_sig */
    MarkPair first, second;
} TiledMark;

/* A candidate. */
typedef struct TiledTex {
    uint32_t tex, pool;
    uint64_t base;     /* pool offset of the whole storage */
    uint64_t off, end; /* the part to convert: from the first level kept */
    uint64_t lo, hi;   /* the range already done, empty if lo == hi */
    uint64_t gpu;
    bool at_init; /* done at init, and mark is how it was left */
    bool found;   /* by an earlier texture: this one's init changed nothing */
    TiledMark mark;
} TiledTex;

/* Storage converted whole: a hash table by address, with DONE_WAYS places
   for each. */
#define DONE_MAX 16384u
#define DONE_WAYS 8u
typedef struct TiledDone {
    uint64_t cpu;        /* the storage's start, 0: free */
    uint32_t size, skip; /* of which skip bytes are levels left out */
    uint32_t stamp;      /* order of the notes */
    bool flush;          /* by flushes, not at an init */
    TiledMark mark;      /* of the bytes from skip on */
} TiledDone;

/* All under g_tiled_lock, except where a flush looks whether there is
   anything to do (g_tiled_n, g_tiled_in_pool): a game may have thousands of
   candidates and flush buffers all the time. */
static O2nSpin g_tiled_lock = O2N_SPIN_INIT;
static TiledTex g_tiled[TILED_MAX];
static uint32_t g_tiled_n;
static uint16_t g_tiled_in_pool[NVN_MAX_POOLS + 1]; /* candidates, by pool_ix */
static TiledDone g_done[DONE_MAX];
static uint32_t g_done_stamp;
static struct {
    uint64_t made, whole, partial, bytes, gpu_wrote, full, split, alias, copies;
    /* and at init */
    uint64_t init, init_bytes, init_grown, init_big, found, found_rewritten, took_over, overlaps,
        flushed_same, rewritten, flush_noted;
} g_tiled_stat;

/* Whether p can be read without bringing back memory: a touch of lazy memory
   never mapped, or of a chunk given back, maps it as zeros. */
static bool page_mapped(const void *p)
{
    uint64_t a = (uint64_t)(uintptr_t)p;
    if (o2n_commit_inside(&g_o2n_commit, a) && !o2n_commit_mapped(&g_o2n_commit, a)) {
        return false;
    }
    return !o2n_nvn_gb_out(a);
}

/* Trades the chunks at +32 and +64 of every whole 128 bytes; whether that
   changed anything. */
static bool swap_chunks(uint8_t *p, uint64_t n)
{
    uint64_t differ = 0;
    for (uint64_t *unit = (uint64_t *)p; n >= 128; unit += 16, n -= 128) {
        for (int i = 4; i < 8; i++) {
            uint64_t first = unit[i], second = unit[i + 4];
            unit[i] = second;
            unit[i + 4] = first;
            differ |= first ^ second;
        }
    }
    /* For real, not for the compiler alone: the GPU may read this next, or the
       CPU through an uncached mapping. */
    __asm__ volatile("dsb sy" ::: "memory");
    return differ != 0;
}

/* spread_sig reads SPREAD_N pieces, evenly spread from the first to the last
   bytes, so that a write over any large part of the storage shows. */
#define SPREAD_N 16u
#define SPREAD_BYTES 512u

static uint64_t spread_at(uint64_t n, uint32_t i)
{
    return (n - SPREAD_BYTES) * i / (SPREAD_N - 1) & ~127ull;
}

/* A signature of n bytes of storage, 0 if all it reads is zero. */
static uint64_t spread_sig(const uint8_t *p, uint64_t n)
{
    if (n <= SIG_BYTES) {
        return head_sig(p, n);
    }
    uint64_t sig = 0, seen = 0;
    for (uint32_t i = 0; i < SPREAD_N; i++) {
        uint64_t piece = head_sig(p + spread_at(n, i), SPREAD_BYTES);
        seen |= piece;
        sig = (sig ^ piece) * 0x9E3779B97F4A7C15ull + i + 1;
        sig ^= sig >> 29;
    }
    return !seen ? 0 : sig ? sig : 1;
}

/* Whether all that spread_sig would read is mapped (page_mapped). */
static bool spread_mapped(const uint8_t *p, uint64_t n)
{
    if (n <= SIG_BYTES) {
        return n && page_mapped(p) && page_mapped(p + n - 1);
    }
    for (uint32_t i = 0; i < SPREAD_N; i++) {
        const uint8_t *piece = p + spread_at(n, i);
        if (!page_mapped(piece) || !page_mapped(piece + SPREAD_BYTES - 1)) {
            return false;
        }
    }
    return true;
}

/* The first pair of words from byte `from` on (a multiple of 128) that differ
   between a unit's two chunks; at is MARK_NONE if there is none. Pages that
   are not mapped are left out. */
static MarkPair mark_pair(const uint8_t *p, uint64_t n, uint64_t from)
{
    const uint8_t *unit = p + from;
    const uint8_t *const end = p + (n & ~127ull);
    while (unit < end) {
        const uint64_t rest = 0x1000 - ((uintptr_t)unit & 0xFFF), left = (uint64_t)(end - unit);
        const uint8_t *const stop = unit + (rest < left ? rest : left);
        for (unit = page_mapped(unit) ? unit : stop; unit < stop; unit += 128) {
            const volatile uint32_t *const w = (const volatile uint32_t *)unit;
            for (uint32_t k = 8; k < 16; k++) {
                const uint32_t a = w[k], b = w[k + 8];
                if (a != b) {
                    return (MarkPair){.at = (uint32_t)((uint64_t)(unit - p) / 4) + k, a, b};
                }
            }
        }
    }
    return (MarkPair){.at = MARK_NONE};
}

/* Whether the n bytes at p still have that pair. */
static bool pair_holds(const MarkPair *m, const uint8_t *p, uint64_t n)
{
    const uint64_t at = (uint64_t)m->at * 4;
    const volatile uint32_t *const w = (const volatile uint32_t *)(p + at);
    return at + 36 <= n && page_mapped(p + at) && w[0] == m->a && w[8] == m->b;
}

/* Marks n bytes of converted storage: one pair from the start on, and one
   from the middle on unless the first is there already. */
static void mark_take(TiledMark *m, const uint8_t *p, uint64_t n)
{
    const uint64_t middle = (n / 2) & ~127ull;
    m->sig = spread_sig(p, n);
    m->first = mark_pair(p, n, 0);
    m->second = (uint64_t)m->first.at * 4 < middle ? mark_pair(p, n, middle)
                                                   : (MarkPair){.at = MARK_NONE};
}

/* Whether n bytes of storage still are what the mark was taken from. A mark
   without a pair says no: converting that data again changes nothing, and
   newer data between the samples is not missed. */
static bool mark_holds(const TiledMark *m, const uint8_t *p, uint64_t n)
{
    return m->first.at != MARK_NONE && spread_sig(p, n) == m->sig && pair_holds(&m->first, p, n) &&
           (m->second.at == MARK_NONE || pair_holds(&m->second, p, n));
}

static TiledDone *done_way(uint64_t cpu, uint32_t way)
{
    uint32_t hash = (uint32_t)(((cpu >> 7) * 0x9E3779B97F4A7C15ull) >> 40);
    return &g_done[(hash + way) % DONE_MAX];
}

/* How readily a place in the table is given up: the older its note, the
   sooner, and a free one before any. Lock held. */
static uint64_t done_spare(const TiledDone *d)
{
    return d->cpu ? g_done_stamp - d->stamp : UINT64_MAX;
}

/* Notes storage converted whole, over the note there is of the same storage
   if there is one. Lock held. */
static void done_note(uint64_t cpu, uint64_t size, uint64_t skip, const TiledMark *m, bool flush)
{
    if (!cpu || size > UINT32_MAX || skip >= size) {
        return;
    }
    TiledDone *place = done_way(cpu, 0);
    for (uint32_t way = 0; way < DONE_WAYS; way++) {
        TiledDone *d = done_way(cpu, way);
        if (d->cpu == cpu && d->size == size && d->skip == skip) {
            place = d;
            break;
        }
        if (done_spare(d) > done_spare(place)) {
            place = d;
        }
    }
    place->cpu = cpu;
    place->size = (uint32_t)size;
    place->skip = (uint32_t)skip;
    place->stamp = g_done_stamp++;
    place->flush = flush;
    place->mark = *m;
}

/* The longest note of data converted before that still is at cpu, in the room
   bytes the pool has from there; NULL: none. It may be of a texture with fewer
   or more levels over the same data. Lock held. */
static const TiledDone *done_longest(const uint8_t *cpu, uint64_t room)
{
    const TiledDone *best = NULL;
    for (uint32_t way = 0; way < DONE_WAYS; way++) {
        const TiledDone *const d = done_way((uint64_t)(uintptr_t)cpu, way);
        if (d->cpu != (uint64_t)(uintptr_t)cpu || d->size > room || d->skip >= d->size ||
            (best && d->size <= best->size)) {
            continue;
        }
        const uint8_t *const kept = cpu + d->skip;
        const uint64_t n = d->size - d->skip;
        if (spread_mapped(kept, n) && mark_holds(&d->mark, kept, n)) {
            best = d;
        }
    }
    return best;
}

/* The candidates. Each has its number (from 1 on) in its texture's record,
   which is 0 for a texture that is none. A texture that is made or drawn into
   looks there without the lock: 0 is final for it, anything else is not. */

static void tiled_number(const TiledTex *e, uint32_t number)
{
    NvnTexHost *const h = nvn_tex_host(e->tex);
    if (h) {
        __atomic_store_n(&h->tiled, (uint16_t)number, __ATOMIC_RELAXED);
    }
}

/* e is a candidate no more, and the last one takes its place. Lock held. */
static void tiled_remove(TiledTex *e)
{
    const TiledTex *const last = &g_tiled[--g_tiled_n];
    tiled_number(e, 0);
    __atomic_fetch_sub(&g_tiled_in_pool[pool_ix(e->pool)], 1, __ATOMIC_RELAXED);
    if (e != last) {
        *e = *last;
        tiled_number(e, (uint32_t)(e - g_tiled) + 1);
    }
}

/* The candidate of a texture slot, NULL: it has none. Lock held. */
static TiledTex *tiled_of(uint32_t tex)
{
    const NvnTexHost *const h = nvn_tex_host(tex);
    const uint32_t number = h ? __atomic_load_n(&h->tiled, __ATOMIC_RELAXED) : 0;
    return number ? &g_tiled[number - 1] : NULL;
}

/* The candidate whose storage starts at that offset of a pool, NULL if there
   is none. Lock held. */
static TiledTex *tiled_at(uint32_t pool, uint64_t base)
{
    for (TiledTex *e = g_tiled; e < &g_tiled[g_tiled_n]; e++) {
        if (e->pool == pool && e->base == base) {
            return e;
        }
    }
    return NULL;
}

/* Whether the CPU can write this texture's data in Switch 2 order. */
static bool tiled_layout(const NvnTex *t)
{
    return t->target != NVN_TARGET_BUFFER && t->off >= 0 && !(t->off & 127) &&
           !(t->flags & (NVN_TEX_LINEAR | NVN_TEX_LINEAR_RENDER_TARGET | NVN_TEX_COMPRESSIBLE |
                         NVN_TEX_DISPLAY));
}

/* Whether t, but for skip bytes, is whole units in memory the CPU sees. */
static bool tiled_reachable(const NvnTex *t, uint64_t skip)
{
    const NvnPool *const p = t->pool;
    return p && p->magic == NVN_POOL_MAGIC && p->mem && !(p->flags & NVN_POOL_CPU_NO_ACCESS) &&
           skip < t->storage_size && !((t->storage_size | skip) & 127);
}

/* Whether the candidate `old` makes room for a new texture from the same start
   on to `end`, whose init converts what is new: if old was done at its own
   init and is shorter, or the game wrote something else there since. Lock
   held. */
static bool tiled_outdated(const TiledTex *old, const uint8_t *mem, uint64_t end)
{
    return old->at_init &&
           (old->end < end || !mark_holds(&old->mark, mem + old->off, old->end - old->off));
}

/* Makes room in the full list: the oldest candidate whose data an init has
   converted goes, else the oldest of all. The places are gone through in turn.
   The last one is left out: that is the newest, and it moves to the place that
   becomes free (tiled_remove), where its turn is a whole round away. Lock
   held. */
static void tiled_evict(void)
{
    enum { PLACES = TILED_MAX - 1 };
    static uint32_t turn;
    uint32_t at = turn;
    for (uint32_t i = 0; i < PLACES; i++) {
        if (g_tiled[(turn + i) % PLACES].at_init) {
            at = (turn + i) % PLACES;
            break;
        }
    }
    tiled_remove(&g_tiled[at]);
    turn = (at + 1) % PLACES;
}

/* A texture was made, with skip bytes of levels left out: whether it is a
   candidate now. init: if so, tiled_init runs for it next (asset_tex). */
static bool tiled_add(const NvnTex *t, bool init, uint64_t skip)
{
    if (!nvn_tex_host(t->slot) || !tiled_layout(t) || !tiled_reachable(t, skip)) {
        return false;
    }
    const uint32_t pool = t->pool->slot;
    const uint64_t base = (uint64_t)t->off, end = base + t->storage_size;
    o2n_spin_lock(&g_tiled_lock);
    /* Of two over one storage only one converts it, mostly the first. The new
       one cannot without its init: a later flush would then swap back what
       the first had done. */
    TiledTex *const old = tiled_at(pool, base);
    const bool ours = !old || (init && tiled_outdated(old, t->pool->mem, end));
    if (!ours) {
        g_tiled_stat.alias++;
    } else {
        if (old) {
            g_tiled_stat.took_over++;
            tiled_remove(old);
        } else if (g_tiled_n == TILED_MAX) {
            g_tiled_stat.full++;
            tiled_evict();
        }
        TiledTex *const e = &g_tiled[g_tiled_n++];
        *e = (TiledTex){.tex = t->slot, .pool = pool, .base = base, .gpu = t->gpu};
        e->off = base + skip;
        e->end = end;
        __atomic_fetch_add(&g_tiled_in_pool[pool_ix(pool)], 1, __ATOMIC_RELAXED);
        g_tiled_stat.made++;
        tiled_number(e, g_tiled_n);
    }
    o2n_spin_unlock(&g_tiled_lock);
    return ours;
}

/* Another candidate done at its init over a part of e's storage, from another
   start; NULL if there is none. Lock held. */
static const TiledTex *tiled_overlap(const TiledTex *e)
{
    for (const TiledTex *o = g_tiled; o < &g_tiled[g_tiled_n]; o++) {
        if (o->at_init && o->pool == e->pool && o->off != e->off && o->off < e->end &&
            e->off < o->end) {
            return o;
        }
    }
    return NULL;
}

/* Puts candidate e, whose storage is at mem with room bytes of pool from there
   on, in the Switch 1 order, but for the part an earlier texture converted.
   Says how that went, for the log. Lock held. */
static const char *tiled_init_convert(TiledTex *e, uint8_t *mem, uint64_t room)
{
    const uint64_t size = e->end - e->base, skip = e->off - e->base;
    const TiledDone *const done = done_longest(mem, room);
    const uint64_t before = done ? done->size : 0;
    const char *how;
    e->found = before >= size;
    if (e->found) {
        g_tiled_stat.found++;
        how = done->flush ? "not touched: an earlier flush had converted it"
                          : "not touched: an earlier init had converted it";
    } else {
        const uint64_t from = before > skip ? before : skip;
        const bool changed = swap_chunks(mem + from, size - from);
        dcache_flush(mem + from, size - from);
        g_tiled_stat.init++;
        g_tiled_stat.init_bytes += size - from;
        g_tiled_stat.init_grown += before != 0;
        how = before    ? "converted past the part converted before"
              : changed ? "converted there"
                        : "converted there, which changed nothing";
    }
    mark_take(&e->mark, mem + skip, size - skip);
    if (!e->found) {
        done_note((uint64_t)(uintptr_t)mem, size, skip, &e->mark, false);
    }
    e->at_init = true;
    e->lo = e->off; /* all of it is done */
    e->hi = e->end;
    return how;
}

/* Whether that gets a line: the first conversions (the self-test's are among
   them), then some of 512 KiB or more. Lock held. */
static bool tiled_init_due(bool found, uint64_t size)
{
    if (found) {
        return g_tiled_stat.found <= TILED_LINES_RARE;
    }
    if (g_tiled_stat.init <= TILED_LINES) {
        return true;
    }
    return size >= 0x80000 && ++g_tiled_stat.init_big <= TILED_LINES_RARE;
}

/* Converts what the storage of a new candidate (tiled_add) holds at
   nvnTextureInitialize, but for the part an earlier texture converted: that
   counts to its end, levels it left out included, as they are given back.
   A candidate done at its init that overlaps this one from another start is
   only reported. */
static void tiled_init(const NvnTex *t, uint64_t skip)
{
    const NvnPool *p = t->pool;
    const uint64_t off = (uint64_t)t->off, size = t->storage_size;
    uint8_t *const mem = p->mem + off;
    if (skip >= size || !head_sig(mem + skip, size - skip)) {
        return; /* empty: the data comes later, with a flush */
    }
    const char *how = NULL; /* for the lines, which are written without the lock */
    uint64_t other_off = 0, other_end = 0;
    uint32_t other = 0;
    o2n_spin_lock(&g_tiled_lock);
    TiledTex *const e = tiled_of(t->slot);
    if (e) {
        how = tiled_init_convert(e, mem, p->size - off);
        const TiledTex *const o = tiled_overlap(e);
        if (o && ++g_tiled_stat.overlaps <= TILED_LINES) {
            other = o->tex;
            other_off = o->off;
            other_end = o->end;
        }
        how = tiled_init_due(e->found, size) ? how : NULL;
    }
    o2n_spin_unlock(&g_tiled_lock);

    if (how) {
        O2N_INFO("NVN: texture %u (format 0x%x, %dx%d, %d levels) came with Switch 2 tiled data "
                 "at its init (pool %u + 0x%lx, 0x%lx bytes): %s",
                 t->slot, t->format, t->width, t->height, t->levels, p->slot, (unsigned long)off,
                 (unsigned long)size, how);
    }
    if (other) {
        O2N_INFO("NVN: textures %u (pool %u + 0x%lx..0x%lx) and %u (+ 0x%lx..0x%lx) share memory "
                 "and both brought data at their init; what still was the other's data there was "
                 "converted a second time",
                 t->slot, p->slot, (unsigned long)off, (unsigned long)(off + size), other,
                 (unsigned long)other_off, (unsigned long)other_end);
    }
}

/* The texture is finalized, or the GPU writes it (gpu_write). */
static void tiled_drop(const NvnTex *t, bool gpu_write)
{
    const NvnTexHost *h = t && t->magic == NVN_TEX_MAGIC ? nvn_tex_host(t->slot) : NULL;
    if (h && __atomic_load_n(&h->tiled, __ATOMIC_RELAXED)) { /* it was a candidate just now */
        o2n_spin_lock(&g_tiled_lock);
        TiledTex *const e = tiled_of(t->slot);
        if (e) {
            tiled_remove(e);
            g_tiled_stat.gpu_wrote += gpu_write;
        }
        o2n_spin_unlock(&g_tiled_lock);
    }
}

/* What the log lines say about a candidate's texture. */
typedef struct {
    uint32_t format, width, height;
} TiledShape;

static TiledShape tiled_shape(const TiledTex *e)
{
    const NvnTexHost *h = nvn_tex_host(e->tex);
    return h ? (TiledShape){h->format, h->width, h->height} : (TiledShape){0};
}

/* A flush over a candidate converted at init: counts whether it still holds
   what the init left there (same), or the game wrote it again. Lock held. */
static void tiled_flush_note(const TiledTex *e, bool same)
{
    const TiledShape s = tiled_shape(e);
    if (same && ++g_tiled_stat.flushed_same <= TILED_LINES_RARE) {
        O2N_INFO("NVN: texture %u (format 0x%x, %ux%u; pool %u + 0x%lx, 0x%lx bytes): the game "
                 "flushed it, but the data is still that from its init%s, so it is left alone",
                 e->tex, s.format, s.width, s.height, e->pool, (unsigned long)e->base,
                 (unsigned long)(e->end - e->base), e->found ? " (found converted there)" : "");
    }
    g_tiled_stat.rewritten += !same;
    if (!same && e->found && ++g_tiled_stat.found_rewritten <= TILED_LINES_RARE) {
        O2N_INFO("NVN: texture %u (format 0x%x, %ux%u; pool %u + 0x%lx): it was already converted "
                 "at init, and the game wrote new data before the flush: that is converted now",
                 e->tex, s.format, s.width, s.height, e->pool, (unsigned long)e->base);
    }
}

static bool swap_range(uint8_t *mem, uint64_t from, uint64_t to)
{
    return from < to && swap_chunks(mem + from, to - from);
}

/* Converts [a, b) of the pool, a part of e's storage in whole units, but for
   what is done already; whether that changed anything. Lock held. */
static bool tiled_convert(TiledTex *e, uint8_t *mem, uint64_t a, uint64_t b)
{
    const uint64_t lo = e->lo, hi = e->hi;
    if (lo == hi) { /* nothing is done yet */
        if (!swap_range(mem, a, b)) {
            return false;
        }
    } else {
        const bool front = swap_range(mem, a, b < lo ? b : lo);
        const bool back = swap_range(mem, a > hi ? a : hi, b);
        if (!front && !back) {
            return false;
        }
        if (a <= hi && lo <= b) {
            a = a < lo ? a : lo;
            b = b > hi ? b : hi;
        } else {
            /* There is a gap, and only one range is kept: the larger. A later
               flush over the other part would swap it back; counted. */
            g_tiled_stat.split++;
            if (b - a <= hi - lo) {
                return true;
            }
        }
    }
    e->lo = a;
    e->hi = b;
    return true;
}

/* All of candidate e's storage was converted by flushes, the last of them
   over [lo, hi): that is noted, for later textures. Lock held. */
static void tiled_flushed_whole(TiledTex *e, const uint8_t *mem, uint64_t lo, uint64_t hi)
{
    const uint64_t skip = e->off - e->base, size = e->end - e->base;
    if (g_tiled_stat.whole++ < TILED_LINES) {
        const TiledShape s = tiled_shape(e);
        O2N_INFO("NVN: the game flushed texture %u (format 0x%x, %ux%u) in the Switch 2's tiling, "
                 "so it was converted (pool %u offset 0x%lx, 0x%lx bytes; flush 0x%lx + 0x%lx)",
                 e->tex, s.format, s.width, s.height, e->pool, (unsigned long)e->off,
                 (unsigned long)(size - skip), (unsigned long)lo, (unsigned long)(hi - lo));
    }
    mark_take(&e->mark, mem + e->off, size - skip);
    done_note((uint64_t)(uintptr_t)(mem + e->base), size, skip, &e->mark, true);
    g_tiled_stat.flush_noted++;
}

/* A flush over [lo, hi) of the pool, which touches candidate e. True if e is
   through: all of it is converted, or is still as its init left it. Lock
   held. */
static bool tiled_flush_one(TiledTex *e, const NvnPool *p, uint64_t lo, uint64_t hi)
{
    uint8_t *const mem = p->mem;
    if (e->at_init) {
        const bool same = mark_holds(&e->mark, mem + e->off, e->end - e->off);
        tiled_flush_note(e, same);
        if (same) {
            return true;
        }
        e->at_init = e->found = false; /* from here on like any other */
        e->lo = e->hi = 0;
    }
    /* The part of the storage, in whole units counted from its start. */
    const uint64_t first = lo > e->off ? (lo - e->off) & ~127ull : 0;
    const uint64_t stop = hi < e->end ? hi : e->end;
    const uint64_t a = e->off + first, b = e->off + ((stop - e->off + 127) & ~127ull);
    const bool changed = tiled_convert(e, mem, a, b);
    g_tiled_stat.bytes += changed ? b - a : 0;
    if (e->lo == e->off && e->hi == e->end) {
        tiled_flushed_whole(e, mem, lo, hi);
        return true;
    }
    if (changed && g_tiled_stat.partial++ < TILED_LINES) {
        O2N_INFO("NVN: texture %u: only 0x%lx..0x%lx of its 0x%lx..0x%lx was flushed, and only "
                 "that is converted",
                 e->tex, (unsigned long)a, (unsigned long)b, (unsigned long)e->off,
                 (unsigned long)e->end);
    }
    return false;
}

/* nvnMemoryPoolFlushMappedRange of [off, off + n) in p, before the flush
   itself: converts the part of each candidate's storage in it. */
static void tiled_flush(const NvnPool *p, int64_t off, size_t n)
{
    if (!__atomic_load_n(&g_tiled_n, __ATOMIC_RELAXED)) {
        return;
    }
    if (!p || p->magic != NVN_POOL_MAGIC || !p->mem || off < 0 || !n ||
        !__atomic_load_n(&g_tiled_in_pool[pool_ix(p->slot)], __ATOMIC_RELAXED)) {
        return;
    }
    const uint64_t lo = (uint64_t)off, hi = lo + n;
    o2n_spin_lock(&g_tiled_lock);
    for (uint32_t i = 0; i < g_tiled_n;) {
        TiledTex *const e = &g_tiled[i];
        const bool touched = e->pool == p->slot && lo < e->end && e->off < hi;
        if (touched && tiled_flush_one(e, p, lo, hi)) {
            tiled_remove(e); /* the last one is here now */
        } else {
            i++;
        }
    }
    o2n_spin_unlock(&g_tiled_lock);
}

/* A GPU buffer copy or clear of n bytes at dst. Tiled data that comes that
   way is not converted; the log says so, for the first candidate it hits. */
static void tiled_copied(uint64_t dst, size_t n)
{
    if (!__atomic_load_n(&g_tiled_n, __ATOMIC_RELAXED)) {
        return;
    }
    uint32_t told = 0; /* the texture to log */
    o2n_spin_lock(&g_tiled_lock);
    const TiledTex *e = g_tiled, *const end = &g_tiled[g_tiled_n];
    while (e < end && (!e->gpu || dst >= e->gpu + (e->end - e->off) || dst + n <= e->gpu)) {
        e++;
    }
    if (e < end && ++g_tiled_stat.copies <= TILED_LINES) {
        told = e->tex;
    }
    o2n_spin_unlock(&g_tiled_lock);
    if (told) {
        O2N_INFO("NVN: texture %u: the GPU copies a buffer of 0x%lx bytes into it; if that "
                 "is tiled as on a Switch 2 it will look wrong, for nothing converts it on "
                 "this way",
                 told, (unsigned long)n);
    }
}

/* Status thread: the counters, if textures were converted since the last
   time; at the stop if there ever was a candidate. */
static void tiled_summary(bool final)
{
    static uint64_t whole_seen, init_seen;
    o2n_spin_lock(&g_tiled_lock);
    __typeof__(g_tiled_stat) s = g_tiled_stat;
    uint32_t waiting = g_tiled_n;
    o2n_spin_unlock(&g_tiled_lock);
    uint64_t inits = s.init + s.found;
    bool news = s.whole != whole_seen || inits != init_seen;
    whole_seen = s.whole;
    init_seen = inits;
    if (final ? !s.made : !news) {
        return;
    }
    O2N_INFO("NVN: Switch 2 tiled CPU data: %lu textures may bring it; converted whole at a "
             "flush %lu (%lu MiB), not yet %u, GPU's own data %lu, no room in the list %lu; "
             "flushed in parts %lu, aliases %lu, GPU copies in %lu",
             (unsigned long)s.made, (unsigned long)s.whole, (unsigned long)(s.bytes >> 20),
             waiting, (unsigned long)s.gpu_wrote, (unsigned long)s.full, (unsigned long)s.split,
             (unsigned long)s.alias, (unsigned long)s.copies);
    /* In two lines: one holds O2N_LOG_LINE_MAX bytes. */
    O2N_INFO("NVN: tiled CPU data at init: %lu converted (%lu MiB, %lu from an earlier "
             "texture's end on), %lu already done, %lu took over, %lu overlaps; later flushes: "
             "%lu with the same data, %lu with new; %lu flush conversions noted",
             (unsigned long)s.init, (unsigned long)(s.init_bytes >> 20),
             (unsigned long)s.init_grown, (unsigned long)s.found, (unsigned long)s.took_over,
             (unsigned long)s.overlaps, (unsigned long)s.flushed_same,
             (unsigned long)s.rewritten, (unsigned long)s.flush_noted);
}
