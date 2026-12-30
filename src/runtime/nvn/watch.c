/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn.c, which includes it. */

/* --- watched textures: how asset data arrives (diagnostic) -----------------------
 *
 * Asset textures (packaged or block-compressed) come tiled for the Switch 2
 * and have to be converted (see the next section), which needs the moment
 * their data is in the storage. That may be before nvnTextureInitialize or
 * after it, by a CPU write or a raw buffer copy; only copies into the texture
 * and WriteTexels are tiled by the GPU or the runtime. This section finds
 * out which it was for the first WATCH_MAX asset textures, and changes
 * nothing: it keeps a signature of the first 4 KiB of the storage from init
 * and compares it at the texture's first registration, at each status check
 * and at the stop, and it notes flushes and GPU writes over the storage. */

#define WATCH_MAX 256u
#define WATCH_LINES 8u    /* textures with log lines of their own */
#define SIG_BYTES 4096u   /* what a head signature reads at most */
#define WATCH_READ_MIN 72 /* what the line of a changed texture reads */

enum {
    WATCH_EMPTY = 1u << 0,      /* all zero at init */
    WATCH_REGISTERED = 1u << 1, /* in a texture pool */
    WATCH_REG_FILLED = 1u << 2, /* changed between init and that */
    WATCH_CHANGED = 1u << 3,    /* some check found it changed since init */
    WATCH_FLUSHED = 1u << 4,    /* the game flushed some of it */
    WATCH_COPIED = 1u << 5,     /* CopyBufferToBuffer wrote some of it */
    WATCH_TEX_WRITE = 1u << 6,  /* written as a texture */
    WATCH_BITS = 7,             /* those above are counted in the summary */
    WATCH_WAITING = 1u << 7     /* a summary found it changed, and no flush yet */
};

typedef struct WatchTex {
    uint32_t ready; /* set last, with release: the rest can be read */
    uint32_t state; /* WATCH_*; all but this stays as it is */
    uint32_t tex, pool;
    uint32_t serial;    /* of the pool's host record, to know it is still that pool */
    const uint8_t *cpu; /* the storage; NULL: the CPU may not read it */
    uint64_t gpu, off, size; /* of the storage: address, offset in the pool, bytes */
    uint64_t sig; /* at init */
} WatchTex;

static WatchTex g_watch[WATCH_MAX];
static uint32_t g_watch_n;      /* entries taken (counts on when full) */
static uint32_t g_watch_total;  /* asset textures made */
static uint32_t g_watch_events; /* state bits that came up: is there news to log? */
static uint32_t g_watch_ticks;  /* status checks so far */
/* Pools (by pool_ix) that ever had an entry, so that flushes of all others
   cost one load. */
static uint8_t g_watch_in_pool[NVN_MAX_POOLS + 1];

/* A pool slot as an index into a per-pool table; 0 stands for a bad slot. */
static uint32_t pool_ix(uint32_t slot)
{
    return slot <= NVN_MAX_POOLS ? slot : 0;
}

static bool asset_tex(const NvnTex *t)
{
    return t->has_layout || format_block(t->format) != 0x11;
}

static uint32_t watch_count(void)
{
    uint32_t n = __atomic_load_n(&g_watch_n, __ATOMIC_RELAXED);
    return n < WATCH_MAX ? n : WATCH_MAX;
}

/* Entry i, NULL while its maker still fills it. */
static WatchTex *watch_at(uint32_t i)
{
    return __atomic_load_n(&g_watch[i].ready, __ATOMIC_ACQUIRE) ? &g_watch[i] : NULL;
}

static uint32_t watch_state(const WatchTex *w)
{
    return __atomic_load_n(&w->state, __ATOMIC_RELAXED);
}

/* Sets a state bit; true if it was not set before. */
static bool watch_set(WatchTex *w, uint32_t bit)
{
    if (__atomic_fetch_or(&w->state, bit, __ATOMIC_RELAXED) & bit) {
        return false;
    }
    __atomic_add_fetch(&g_watch_events, 1, __ATOMIC_RELAXED);
    return true;
}

/* A signature of the first SIG_BYTES of n bytes; 0 means they are all zero. */
static uint64_t head_sig(const uint8_t *p, uint64_t n)
{
    if (!p) {
        return 0;
    }
    const volatile uint64_t *w = (const volatile uint64_t *)p;
    uint64_t words = (n < SIG_BYTES ? n : SIG_BYTES) / 8, sig = 0, seen = 0;
    for (uint64_t i = 0; i < words; i++) {
        uint64_t v = w[i];
        seen |= v;
        sig = (sig ^ v) * 0x9E3779B97F4A7C15ull;
        sig ^= sig >> 32;
    }
    return !seen ? 0 : sig ? sig : 1;
}

/* What a status check reads of an entry, in the 16-byte steps of the safe
   copy: enough for the signature and for the log line. */
static uint64_t watch_read_size(const WatchTex *w)
{
    uint64_t n = w->size < SIG_BYTES ? w->size : SIG_BYTES;
    return ((n < WATCH_READ_MIN ? WATCH_READ_MIN : n) + 15) & ~15ull;
}

/* Whether the entry's pool still exists. Asked of the host record: the game
   may have freed its NvnPool object, and the status thread cannot take a
   fault. */
static bool watch_pool_alive(const WatchTex *w)
{
    const NvnPoolHost *h = pool_at(w->pool);
    return h && __atomic_load_n(&h->used, __ATOMIC_ACQUIRE) &&
           __atomic_load_n(&h->serial, __ATOMIC_RELAXED) == w->serial;
}

/* Whether what a status check reads is mapped and readable right now: a live
   pool can have lazy memory, or memory given back, which the status thread
   has no fault handler for. Memory the GPU has mapped or that is uncached
   for the CPU reads like any other; anything in an IPC call is left alone. */
static bool watch_readable(const WatchTex *w)
{
    uint64_t at = (uint64_t)(uintptr_t)w->cpu, end = at + watch_read_size(w);
    while (at < end) {
        const u32 harmless = MemAttr_IsDeviceMapped | MemAttr_IsUncached;
        MemoryInfo mi;
        u32 page;
        if (R_FAILED(svcQueryMemory(&mi, &page, at)) || mi.type == 0 || !(mi.perm & Perm_R) ||
            (mi.attr & ~harmless) || mi.addr + mi.size <= at) {
            return false;
        }
        at = mi.addr + mi.size;
    }
    return true;
}

/* judge: at a status check, which are seconds apart. */
static void watch_summary(const char *why, bool judge)
{
    uint32_t tracked = watch_count(), have[WATCH_BITS] = {0}, missed = 0;
    for (uint32_t i = 0; i < tracked; i++) {
        WatchTex *w = watch_at(i);
        if (!w) {
            continue;
        }
        uint32_t s = watch_state(w);
        for (uint32_t b = 0; b < WATCH_BITS; b++) {
            have[b] += (s >> b) & 1;
        }
        /* The CPU can see it, so data there at init was converted then and
           flushed data at the flush. A change with neither went unnoticed. The
           first time, the game may be about to flush what it is still writing. */
        const bool open = w->cpu && (s & (WATCH_CHANGED | WATCH_FLUSHED | WATCH_COPIED |
                                          WATCH_TEX_WRITE)) == WATCH_CHANGED;
        missed += judge && open && !watch_set(w, WATCH_WAITING);
    }
    if (missed) {
        ONCE("NVN: %u packaged texture(s) that the CPU can write got new data after "
             "nvnTextureInitialize and no flush: that data stays in the tiling of the Switch 2 "
             "and looks wrong",
             missed);
    }
    O2N_INFO("NVN: watched textures (%s): %u made, %u of them followed; no data at init %u; "
             "registered %u, with new data by then %u; new data at some check %u; flushed by "
             "the game %u; written by a GPU buffer copy %u, by a texture copy or WriteTexels %u",
             why, __atomic_load_n(&g_watch_total, __ATOMIC_RELAXED), tracked, have[0], have[1],
             have[2], have[3], have[4], have[5], have[6]);
}

/* The fields of a new entry for t, whose first skip bytes are not to be
   read. */
static void watch_fill(WatchTex *w, const NvnTex *t, uint64_t skip)
{
    const NvnPool *const p = t->pool;
    const NvnPoolHost *h = pool_at(p->slot);
    const bool visible = p->mem && !(p->flags & NVN_POOL_CPU_NO_ACCESS);
    skip = skip < t->storage_size ? skip : 0;
    w->tex = t->slot;
    w->gpu = t->gpu;
    w->pool = p->slot;
    w->serial = h ? __atomic_load_n(&h->serial, __ATOMIC_RELAXED) : 0;
    w->off = (uint64_t)t->off + skip;
    w->size = t->storage_size - skip;
    w->cpu = visible ? p->mem + w->off : NULL;
    w->sig = head_sig(w->cpu, w->size);
    w->state = w->cpu && !w->sig ? WATCH_EMPTY : 0;
}

static void watch_new_log(const NvnTex *t, const WatchTex *w)
{
    const NvnPool *const p = t->pool;
    const char *memory = !w->cpu ? "not CPU-visible" : w->sig ? "filled" : "empty";
    O2N_INFO("NVN: watched texture %u: format 0x%x, %dx%d, %d levels, %s; at 0x%lx of pool %u "
             "(flags 0x%x), 0x%lx bytes, layout bytes %02x %02x; its memory is %s at init",
             t->slot, t->format, t->width, t->height, t->levels,
             t->has_layout ? "packaged" : "compressed", (unsigned long)t->off, p->slot, p->flags,
             (unsigned long)t->storage_size, t->layout[0], t->layout[1], memory);
}

/* nvnTextureInitialize of an asset texture. The first skip bytes of its
   storage are levels left out (tex_cut): given back, so not to be read. */
static void watch_add(const NvnTex *t, uint64_t skip)
{
    const uint32_t made = __atomic_add_fetch(&g_watch_total, 1, __ATOMIC_RELAXED);
    if (made % 4096 == 0 || made == 512 || made == 64) {
        watch_summary("so far", false);
    }
    if (!t->pool || t->pool->magic != NVN_POOL_MAGIC) {
        return;
    }
    const uint32_t place = __atomic_fetch_add(&g_watch_n, 1, __ATOMIC_RELAXED);
    if (place < WATCH_MAX) {
        WatchTex *const w = &g_watch[place];
        watch_fill(w, t, skip);
        /* Flushes look at the pool's mark, all others at `ready`. */
        __atomic_store_n(&g_watch_in_pool[pool_ix(w->pool)], 1, __ATOMIC_RELAXED);
        __atomic_store_n(&w->ready, 1, __ATOMIC_RELEASE);
        if (place < WATCH_LINES) {
            watch_new_log(t, w);
        }
    }
}

/* What the entry's storage begins with, copied by the status thread's own
   function: a plain read of lazy memory could fault there, and a map that
   fails waits for that same thread. NULL: not readable now. */
static const uint8_t *watch_head_copy(const WatchTex *w, int (*copy)(void *, const void *, size_t))
{
    static uint8_t head[SIG_BYTES] __attribute__((aligned(16))); /* one thread */
    return copy(head, w->cpu, watch_read_size(w)) == 0 ? head : NULL;
}

/* Has the start of entry i's storage changed since init? when and tick (the
   status check's number) go into the line. copy: the status thread's, which
   tries again at the next status; NULL on a thread of the game. */
static void watch_check(WatchTex *w, uint32_t i, const char *when, uint32_t tick,
                        int (*copy)(void *, const void *, size_t))
{
    if (!w->cpu || (watch_state(w) & WATCH_CHANGED)) {
        return;
    }
    const uint8_t *p = copy ? watch_head_copy(w, copy) : w->cpu;
    const bool news = p && head_sig(p, w->size) != w->sig && watch_set(w, WATCH_CHANGED);
    if (news && i < WATCH_LINES) {
        O2N_INFO("NVN: watched texture %u has changed since its init (%s, status tick %u): %08x "
                 "%08x %08x %08x | +32: %08x %08x | +64: %08x %08x",
                 w->tex, when, tick, o2n_rd32(p), o2n_rd32(p + 4), o2n_rd32(p + 8),
                 o2n_rd32(p + 12), o2n_rd32(p + 32), o2n_rd32(p + 36), o2n_rd32(p + 64),
                 o2n_rd32(p + 68));
    }
}

/* What watched textures an event is about: those of texture slot id, or those
   with storage in [lo, hi), counted in pool id or in GPU addresses. */
typedef struct {
    enum { WATCH_OF_TEX, WATCH_IN_POOL, WATCH_AT_GPU } by;
    uint32_t id;
    uint64_t lo, hi;
} WatchEvent;

static inline bool watch_hit(const WatchTex *w, const WatchEvent *ev)
{
    uint64_t start = w->gpu;
    switch (ev->by) {
    case WATCH_OF_TEX:
        return w->tex == ev->id;
    case WATCH_IN_POOL:
        if (w->pool != ev->id) {
            return false;
        }
        start = w->off;
        break;
    case WATCH_AT_GPU:
        if (!start) {
            return false; /* it has no address */
        }
        break;
    }
    return ev->lo < start + w->size && start < ev->hi;
}

/* The next entry after w (NULL: from the first on) that the event is about
   and that did not have this state bit; it has now. NULL if none is left. */
static inline WatchTex *watch_next(const WatchTex *w, const WatchEvent *ev, uint32_t bit)
{
    const uint32_t n = watch_count();
    for (uint32_t i = w ? (uint32_t)(w - g_watch) + 1 : 0; i < n; i++) {
        WatchTex *e = watch_at(i);
        if (e && watch_hit(e, ev) && watch_set(e, bit)) {
            return e;
        }
    }
    return NULL;
}

/* Whether the entry has log lines of its own. */
static bool watch_logged(const WatchTex *w)
{
    return w < &g_watch[WATCH_LINES];
}

/* Texture slot tex goes into a texture pool. */
static void watch_registered(uint32_t tex)
{
    const WatchEvent ev = {.by = WATCH_OF_TEX, .id = tex};
    for (WatchTex *w = NULL; (w = watch_next(w, &ev, WATCH_REGISTERED)) != NULL;) {
        if (!watch_pool_alive(w)) {
            continue; /* of an earlier texture in this slot, whose memory may be gone */
        }
        const uint32_t i = (uint32_t)(w - g_watch), before = watch_state(w);
        watch_check(w, i, "at its first registration",
                    __atomic_load_n(&g_watch_ticks, __ATOMIC_RELAXED), NULL);
        if (watch_state(w) & ~before & WATCH_CHANGED) {
            watch_set(w, WATCH_REG_FILLED); /* between its init and now */
        } else if (watch_logged(w)) {
            const char *storage = "as at init";
            if (!w->cpu) {
                storage = "not CPU-visible";
            } else if (before & WATCH_CHANGED) {
                storage = "changed before";
            }
            O2N_INFO("NVN: watched texture %u registered; storage %s", tex, storage);
        }
        if (i == 15) {
            watch_summary("16 tracked registered", false);
        }
    }
}

/* The game flushes n bytes of pool p at off. */
static void watch_flushed(const NvnPool *p, int64_t off, size_t n)
{
    if (!p || !__atomic_load_n(&g_watch_in_pool[pool_ix(p->slot)], __ATOMIC_RELAXED)) {
        return;
    }
    const WatchEvent ev = {WATCH_IN_POOL, p->slot, (uint64_t)off, (uint64_t)off + n};
    for (WatchTex *w = NULL; (w = watch_next(w, &ev, WATCH_FLUSHED)) != NULL;) {
        if (watch_logged(w)) {
            O2N_INFO("NVN: watched texture %u: a flush by the game covers it (written by the CPU)",
                     w->tex);
        }
    }
}

/* A buffer copy or clear of n bytes at GPU address dst. */
static void watch_copied(uint64_t dst, size_t n)
{
    const WatchEvent ev = {.by = WATCH_AT_GPU, .lo = dst, .hi = dst + n};
    for (WatchTex *w = NULL; (w = watch_next(w, &ev, WATCH_COPIED)) != NULL;) {
        if (watch_logged(w)) {
            O2N_INFO("NVN: watched texture %u: its storage is the target of a buffer copy on the "
                     "GPU (0x%lx bytes)",
                     w->tex, (unsigned long)n);
        }
    }
}
