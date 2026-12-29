/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- shaders read ahead of their first draw --------------------------------------
 *
 * The service thread loads a shader when it is first drawn with, and in a
 * burst of loads it mostly waits for the SD card. But the game registers its
 * shaders (NC_SHADER_SEEN) some time before (the frame pacing summary tells
 * how long), so a thread reads their pack entries ahead then. It reads only
 * shaders that an earlier run loaded: many are registered and never drawn
 * with. O2N_WARM_NAME in the game's folder lists those, and each run adds its
 * new ones.
 *
 * What was read waits for its load, up to g_pf_bytes in g_pf_ents entries;
 * the oldest makes room. shader_prefetch_mib is for games that register
 * shaders long before their first draw. */
#define PF_ENTS_MAX 4096u
static uint32_t g_pf_ents = 512;
static uint32_t g_pf_bytes = MIB(8);
/* With shader_prefetch_mib, a read has to leave this much of the runtime's
   heap (O2N_LAUNCHER_HEAP) free. */
#define PF_HEAP_SPARE MIB(12)

/* A pack entry from the request on: in g_pf.todo, then the one the thread
   reads, then in g_pf.ready with its bytes. If the read fails it goes. */
typedef struct PfEnt {
    TAILQ_ENTRY(PfEnt) link;
    uint64_t key;   /* in the pack */
    uint64_t asked; /* the tick of the request */
    uint8_t *buf;   /* what was read: size bytes, from malloc; NULL before */
    uint32_t size;  /* of the entry, once the thread has looked it up */
} PfEnt;
TAILQ_HEAD(PfQueue, PfEnt);

static struct {
    bool up, failed; /* the thread runs; it could not be started */
    Thread thread;
    FILE *f[sizeof(g_packs) / sizeof(g_packs[0])]; /* its own, one for each of g_packs */
    O2nUnpacker *unpacker;                         /* and this */
    /* All below under the lock. */
    Mutex lock;
    CondVar work, done;         /* a request came; a read ended */
    struct PfQueue todo, ready; /* both with the oldest first */
    PfEnt *reading;             /* the thread's: nobody else frees it */
    uint32_t n;                 /* entries in all */
    uint32_t bytes;             /* in ready */
    /* Counted since the start. */
    uint64_t asked, dropped, evicted;           /* requests, without a place, read in vain */
    uint64_t found, waited, wait_ticks, own;    /* loads: from here, after a wait, read there */
    uint64_t reads, queue_ticks, read_ticks;    /* the thread's */
    uint64_t unpack_ticks;                      /* of read_ticks */
    uint64_t failed_reads, heap_skips;          /* and those of them without a result */
} g_pf = {.todo = TAILQ_HEAD_INITIALIZER(g_pf.todo),
          .ready = TAILQ_HEAD_INITIALIZER(g_pf.ready)};

/* The list of shaders earlier runs loaded, as it was at the start; and what
   this run adds to the file. */
#define WARM_KEYS 32768u /* 256 KiB of the runtime's heap */
static struct {
    uint64_t *key; /* sorted, each once */
    uint32_t n;
    uint32_t added; /* these are only in the file */
    FILE *file;     /* opened with the first; it takes no more once that failed */
    bool closed;
} g_warm;

static int key_order(const void *a, const void *b)
{
    const uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

/* Sorts list and leaves each key once; returns how many. */
static uint32_t keys_sort_unique(uint64_t *list, uint32_t n)
{
    qsort(list, n, sizeof(*list), key_order);
    uint32_t kept = n != 0;
    for (uint32_t i = 1; i < n; i++) {
        if (list[i] != list[kept - 1]) {
            list[kept++] = list[i];
        }
    }
    return kept;
}

/* The keys in f, a hex number a line, at most max. 0: a line without one. */
static uint32_t keys_from_file(FILE *f, uint64_t *list, uint32_t max)
{
    uint32_t n = 0;
    for (char line[64]; n < max && fgets(line, sizeof(line), f);) {
        const uint64_t key = strtoull(line, NULL, 16);
        if (key) {
            list[n++] = key;
        }
    }
    return n;
}

/* At the opening of the packs. */
static void warm_read(void)
{
    const char *const path = game_path(O2N_WARM_NAME);
    FILE *const f = path ? fopen(path, "r") : NULL;
    if (path && !f) {
        O2N_INFO("NVN: %s does not exist yet, so nothing is read ahead in this run; the shaders it "
                 "loads go into that file",
                 O2N_WARM_NAME);
    }
    if (!f) {
        return;
    }
    g_warm.key = malloc(WARM_KEYS * sizeof(*g_warm.key));
    if (g_warm.key) {
        g_warm.n = keys_from_file(f, g_warm.key, WARM_KEYS);
    }
    fclose(f);
    if (g_warm.key) {
        g_warm.n = keys_sort_unique(g_warm.key, g_warm.n);
        O2N_INFO("NVN: %s names %u shaders from runs before; as soon as the game registers one of "
                 "them it is read in advance",
                 O2N_WARM_NAME, g_warm.n);
    }
}

static bool warm_has(uint64_t key)
{
    return key_search(g_warm.key, g_warm.n, sizeof(*g_warm.key), key) != NULL;
}

/* This run loaded key: the file gets it if it is new. */
static void warm_add(uint64_t key)
{
    if (g_warm.closed || g_warm.n + g_warm.added >= WARM_KEYS || warm_has(key)) {
        return;
    }
    if (!g_warm.file) {
        const char *const path = game_path(O2N_WARM_NAME);
        g_warm.file = path ? fopen(path, "a") : NULL;
        if (!g_warm.file) {
            g_warm.closed = true;
            return;
        }
    }
    fprintf(g_warm.file, "%016lx\n", LU(key));
    if (++g_warm.added % 16 == 1) { /* the game may be closed hard at any time */
        fflush(g_warm.file);
    }
}

/* When the game first registered each key, and the first loads by the time
   since: under 50 ms, 1 s, 10 s, longer, and never registered. */
#define SEEN_PLACES 16384u
static uint64_t g_seen_key[SEEN_PLACES], g_seen_tick[SEEN_PLACES];
static KeySet g_seen = {.key = g_seen_key, .size = SEEN_PLACES};
static uint64_t g_gap[5];

static void key_registered(uint64_t key)
{
    const int32_t at = key_add(&g_seen, key);
    if (at >= 0) {
        g_seen_tick[at] = armGetSystemTick();
    }
}

/* The ms since key was registered, -1 if it never was. */
static int64_t key_known_ms(uint64_t key)
{
    const uint32_t at = key_place(&g_seen, key);
    const uint64_t ticks = g_seen_key[at] ? armGetSystemTick() - g_seen_tick[at] : 0;
    return g_seen_key[at] ? (int64_t)(armTicksToNs(ticks) / 1000000u) : -1;
}

/* The first load of a key that was registered ms before. */
static void gap_count(int64_t ms)
{
    g_gap[ms < 0 ? 4 : (ms >= 50) + (ms >= 1000) + (ms >= 10000)]++;
}

/* The entry of key, wherever it is; NULL: none. */
static PfEnt *pf_find(uint64_t key)
{
    PfEnt *e = g_pf.reading;
    if (e && e->key == key) {
        return e;
    }
    TAILQ_FOREACH (e, &g_pf.ready, link) {
        if (e->key == key) {
            return e;
        }
    }
    TAILQ_FOREACH (e, &g_pf.todo, link) {
        if (e->key == key) {
            return e;
        }
    }
    return NULL;
}

/* The end of an entry that is in neither queue. */
static void pf_forget(PfEnt *e)
{
    free(e->buf);
    free(e);
    g_pf.n--;
}

/* Takes an entry that was read out of the queue, for good. */
static void pf_drop(PfEnt *e)
{
    TAILQ_REMOVE(&g_pf.ready, e, link);
    g_pf.bytes -= e->size;
    pf_forget(e);
}

/* Makes room: the oldest one that was read goes, unless it is `last`. False:
   there is none. */
static bool pf_evict(const PfEnt *last)
{
    PfEnt *const old = TAILQ_FIRST(&g_pf.ready);
    if (!old || old == last) {
        return false;
    }
    pf_drop(old);
    g_pf.evicted++;
    return true;
}

static bool pf_heap_room(uint32_t size)
{
    return g_pf_ents != PF_ENTS_MAX ||
           mallinfo().uordblks + (uint64_t)size + PF_HEAP_SPARE <= O2N_LAUNCHER_HEAP;
}

/* The thread's read of the entry it has, without the lock: e->size is of no use
   to others before e->buf is set. NULL: failed, or *no_room. */
static uint8_t *pf_read(PfEnt *e, bool *no_room, uint64_t *unpack_ticks)
{
    PackPart *part;
    const O2nPackIndex *ix = pack_find(e->key, &part);
    if (!ix) {
        return NULL;
    }
    FILE **f = &g_pf.f[part - g_packs];
    if (!*f && part->path) {
        *f = open_unbuffered(part->path);
    }
    if (!*f) {
        return NULL;
    }
    *no_room = !pf_heap_room(pack_room(part, ix));
    return *no_room ? NULL : pack_read(part, ix, *f, &g_pf.unpacker, &e->size, unpack_ticks);
}

/* The oldest request, which is the thread's from now on. Waits for one. */
static PfEnt *pf_next(void)
{
    while (TAILQ_EMPTY(&g_pf.todo)) {
        condvarWait(&g_pf.work, &g_pf.lock);
    }
    PfEnt *const e = TAILQ_FIRST(&g_pf.todo);
    TAILQ_REMOVE(&g_pf.todo, e, link);
    g_pf.reading = e;
    return e;
}

/* The end of the read of e: its bytes in buf for a load to find, or NULL.
   The newest one stays even if it is over the limit alone. */
static void pf_ended(PfEnt *e, uint8_t *buf)
{
    g_pf.reading = NULL;
    if (buf) {
        e->buf = buf;
        TAILQ_INSERT_TAIL(&g_pf.ready, e, link);
        g_pf.bytes += e->size;
        while (g_pf.bytes > g_pf_bytes && pf_evict(e)) {
        }
    } else {
        pf_forget(e);
    }
    condvarWakeAll(&g_pf.done);
}

static void pf_main(void *arg)
{
    (void)arg;
    mutexLock(&g_pf.lock);
    for (;;) {
        PfEnt *const e = pf_next();
        const uint64_t begun = armGetSystemTick();
        g_pf.queue_ticks += begun - e->asked;

        mutexUnlock(&g_pf.lock);
        bool no_room = false;
        uint64_t unpack_ticks = 0;
        uint8_t *const buf = pf_read(e, &no_room, &unpack_ticks);
        mutexLock(&g_pf.lock);

        g_pf.reads++;
        g_pf.read_ticks += armGetSystemTick() - begun;
        g_pf.unpack_ticks += unpack_ticks;
        g_pf.heap_skips += !buf && no_room;
        g_pf.failed_reads += !buf && !no_room;
        pf_ended(e, buf);
    }
}

/* Starts the thread at the first request: one try. The priority is better than
   that of the game's job threads, on any of the game's three cores. The thread
   hardly runs, as it waits for the SD card; with their priority it would
   hardly run at all while a scene loads, and the service thread would read. */
static bool pf_running(void)
{
    enum { PRIORITY = 0x24, CORES = 1 << 0 | 1 << 1 | 1 << 2, STACK = 0x4000 };
    if (g_pf.up || g_pf.failed) {
        return g_pf.up;
    }
    Thread *const t = &g_pf.thread;
    Result rc = threadCreate(t, pf_main, NULL, NULL, STACK, PRIORITY, -2);
    const bool made = R_SUCCEEDED(rc);
    if (made) {
        svcSetThreadCoreMask(t->handle, -3, CORES);
        rc = threadStart(t);
    }
    if (made && R_FAILED(rc)) {
        threadClose(t);
    }
    g_pf.up = R_SUCCEEDED(rc);
    g_pf.failed = !g_pf.up;
    if (g_pf.failed) {
        O2N_ERR("NVN: no thread to read shaders ahead (0x%x): each one is read at its first draw",
                rc);
        return false;
    }
    o2n_gate_note_own_thread("shader prefetch", t->handle);
    O2N_INFO("NVN: a thread reads shaders ahead (priority 0x%x, cores 0x%x), holding up to %u MiB "
             "of them",
             PRIORITY, CORES, g_pf_bytes >> 20);
    return true;
}

/* A new entry for key at the end of the queue; NULL: all there can be are still
   to be read. */
static PfEnt *pf_ask(uint64_t key)
{
    const bool room = g_pf.n < g_pf_ents || pf_evict(NULL);
    PfEnt *const e = room ? calloc(1, sizeof(*e)) : NULL;
    if (e) {
        e->key = key;
        e->asked = armGetSystemTick();
        TAILQ_INSERT_TAIL(&g_pf.todo, e, link);
        g_pf.n++;
    }
    return e;
}

/* NC_SHADER_SEEN: the game registered key. Service thread. The entry is read
   ahead if an earlier run loaded it, and this one has not yet. */
static void shader_registered(uint64_t key)
{
    key_registered(key);
    if (!pack_open() || g_pf.failed || !warm_has(key) || sh_kept(key)) {
        return;
    }
    PackPart *part;
    const uint64_t src = pack_key(key); /* what its load will read */
    if (!pack_find(src, &part) || !pf_running()) {
        return;
    }
    mutexLock(&g_pf.lock);
    if (!pf_find(src)) {
        if (pf_ask(src)) {
            g_pf.asked++;
            condvarWakeOne(&g_pf.work);
        } else {
            g_pf.dropped++;
        }
    }
    mutexUnlock(&g_pf.lock);
}

/* The entry of key once the thread is not reading it, or still reads it 100 ms
   after `since`: a card that hangs costs a load no more than that. NULL: there
   is none. *waited: it had to wait for the thread. */
static PfEnt *pf_settled(uint64_t key, uint64_t since, bool *waited)
{
    const uint64_t patience = armNsToTicks(100000000);
    PfEnt *e;
    *waited = false;
    while ((e = pf_find(key)) && e == g_pf.reading && armGetSystemTick() - since < patience) {
        *waited = true;
        condvarWaitTimeout(&g_pf.done, &g_pf.lock, 10000000);
    }
    return e;
}

/* What a load gets of entry e: what was read, *size bytes that are the caller's
   from now on, or NULL, and then the load reads it itself. */
static uint8_t *pf_claim(PfEnt *e, uint32_t *size)
{
    uint8_t *buf = NULL;
    if (e->buf) {
        g_pf.found++;
        buf = e->buf;
        *size = e->size;
        e->buf = NULL;
        pf_drop(e);
        return buf;
    }
    g_pf.own++;
    if (e != g_pf.reading) { /* else what comes of the read goes when it is the oldest */
        TAILQ_REMOVE(&g_pf.todo, e, link);
        pf_forget(e);
    }
    return buf;
}

/* For a load: the pack entry of key if the thread has read it (the caller
   frees it; *size bytes), after waiting for a read that has begun. NULL: the caller
   reads. */
static uint8_t *pf_take(uint64_t key, uint32_t *size)
{
    if (!g_pf.up) {
        return NULL;
    }
    const uint64_t begun = armGetSystemTick();
    bool waited;
    mutexLock(&g_pf.lock);
    PfEnt *const e = pf_settled(key, begun, &waited);
    uint8_t *const buf = e ? pf_claim(e, size) : NULL;
    if (waited) {
        g_pf.waited++;
        g_pf.wait_ticks += armGetSystemTick() - begun;
    }
    mutexUnlock(&g_pf.lock);
    return buf;
}

/* --- diagnostics: shaders a run used, and their textures ---------------------------- */

/* logs/shaders-loaded.txt, a line for each key loaded: the key, "fix" or the
   number of its pack part, the uptime in ms, and the ms since the game had
   registered it (-1: it had not). Read-ahead can be tried offline with
   that. */
static void list_loaded(uint64_t key, const PackPart *part, int64_t known_ms, bool flush)
{
    FILE *const f = list_file(LIST_LOADED);
    if (!f) {
        return;
    }
    char from[16] = "fix";
    if (!from_fix(part)) {
        snprintf(from, sizeof(from), "%u", (uint32_t)(part - g_packs) - g_fix_open);
    }
    fprintf(f, "%016lx %s %lu %ld\n", LU(key), from,
            LU(armTicksToNs(armGetSystemTick()) / 1000000ull), (long)known_ms);
    if (flush) {
        fflush(f);
    }
}

/* Key was loaded from part: for the next run and the lists, each key once. */
static void shader_loaded(uint64_t key, const PackPart *part)
{
    static uint64_t place[32768];
    static KeySet noted = {.key = place, .size = 32768};
    if (key_add(&noted, key) >= 0) {
        const int64_t known_ms = key_known_ms(key);
        gap_count(known_ms);
        warm_add(key);
        list_loaded(key, part, known_ms, noted.n % 64 == 1);
    }
}

/* logs/shader-images.txt, what the offline translator cannot see in the
   game's code, once for each case:

   "<key> <image slot> 0x<NVN format> <1: a buffer texture, 0: not>": the
   format an image binding got. The translator declares an unknown one RGBA8
   (as its library does), and the compiler then turns the raw texel an image
   load gives into numbers by that (mesa's GM107 lowering): any other format
   reads wrong. Stores are right, the hardware converts them by the
   descriptor's format.

   "<key> t<binding> pitch": a pitch-linear texture was bound. It has one
   layer, and an array sample of a higher one reads past it on a Switch 1,
   where a Switch 2 takes the last layer there is. The shader build clamps
   the layer for such a binding (o2n_shbuild.py). */
#define IMAGE_LINES 4096u                    /* so that the file stays small */
static uint32_t g_image_lines = IMAGE_LINES; /* that it still takes; 0 if it cannot be opened */

/* That file for one more line, NULL if it takes none. */
static FILE *image_line(void)
{
    const uint32_t left = g_image_lines;
    FILE *const f = left ? list_file(LIST_IMAGES) : NULL;
    g_image_lines = f ? left - 1 : 0;
    /* The first shows at once that the file is there, the last ends it. */
    if (f && (left == IMAGE_LINES || left == 1)) {
        fflush(f);
    }
    return f;
}

/* The format the game uses the image behind a handle in, 0 if that is not
   known; *buffer: whether it is a texel buffer. The texture is found as the
   frame capture finds it, in the table of registrations (game threads write
   it). */
static uint32_t image_format(uint64_t handle, uint32_t *buffer)
{
    const NvnRegEntry *reg = nvn_reg_find_image((uint32_t)handle & 0xFFFFFu);
    const NvnTexHost *tex = reg ? nvn_tex_host(reg->slot) : NULL;
    if (!tex || !tex->used) {
        return 0;
    }
    *buffer = tex->buffer;
    return (reg->view.set & NVN_VIEW_FORMAT) ? reg->view.format : tex->format;
}

/* A line for the file, unless the last one for this image binding of the shader
   had the same format. */
static void image_bound(NvnShader *s, uint32_t k, uint64_t handle)
{
    uint32_t buffer = 0;
    const uint32_t format = image_format(handle, &buffer);
    if (!format || format > UINT16_MAX || format == s->img_fmt[k]) {
        return;
    }
    s->img_fmt[k] = (uint16_t)format;
    FILE *const out = image_line();
    if (out) {
        fprintf(out, "%016lx %u 0x%x %u\n", LU(s->key), s->img[k].slot & 7u, format, buffer);
    }
}

/* The shader's image binding k got this handle. For each binding of each draw,
   so nothing more once the file takes no lines. */
static inline void note_image(NvnShader *s, uint32_t k, uint64_t handle)
{
    if (handle && g_image_lines) {
        image_bound(s, k, handle);
    }
}

/* What the notes find out about a GPU address they keep until the index of
   blocks changes, as they ask it for all textures and buffers of each draw.
   False: it has changed since *seen, which is up to date now. */
static inline bool blocks_same(uint32_t *seen)
{
    const uint32_t was = *seen;
    *seen = __atomic_load_n(&g_nvn_gpu_spans.seq, __ATOMIC_ACQUIRE);
    return *seen == was;
}

/* The pool of a GPU address, as o2n_nvn_gpu_pool; kept by page, as blocks start
   on pages. Service thread. */
static int note_pool(uint64_t gpu)
{
    static struct Kept {
        uint64_t page; /* + 1; 0: free */
        uint32_t seen;
        int pool;
    } kept[1024];
    const uint64_t page = (gpu >> 12) + 1;
    struct Kept *const k = &kept[(page ^ page >> 10) % 1024u];
    const bool same = blocks_same(&k->seen);
    if (!same || k->page != page) {
        k->page = page;
        k->pool = o2n_nvn_gpu_pool(gpu);
    }
    return k->pool;
}

/* The 8 words of descriptor id in the bound texture pool. NULL: past its end,
   or the CPU cannot read it. Service thread. */
static const uint32_t *tic_words(const NvnReplayState *rs, uint32_t id)
{
    static struct {
        uint64_t gpu, n; /* the pool of the last question */
        const uint8_t *cpu;
        uint32_t seen;
    } last;
    const uint64_t gpu = rs->bound.tex_pool[0], n = rs->bound.tex_pool[1];
    if (!gpu || id >= n) {
        return NULL;
    }
    if (!blocks_same(&last.seen) || last.gpu != gpu || last.n != n) {
        last.gpu = gpu;
        last.n = n;
        last.cpu = gpu_cpu_any(gpu, n * 32);
    }
    /* A pool that does not lie in one piece of memory: only the descriptor. */
    const uint8_t *w = last.cpu ? last.cpu + id * 32ull : gpu_cpu_any(gpu + id * 32ull, 32);
    return (const uint32_t *)w;
}

/* With diagnostics on, what lies in GPU-uncached pools (NVN_POOL_GPU_UNCACHED,
   mapped past the GPU's L2 cache, so that each access goes to memory): 128
   lines, one for each user and pool. The tag tells users apart (shader and
   binding; a target's size and format; the kind of a buffer), fmt names
   them. */
static void __attribute__((format(printf, 3, 4)))
note_uncached(uint32_t slot, uint64_t tag, const char *fmt, ...)
{
    static struct {
        uint32_t n;
        uint64_t tag[128];
    } told;
    static uint64_t recent[64]; /* by tag: nearly all calls end here */
    if (told.n == 128 || !slot || slot > nvn_pools_top()) {
        return;
    }
    const NvnPoolHost *const h = &g_nvn.pools[slot - 1];
    if (!(h->flags & NVN_POOL_GPU_UNCACHED)) {
        return;
    }
    tag ^= (uint64_t)slot << 48;
    uint64_t *r = &recent[(tag ^ tag >> 20 ^ tag >> 44) % 64u];
    if (*r == tag) {
        return;
    }
    *r = tag;
    if (key_index(told.tag, told.n, tag) < told.n) {
        return;
    }
    told.tag[told.n++] = tag;
    va_list args;
    char user[96];
    va_start(args, fmt);
    vsnprintf(user, sizeof(user), fmt, args);
    va_end(args);
    O2N_INFO("NVN: %s in a GPU-uncached memory pool: %u (0x%lx bytes, flags 0x%x), which is "
             "mapped %s the GPU's L2 cache",
             user, slot, LU(h->size), h->flags,
             o2n_nvn_pool_gpu_uncached(h->flags) ? "past" : "through (gpu_uncached_pools)");
}

/* The same for the buffer at addr that is bound as one of these. */
enum { USED_AS_VERTEX, USED_AS_INDEX, USED_AS_UNIFORM };
static void note_buffer(uint64_t addr, uint32_t as)
{
    static const char *const k_as[] = {"vertex", "index", "uniform"};
    const int pool = g_o2n_gfx.diagnostics && addr ? note_pool(addr) : 0;
    if (pool > 0) {
        note_uncached((uint32_t)pool, 1ull << 62 | as, "%s buffers (first at 0x%lx)", k_as[as],
                      LU(addr));
    }
}

/* With diagnostics on: the shader's texture binding got this handle. A look at
   the texture for both notes above, a pitch-linear one and one in a
   GPU-uncached pool; once a binding is known as pitch-linear, no more. */
static void note_texture(const NvnReplayState *rs, NvnShader *s, uint32_t binding, uint32_t handle)
{
    const uint32_t bit = 1u << (binding & 31u);
    const uint32_t *w = s->pitch_noted & bit ? NULL : tic_words(rs, handle & 0xFFFFFu);
    if (!w) {
        return;
    }
    const TexHeader x = tex_header(w);
    const int pool = x.addr ? note_pool(x.addr) : 0;
    if (pool > 0) {
        note_uncached((uint32_t)pool, s->key, "a texture of shader %016lx binding %u", LU(s->key),
                      binding);
    }
    if (x.kind == 1 || x.kind == 2) { /* pitch, with a colour key or without */
        FILE *const out = image_line();
        s->pitch_noted |= bit; /* also if the file takes no more */
        if (out) {
            fprintf(out, "%016lx t%u pitch\n", LU(s->key), binding);
        }
    }
}
