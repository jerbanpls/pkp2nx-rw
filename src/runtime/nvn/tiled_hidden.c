/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn.c, which includes it. */

/* --- Switch 2 tiled data in pools the CPU may not touch -----------------------------
 *
 * A pool without CPU access is flushed when it is made, so the game puts the
 * data there first: it reads a texture file, makes a pool over it (flags 0x21,
 * say, often of just that size) and the texture in it. No flush ever comes, so
 * the data is converted at nvnTextureInitialize, before the texture gets its
 * memory block. Only asset textures: the GPU makes the contents of others. A
 * pool keeps the ranges it had converted, so that a second texture over one,
 * a view say, does not swap it back.
 *
 * Late data. Where the swap changed nothing (lazy memory never mapped, or
 * only zeros), the data may come later all the same. Such pages stay pending.
 * At every submit, before commands that may read the texture run, one unit of
 * a pending page of each texture is probed on the service thread. Once one
 * has unequal chunks, all the texture's pending pages are swapped; those that
 * change are done, and are cleaned from the CPU's caches, as the game does
 * not do that for a coherent Switch 2. The others can be tried again, as
 * nothing changed in them. Pages stop being pending when the GPU writes into
 * the storage through any texture (it tiles by itself), when the texture or
 * its pool is finalized, and when PEND_PROBES submits found nothing. Textures
 * that shaders may store to or the video decoder writes have none.
 * What this misses: the rest of a page the game had written in part when it
 * was swapped, and late data with only equal chunks, which reads the same but
 * is not cleaned. */

#define HIDDEN_MAX 4096u          /* converted ranges */
#define PEND_MAX 512u             /* textures with pending pages */
#define PEND_WORDS 8192u          /* 64-bit words of page bits, for all of them */
#define PEND_PROBES 4096u         /* submits without new data until one is given up */
#define PEND_SWEEP_BYTES 0x400000u /* swapped per submit at most */

/* All under g_hidden_lock. */
static O2nSpin g_hidden_lock = O2N_SPIN_INIT;

typedef struct HiddenRange {
    uint32_t pool, serial;
    uint64_t off, end; /* in the pool */
} HiddenRange;
static HiddenRange g_hidden[HIDDEN_MAX];
static uint32_t g_hidden_n;
static uint64_t g_hidden_back_bytes; /* put back in Switch 2 order at pool finalize */
static uint32_t g_hidden_back_pools;

/* A texture with pending pages. Pages are those of the address space, so the
   first and the last may be partial; page i is bit i from word word0 on. */
typedef struct PendTex {
    uint8_t *base; /* the storage, at off of the pool */
    uint64_t off, size;
    uint32_t id, tex, pool, serial;
    uint32_t word0, words;
    uint32_t pages, left;    /* pages in all; still pending */
    uint32_t cursor, probes; /* where the next probe looks; probes since new data */
    bool ready;              /* nocpu_convert is through */
    bool filling;            /* new data was seen: the sweep swaps its pages */
} PendTex;
static PendTex g_pend[PEND_MAX];
static uint32_t g_pend_n, g_pend_last_id;
static uint16_t g_pend_in_pool[NVN_MAX_POOLS + 1]; /* entries, by pool_ix; read without the lock */
static uint64_t g_pend_bits[PEND_WORDS];
static uint32_t g_pend_used; /* words in use, from the start */

/* Counters, relaxed atomics. */
static uint64_t g_hidden_tex, g_hidden_bytes, g_hidden_again, g_hidden_zero;
static struct {
    uint64_t made, late, late_bytes, gave_up, gave_up_pages, stopped, full;
} g_pend_stat;
static uint32_t g_pend_any; /* there was ever a texture with pending pages */

#define COUNT(c, n) __atomic_add_fetch(&(c), (n), __ATOMIC_RELAXED)
#define COUNTED(c) __atomic_load_n(&(c), __ATOMIC_RELAXED)

/* The bytes from p to the end of its page, at most n. */
static uint64_t page_rest(const void *p, uint64_t n)
{
    uint64_t rest = 0x1000 - ((uintptr_t)p & 0xFFF);
    return rest < n ? rest : n;
}

static uint8_t *pend_page(const PendTex *e, uint32_t i, uint64_t *len)
{
    uint64_t at = i ? ((uint64_t)i << 12) - ((uintptr_t)e->base & 0xFFF) : 0;
    *len = page_rest(e->base + at, e->size - at);
    return e->base + at;
}

static bool pend_bit(const PendTex *e, uint32_t i)
{
    return (g_pend_bits[e->word0 + i / 64] >> (i % 64)) & 1;
}

/* The entry goes, and the last one takes its place. Its words are free at once
   if they are the last ones, else at the next pend_pack. Lock held. */
static void pend_remove(PendTex *e)
{
    if (g_pend_n == 1) {
        g_pend_used = 0;
    } else if (g_pend_used == e->word0 + e->words) {
        g_pend_used -= e->words;
    }
    __atomic_fetch_sub(&g_pend_in_pool[pool_ix(e->pool)], 1, __ATOMIC_RELAXED);
    *e = g_pend[--g_pend_n];
}

/* Closes the gaps removed entries left in g_pend_bits. Entries move down in
   the order of their words, so none lands on one that has not moved. Lock
   held. */
static void pend_pack(void)
{
    /* The entries by their first word. Mostly they are in that order: only a
       removal puts the last one elsewhere. The lock guards this too; it is not
       on the stack, which is a thread's of the game. */
    static uint16_t order[PEND_MAX];
    for (uint32_t n = 0; n < g_pend_n; n++) {
        uint32_t at = n;
        for (; at && g_pend[order[at - 1]].word0 > g_pend[n].word0; at--) {
            order[at] = order[at - 1];
        }
        order[at] = (uint16_t)n;
    }
    uint64_t *to = g_pend_bits;
    for (uint32_t k = 0; k < g_pend_n; k++) {
        PendTex *e = &g_pend[order[k]];
        const uint64_t *from = &g_pend_bits[e->word0];
        e->word0 = (uint32_t)(to - g_pend_bits);
        for (uint32_t left = e->words; left; left--) {
            *to++ = *from++;
            __asm__ volatile("" ::: "memory"); /* or it becomes a memmove call */
        }
    }
    g_pend_used = (uint32_t)(to - g_pend_bits);
}

/* Whether there is an entry free, and words of page bits for it. Lock held. */
static bool pend_room(uint32_t words)
{
    if (g_pend_used + words > PEND_WORDS) {
        pend_pack();
    }
    return g_pend_used + words <= PEND_WORDS && g_pend_n < PEND_MAX;
}

/* A new entry for the size bytes at base, no page pending yet: its id, 0 if
   there is no room. Lock held. */
static uint32_t pend_add(uint8_t *base, uint64_t off, uint64_t size, uint32_t pool,
                         uint32_t serial)
{
    const uint64_t in_page = (uintptr_t)base & 0xFFF;
    const uint32_t pages = (uint32_t)((in_page + size + 0xFFF) >> 12), words = (pages + 63) / 64;
    if (!pend_room(words)) {
        return 0;
    }
    g_pend_last_id++;
    g_pend_last_id += g_pend_last_id == 0; /* 0 says there is none */
    PendTex *const e = &g_pend[g_pend_n++];
    *e = (PendTex){.id = g_pend_last_id, .pool = pool, .serial = serial};
    __atomic_fetch_add(&g_pend_in_pool[pool_ix(pool)], 1, __ATOMIC_RELAXED);
    e->base = base;
    e->off = off;
    e->size = size;
    e->pages = pages;
    e->words = words;
    e->word0 = g_pend_used;
    g_pend_used += words;
    o2n_memset(&g_pend_bits[e->word0], 0, words * sizeof(g_pend_bits[0]));
    return e->id;
}

/* The entry with that id, NULL if it was removed. Lock held. */
static PendTex *pend_find(uint32_t id)
{
    PendTex *e = g_pend;
    PendTex *const end = e + g_pend_n;
    while (e < end && e->id != id) {
        e++;
    }
    return e < end ? e : NULL;
}

/* The texture of nocpu_convert's entry id got its slot; 0: it was not made,
   and the entry goes. */
static void nocpu_pend_bind(uint32_t id, uint32_t slot)
{
    if (!id) {
        return;
    }
    o2n_spin_lock(&g_hidden_lock);
    PendTex *e = pend_find(id);
    if (e && slot) {
        e->tex = slot;
    } else if (e) {
        pend_remove(e);
    }
    o2n_spin_unlock(&g_hidden_lock);
}

/* Stops the entries of texture slot tex, or with tex 0 those that touch
   [lo, hi) of the pool with this slot and serial (NULL: with any serial).
   Lock held. */
static void pend_stop(uint32_t tex, uint32_t pool, const uint32_t *serial, uint64_t lo,
                      uint64_t hi)
{
    for (uint32_t i = g_pend_n; i-- > 0;) {
        PendTex *e = &g_pend[i];
        if (tex ? e->tex == tex
                : e->pool == pool && (!serial || e->serial == *serial) && lo < e->off + e->size &&
                      e->off < hi) {
            COUNT(g_pend_stat.stopped, 1);
            pend_remove(e);
        }
    }
}

/* Whether there was ever anything pending: most games have none. */
static bool pend_any(void)
{
    return __atomic_load_n(&g_pend_any, __ATOMIC_RELAXED);
}

/* The texture is finalized: its own pages stop being pending. */
static void nocpu_pend_tex_gone(const NvnTex *t)
{
    if (pend_any() && t->slot) {
        o2n_spin_lock(&g_hidden_lock);
        pend_stop(t->slot, 0, NULL, 0, 0);
        o2n_spin_unlock(&g_hidden_lock);
    }
}

/* The GPU writes the texture: the pages of every texture over its storage stop
   being pending. Each bind of a render target comes here, so a pool without
   any costs one load. */
static void nocpu_pend_written(const NvnTex *t)
{
    const bool good = t && t->magic == NVN_TEX_MAGIC && pend_any();
    const NvnPoolHost *const h = good ? pool_host(t->pool) : NULL;
    if (h && t->off >= 0 &&
        __atomic_load_n(&g_pend_in_pool[pool_ix(t->pool->slot)], __ATOMIC_RELAXED)) {
        const uint64_t off = (uint64_t)t->off;
        o2n_spin_lock(&g_hidden_lock);
        pend_stop(0, t->pool->slot, &h->serial, off, off + t->storage_size);
        o2n_spin_unlock(&g_hidden_lock);
    }
}

/* nvnMemoryPoolFinalize: after this the sweep reads none of the pool's
   memory, and the game may free it. */
static void nocpu_pend_pool_gone(uint32_t pool)
{
    if (pend_any()) {
        o2n_spin_lock(&g_hidden_lock);
        pend_stop(0, pool, NULL, 0, UINT64_MAX);
        o2n_spin_unlock(&g_hidden_lock);
    }
}

/* The first converted range from number i on that is in the pool with this
   slot and serial; g_hidden_n if there is none. Lock held. */
static uint32_t hidden_next(uint32_t i, uint32_t pool, uint32_t serial)
{
    for (; i < g_hidden_n; i++) {
        const HiddenRange *r = &g_hidden[i];
        if (r->pool == pool && r->serial == serial) {
            break;
        }
    }
    return i;
}

/* Whether any texture's data was converted in that pool. */
static bool nocpu_pool_has(uint32_t pool, uint32_t serial)
{
    if (!COUNTED(g_hidden_tex)) {
        return false; /* in none */
    }
    o2n_spin_lock(&g_hidden_lock);
    const bool has = hidden_next(0, pool, serial) != g_hidden_n;
    o2n_spin_unlock(&g_hidden_lock);
    return has;
}

/* Room in g_hidden: forgets the ranges of pools that are gone. Lock held. */
static void hidden_compact(void)
{
    uint32_t kept = 0;
    for (uint32_t i = 0; i < g_hidden_n; i++) {
        const NvnPoolHost *h = &g_nvn.pools[g_hidden[i].pool - 1];
        if (__atomic_load_n(&h->used, __ATOMIC_RELAXED) && h->serial == g_hidden[i].serial) {
            g_hidden[kept++] = g_hidden[i];
        }
    }
    g_hidden_n = kept;
}

/* swap_chunks for memory whose mapping may turn uncached: lines the CPU
   still holds go to memory first, and the result after. */
static bool swap_through(uint8_t *p, uint64_t n)
{
    dcache_flush(p, n);
    bool changed = swap_chunks(p, n);
    dcache_flush(p, n);
    return changed;
}

/* The pending pages of a converted range, NULL if it has none. Lock held. */
static const PendTex *hidden_pend(const HiddenRange *r)
{
    for (const PendTex *e = g_pend; e < &g_pend[g_pend_n]; e++) {
        if (e->pool == r->pool && e->serial == r->serial && e->off == r->off) {
            return e;
        }
    }
    return NULL;
}

/* Swaps a converted range of the pool at mem back; how many bytes. Left alone
   is what was never swapped: pages without memory and pages still pending.
   Lock held. */
static uint64_t hidden_back(const HiddenRange *r, uint8_t *mem)
{
    const PendTex *const pend = hidden_pend(r);
    uint64_t back = 0;
    uint32_t page = 0;
    for (uint64_t at = r->off, len; at < r->end; at += len, page++) {
        len = page_rest(mem + at, r->end - at);
        const bool pending = pend && page < pend->pages && pend_bit(pend, page);
        if (!pending && page_mapped(mem + at)) {
            swap_through(mem + at, len);
            back += len;
        }
    }
    return back;
}

/* A pool is finalized, and its converted textures are turned back to the
   Switch 2's order. A console leaves the bytes alone, so a game can put a
   pool and textures there once more and rely on what is in memory; the init
   then converts it, and would spoil data that still was converted. Where the
   GPU wrote, the swap is wrong here but the next one takes it back. On the
   service thread, between the end of the pool's GPU blocks and the hashing or
   giving back of its memory (fin_keep); the sweep shares that thread and so
   cannot be in the middle of its work. */
void o2n_nvn_nocpu_pool_gone(uint32_t slot)
{
    const NvnPoolHost *h = pool_at(slot);
    if (!h || !COUNTED(g_hidden_tex)) {
        return;
    }
    uint8_t *const mem = h->cpu;
    const uint32_t serial = h->serial;
    uint64_t bytes = 0;
    o2n_spin_lock(&g_hidden_lock);
    const uint32_t ranges = g_hidden_n;
    g_hidden_n = 0;
    for (const HiddenRange *r = g_hidden; r < &g_hidden[ranges]; r++) {
        if (r->pool != slot || r->serial != serial) {
            g_hidden[g_hidden_n++] = *r;
        } else if (mem) {
            bytes += hidden_back(r, mem);
        }
    }
    pend_stop(0, slot, NULL, 0, UINT64_MAX);
    if (bytes) {
        g_hidden_back_bytes += bytes;
        g_hidden_back_pools++;
    }
    o2n_spin_unlock(&g_hidden_lock);
}

/* Looks at one unit of the next pending page: has it unequal chunks, that
   is, new data? Lock held. */
static bool pend_probe(PendTex *e)
{
    uint32_t i = e->cursor % e->pages, tried = 0;
    while (!pend_bit(e, i)) {
        if (++tried == e->pages) {
            return false;
        }
        i = i + 1 == e->pages ? 0 : i + 1;
    }
    e->cursor = i + 1; /* the next probe takes the page after this one */
    uint64_t len;
    const uint8_t *p = pend_page(e, i, &len);
    if (len < 128 || !page_mapped(p)) { /* no whole unit, or a read would map it */
        return false;
    }
    const uint64_t *unit = (const uint64_t *)(p + (uint64_t)(e->probes * 7u) % (len / 128) * 128);
    uint64_t differ = 0;
    for (int k = 4; k < 8; k++) {
        differ |= unit[k] ^ unit[k + 4];
    }
    return differ != 0;
}

/* Swaps the entry's pending pages; false if it ran out of budget first. Lock
   held. */
static bool pend_exchange(PendTex *e, uint64_t *budget)
{
    for (uint32_t i = 0; i < e->pages; i++) {
        uint64_t size;
        uint8_t *p = pend_page(e, i, &size);
        bool todo = pend_bit(e, i) && page_mapped(p);
        if (todo && size > *budget) {
            return false;
        }
        if (todo) {
            *budget -= size;
            dcache_flush(p, size); /* what the GPU wrote, not an old line */
        }
        if (todo && swap_chunks(p, size)) {
            dcache_flush(p, size);
            g_pend_bits[e->word0 + i / 64] &= ~(1ull << (i % 64));
            e->left--;
            e->probes = 0;
            COUNT(g_pend_stat.late_bytes, size);
        }
    }
    return true;
}

/* One entry's turn at a submit; false when it is done with. Lock held. */
static bool pend_turn(PendTex *e, uint64_t *budget)
{
    const NvnPoolHost *h = &g_nvn.pools[e->pool - 1];
    if (!__atomic_load_n(&h->used, __ATOMIC_ACQUIRE) || h->serial != e->serial) { /* pool gone */
        COUNT(g_pend_stat.stopped, 1);
        return false;
    }
    if (!e->filling) {
        if (++e->probes > PEND_PROBES) {
            COUNT(g_pend_stat.gave_up, 1);
            COUNT(g_pend_stat.gave_up_pages, e->left);
            return false;
        }
        e->filling = pend_probe(e);
    }
    if (e->filling && *budget) {
        /* Once through, what did not change waits for more data. */
        e->filling = !pend_exchange(e, budget);
        if (!e->left) {
            COUNT(g_pend_stat.late, 1);
            return false;
        }
    }
    return true;
}

/* Service thread, at each submit, before its commands run. */
void o2n_nvn_nocpu_sweep(void)
{
    if (!pend_any()) {
        return;
    }
    uint64_t budget = PEND_SWEEP_BYTES; /* of all entries together */
    o2n_spin_lock(&g_hidden_lock);
    for (PendTex *e = g_pend; e < g_pend + g_pend_n;) {
        const bool stays = !e->ready || pend_turn(e, &budget);
        if (stays) {
            e++;
        } else {
            pend_remove(e); /* and the one that is here now has its turn */
        }
    }
    o2n_spin_unlock(&g_hidden_lock);
}

static bool all_zero(const uint8_t *p, uint64_t n)
{
    const uint64_t *w = (const uint64_t *)p;
    uint64_t i = 0;
    while (i < n / 8 && !w[i]) {
        i++;
    }
    return i == n / 8;
}

/* Whether t is an asset texture whose storage, but for skip bytes, lies in a
   pool the CPU cannot see, tiled for a Switch 2. */
static bool hidden_wanted(const NvnTex *t, const NvnPoolHost *h, uint64_t skip, uint64_t size)
{
    const NvnPool *const p = t->pool; /* h is its record */
    const uint32_t hidden = p->flags & (NVN_POOL_CPU_NO_ACCESS | NVN_POOL_VIRTUAL);
    if (!h || !p->mem || hidden != NVN_POOL_CPU_NO_ACCESS || !asset_tex(t) || !tiled_layout(t)) {
        return false;
    }
    const uint64_t off = (uint64_t)t->off;
    return skip < size && off <= p->size && size <= p->size - off;
}

/* Enters [off, end) of t's pool, whose serial is given, as converted: from
   here on no other texture converts it. False if some of it was already, or
   there is no room for it. *pend: the id of its pending pages, 0 for none. */
static bool hidden_claim(const NvnTex *t, uint32_t serial, uint64_t off, uint64_t end,
                         uint32_t *pend)
{
    const NvnPool *p = t->pool;
    /* No pending pages where the GPU makes the data: textures shaders store
       to or the decoder writes, and pools that can give memory back. */
    const bool gpu_made = (t->flags & (NVN_TEX_IMAGE | NVN_TEX_VIDEO_DECODE)) ||
                          (p->flags & (NVN_POOL_PHYSICAL | NVN_POOL_COMPRESSIBLE));
    bool again = false, room = false;
    *pend = 0;
    o2n_spin_lock(&g_hidden_lock);
    for (uint32_t i = hidden_next(0, p->slot, serial); i < g_hidden_n && !again;
         i = hidden_next(i + 1, p->slot, serial)) {
        again = off < g_hidden[i].end && g_hidden[i].off < end;
    }
    if (again) {
        COUNT(g_hidden_again, 1);
    } else {
        if (g_hidden_n == HIDDEN_MAX) {
            hidden_compact();
        }
        room = g_hidden_n < HIDDEN_MAX;
    }
    if (room) {
        g_hidden[g_hidden_n++] =
            (HiddenRange){.pool = p->slot, .serial = serial, .off = off, .end = end};
        if (!gpu_made) {
            *pend = pend_add(p->mem + off, off, end - off, p->slot, serial);
            if (!*pend) {
                COUNT(g_pend_stat.full, 1);
            }
        }
    }
    o2n_spin_unlock(&g_hidden_lock);
    if (!again && !room) {
        ONCE("NVN: the list of textures tiled for a Switch 2 in pools the CPU cannot see is full "
             "(%u): others are left unconverted",
             HIDDEN_MAX);
    }
    return room;
}

/* More pending pages of entry id: `bits` in its word number `word`. The entry
   is looked up each time: it may have gone (a GPU write, a finalize) and its
   words may have moved. */
static void pend_mark(uint32_t id, uint32_t word, uint64_t bits)
{
    o2n_spin_lock(&g_hidden_lock);
    const PendTex *e = pend_find(id);
    if (e) {
        g_pend_bits[e->word0 + word] |= bits;
    }
    o2n_spin_unlock(&g_hidden_lock);
}

/* Swaps the size bytes at mem, but for pages without memory; how many were
   swapped. Pages that did not change stay pending in entry id, if that is not
   0; *left: how many. */
static uint64_t hidden_swap(uint8_t *mem, uint64_t size, uint32_t id, uint32_t *left)
{
    uint64_t swapped = 0, bits = 0; /* of the word the page is in */
    uint32_t page = 0;
    *left = 0;
    for (uint64_t at = 0, len; at < size; at += len, page++) {
        len = page_rest(mem + at, size - at);
        const bool mapped = page_mapped(mem + at);
        const bool changed = mapped && swap_through(mem + at, len);
        swapped += mapped ? len : 0;
        if (id && !changed) {
            bits |= 1ull << (page % 64);
            ++*left;
        }
        const bool word_ends = page % 64 == 63 || at + len >= size;
        if (word_ends && bits) {
            pend_mark(id, page / 64, bits);
            bits = 0;
        }
    }
    return swapped;
}

/* nocpu_convert is through with entry id, and left pages are pending: the
   sweep may look at it from now on. The id, 0 if the entry is not needed. */
static uint32_t pend_finish(uint32_t id, uint32_t left)
{
    o2n_spin_lock(&g_hidden_lock);
    PendTex *const e = pend_find(id);
    if (e && !left) {
        pend_remove(e);
        id = 0;
    } else if (e) {
        e->left = left;
        e->ready = true;
        __atomic_store_n(&g_pend_any, 1, __ATOMIC_RELAXED);
        COUNT(g_pend_stat.made, 1);
    }
    o2n_spin_unlock(&g_hidden_lock);
    return id;
}

/* The size bytes of t from off of its pool on were converted, and lie at mem:
   counts and logs that. swapped: of them had memory; blank: the first page had
   no data yet. */
static void nocpu_note(const NvnTex *t, uint64_t off, const uint8_t *mem, uint64_t size,
                       uint64_t swapped, bool blank)
{
    const uint64_t lost = o2n_nvn_lost_zero(mem, size);
    if (lost) {
        LOG_SOME(64, O2N_ERR,
                 "NVN: a texture (format 0x%x, %dx%d, pool %u + 0x%lx, 0x%lx bytes) finds zeros "
                 "in %lu KiB of it: the data was an earlier pool's, and a reclaim took it",
                 t->format, t->width, t->height, t->pool->slot, (unsigned long)off,
                 (unsigned long)size, (unsigned long)(lost >> 10));
    }
    const uint64_t number = COUNT(g_hidden_tex, 1), total = COUNT(g_hidden_bytes, swapped);
    const uint64_t blanks = COUNT(g_hidden_zero, blank);
    if (log_due(number, TILED_LINES)) {
        O2N_INFO("NVN: texture %lu that brings Switch 2 tiled data in a pool the CPU cannot "
                 "access (format 0x%x, %dx%d, pool %u + 0x%lx, 0x%lx bytes%s) was converted at its "
                 "init (%lu MiB in all; %lu on memory converted before, %lu with nothing in the "
                 "first page)",
                 (unsigned long)number, t->format, t->width, t->height, t->pool->slot,
                 (unsigned long)off, (unsigned long)size,
                 blank ? ", first page 0: data not there yet?" : "", (unsigned long)(total >> 20),
                 (unsigned long)COUNTED(g_hidden_again), (unsigned long)blanks);
    }
}

/* nvnTextureInitialize: converts the size bytes of storage of t, but for the
   first skip, which are levels left out (tex_cut). The id of its pending
   pages for nocpu_pend_bind, 0 if it has none. */
static uint32_t nocpu_convert(const NvnTex *t, uint64_t skip, uint64_t size)
{
    const NvnPoolHost *const h = pool_host(t->pool);
    size &= ~127ull;
    if (!hidden_wanted(t, h, skip, size)) {
        return 0;
    }
    const uint64_t from = (uint64_t)t->off + skip, to = (uint64_t)t->off + size;
    uint32_t id, left;
    if (!hidden_claim(t, h->serial, from, to, &id)) {
        return 0;
    }
    uint8_t *const mem = t->pool->mem + from;
    const bool blank = !page_mapped(mem) || all_zero(mem, page_rest(mem, to - from));
    const uint64_t swapped = hidden_swap(mem, to - from, id, &left);
    id = id ? pend_finish(id, left) : 0;
    nocpu_note(t, from, mem, to - from, swapped, blank);
    return id;
}

/* The GPU tiles what comes into t from now on (t may be NULL): nothing the CPU
   may have tiled there is to be converted any more. */
static void tex_gpu_tiled(const NvnTex *t)
{
    tiled_drop(t, true);
    nocpu_pend_written(t);
}

/* The GPU or the runtime writes t as a texture, and tiles it itself (copies,
   clears, resolves, WriteTexels). */
static void tex_gpu_written(const NvnTex *t, const char *how)
{
    tex_gpu_tiled(t);
    const WatchEvent ev = {.by = WATCH_OF_TEX, .id = t ? t->slot : 0};
    WatchTex *w = t && asset_tex(t) ? watch_next(NULL, &ev, WATCH_TEX_WRITE) : NULL;
    for (; w; w = watch_next(w, &ev, WATCH_TEX_WRITE)) {
        if (watch_logged(w)) {
            O2N_INFO("NVN: watched texture %u: %s writes to it", t->slot, how);
        }
    }
}

/* Status thread: how the late data went, when there is news. */
static void late_summary(bool final)
{
    static uint64_t told; /* the counters' sum at the last line: they only grow */
    __typeof__(g_pend_stat) s;
    s.made = COUNTED(g_pend_stat.made);
    s.late = COUNTED(g_pend_stat.late);
    s.late_bytes = COUNTED(g_pend_stat.late_bytes);
    s.gave_up = COUNTED(g_pend_stat.gave_up);
    s.gave_up_pages = COUNTED(g_pend_stat.gave_up_pages);
    s.stopped = COUNTED(g_pend_stat.stopped);
    s.full = COUNTED(g_pend_stat.full);
    const uint64_t sum = s.made + s.late + s.late_bytes + s.gave_up + s.stopped + s.full;
    const bool any = s.made || s.full, news = sum != told;
    if (!any || !(news || final)) {
        return;
    }
    told = sum;
    o2n_spin_lock(&g_hidden_lock);
    const uint32_t open = g_pend_n;
    o2n_spin_unlock(&g_hidden_lock);
    O2N_INFO("NVN: Switch 2 tiled textures where the init's exchange left pages as they were "
             "(their data may come later): %lu; it came in %lu (%lu KiB converted), not within %u "
             "submits in %lu (%lu pages); given up for a GPU write or a finalize %lu, open %u%s",
             (unsigned long)s.made, (unsigned long)s.late, (unsigned long)(s.late_bytes >> 10),
             PEND_PROBES, (unsigned long)s.gave_up, (unsigned long)s.gave_up_pages,
             (unsigned long)s.stopped, open, s.full ? "; the table was full for some" : "");
}

/* Status thread: what o2n_nvn_nocpu_pool_gone put back, when it did. */
static void put_back_summary(bool final)
{
    static uint64_t seen;
    o2n_spin_lock(&g_hidden_lock);
    uint64_t bytes = g_hidden_back_bytes;
    uint32_t pools = g_hidden_back_pools;
    o2n_spin_unlock(&g_hidden_lock);
    const bool news = bytes != seen;
    if (bytes && (final || news)) {
        O2N_INFO("NVN: finalized CPU-inaccessible pools had their textures' memory put into the "
                 "Switch 2's order again: %lu KiB, %u pools",
                 (unsigned long)(bytes >> 10), pools);
    }
    seen = bytes;
}

/* What the kernel says about this process; 0 if it says nothing. */
static uint64_t process_info(u32 which)
{
    u64 value = 0;
    svcGetInfo(&value, which, CUR_PROCESS_HANDLE, 0);
    return value;
}

/* Whether the status thread may read game memory that could fault. Such a read
   goes into the exception entry, one thread at a time. A game thread in there
   that waits for memory waits for this thread to find some, and this thread
   would wait for it. So not when one has waited since the last call, or when
   little is free. *waits: how many have waited, ever. */
static bool memory_calm(uint64_t *waits)
{
    static uint64_t seen;
    *waits = __atomic_load_n(&g_o2n_commit.oom_waits, __ATOMIC_ACQUIRE);
    const bool waited = *waits != seen;
    seen = *waits;
    const uint64_t used = process_info(InfoType_UsedMemorySize);
    const uint64_t total = process_info(InfoType_TotalMemorySize);
    return !waited && used + O2N_RPACE_LOW <= total;
}

/* Status thread: checks the watched textures and writes the summaries of
   these three sections. copy reads memory that may fault (NULL: there is no
   safe way, so none is read). final: at the stop. */
void o2n_nvn_pkg_status(bool final, int (*copy)(void *dst, const void *src, size_t n))
{
    static uint32_t events_seen = UINT32_MAX;
    const O2nCommit *const c = &g_o2n_commit;
    const uint32_t tick = COUNT(g_watch_ticks, 1), count = watch_count();
    uint64_t waits;
    const bool calm = memory_calm(&waits);
    /* What is skipped has its turn at the next status; at the stop there is
       none, so only a thread that waits right now ends the checks. */
    uint32_t left = copy && (calm || final) ? count : 0;
    for (uint32_t i = 0; left && !__atomic_load_n(&c->oom_want, __ATOMIC_ACQUIRE) &&
                         __atomic_load_n(&c->oom_waits, __ATOMIC_ACQUIRE) == waits;
         i++, left--) {
        WatchTex *w = watch_at(i);
        if (w && w->cpu && watch_pool_alive(w) && watch_readable(w)) {
            watch_check(w, i, final ? "at the stop" : "status check", tick, copy);
        }
    }

    const uint32_t events = COUNTED(g_watch_events);
    if (count && (final || events != events_seen)) {
        events_seen = events;
        watch_summary(final ? "at the stop" : "status", true);
    }
    tiled_summary(final);
    late_summary(final);
    put_back_summary(final);
}
