/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- shader prefetch -------------------------------------------------------------
 *
 * The service thread loads a shader when it is first drawn with, and in a
 * burst of loads it mostly waits for the SD card. But the game registers its
 * shaders (NC_SHADER_SEEN) some time before (the frame pacing summary tells
 * how long), so a thread reads their pack entries ahead then. It reads only
 * shaders that an earlier run loaded: many are registered and never drawn
 * with. WARM_NAME in the game's folder lists those, and each run adds its
 * new ones.
 *
 * What was read waits for its load, up to g_pf_bytes in g_pf_ents entries;
 * the oldest makes room. shader_prefetch_mib is for games that register
 * shaders long before their first draw.
 *
 * The thread has a better priority than the game's job threads. It hardly
 * runs, as it waits for the SD card; with their priority it would hardly run
 * at all while a scene loads, and the service thread would read. */
#define PF_ENTS_MAX 4096u
static uint32_t g_pf_ents = 512u; /* PF_ENTS_MAX with shader_prefetch_mib */
static uint32_t g_pf_bytes = MIB(8);
/* The list of the shaders to read ahead, and its most keys. */
#define WARM_NAME O2N_WARM_NAME
#define WARM_MAX 32768u
/* The thread: any of the game's three cores. */
#define PF_PRIO 0x24
#define PF_CORES 0x7
#define PF_STACK 0x4000
/* A load does not wait longer than this for the thread to read its entry. */
#define PF_WAIT_MAX_NS 100000000ull
/* With shader_prefetch_mib, a read has to leave this much of the runtime's
   heap (O2N_LAUNCHER_HEAP) free. */
#define PF_HEAP_SPARE (12ull << 20)

/* FREE -> QUEUED (service thread) -> READING (prefetch thread, the entry is
   its own until it is done) -> READY, or FREE if that failed. */
enum { PF_FREE, PF_QUEUED, PF_READING, PF_READY };
typedef struct {
    uint64_t key;   /* in the pack */
    uint64_t seq;   /* its age: of the request, then of the end of the read */
    uint64_t asked; /* tick of the request */
    uint8_t *buf;   /* what was read: size bytes, from malloc */
    uint32_t size, state;
} PfEnt;

static struct {
    Thread t;
    bool up, failed; /* it runs; it could not be started */
    FILE *f[O2N_PACK_PARTS + 1]; /* the thread's own, as g_packs */
    /* All below under the lock. */
    Mutex lock;
    CondVar work, done; /* a request came; a read ended */
    PfEnt e[PF_ENTS_MAX];
    uint64_t seq;       /* the last age given */
    uint32_t bytes;     /* of all that is READY */
    /* Counted since the start. */
    uint64_t asked, dropped, evicted;           /* requests, without a place, read in vain */
    uint64_t found, waited, wait_ticks, own;    /* loads: from here, after a wait, read there */
    uint64_t reads, queue_ticks, read_ticks;    /* the thread's */
    uint64_t failed_reads, heap_skips;          /* and those of them without a result */
} g_pf;

/* The list as it was at the start, sorted, and its length; how many keys this
   run added, which are only in the file. */
static uint32_t g_warm_n, g_warm_added;
static uint64_t *g_warm;

static int u64_cmp(const void *a, const void *b)
{
    const uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

/* Sorts list and leaves each key once; returns how many. */
static uint32_t keys_sort_unique(uint64_t *list, uint32_t n)
{
    qsort(list, n, sizeof(*list), u64_cmp);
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

static void warm_read(void)
{
    char path[O2N_PATH_MAX];
    if (!game_path(path, WARM_NAME)) {
        return;
    }
    FILE *f = fopen(path, "r");
    if (!f) {
        O2N_INFO("NVN: %s does not exist yet, so nothing is read ahead in this run; the shaders it "
                 "loads go into that file",
                 WARM_NAME);
        return;
    }
    uint64_t *const list = malloc(WARM_MAX * sizeof(*list));
    const uint32_t n = list ? keys_from_file(f, list, WARM_MAX) : 0;
    fclose(f);
    if (!list) {
        return;
    }
    g_warm = list;
    g_warm_n = keys_sort_unique(list, n);
    O2N_INFO("NVN: %s names %u shaders from runs before; as soon as the game registers one of them "
             "it is read in advance",
             WARM_NAME, g_warm_n);
}

static bool warm_has(uint64_t key)
{
    return key_search(g_warm, g_warm_n, sizeof(*g_warm), key) != NULL;
}

/* This run loaded key: the file gets it if it is new. */
static void warm_add(uint64_t key)
{
    static FILE *f;
    if (g_warm_n + g_warm_added >= WARM_MAX || warm_has(key)) {
        return;
    }
    if (!f) {
        char path[O2N_PATH_MAX];
        f = game_path(path, WARM_NAME) ? fopen(path, "a") : NULL;
        if (!f) {
            g_warm_added = WARM_MAX; /* one try */
            return;
        }
    }
    fprintf(f, "%016lx\n", LU(key));
    if (++g_warm_added % 16 == 1) {
        fflush(f);
    }
}

/* When the game first registered each key, and the first loads by the time
   since: under 50 ms, 1 s, 10 s, longer, and never registered. */
#define SEEN_SET 16384u
static uint64_t g_seen_key[SEEN_SET], g_seen_tick[SEEN_SET];
static uint64_t g_gap[5];

static void seen_note(uint64_t key)
{
    static uint32_t n;
    if (key_add(g_seen_key, SEEN_SET, &n, key)) {
        g_seen_tick[key_place(g_seen_key, SEEN_SET, key)] = armGetSystemTick();
    }
}

/* For the first load of key: the ms since it was registered, -1 if it never
   was. */
static int64_t seen_gap(uint64_t key)
{
    const uint32_t i = key_place(g_seen_key, SEEN_SET, key);
    if (!g_seen_key[i]) {
        g_gap[4]++;
        return -1;
    }
    const uint64_t ms = armTicksToNs(armGetSystemTick() - g_seen_tick[i]) / 1000000ull;
    g_gap[(ms >= 50) + (ms >= 1000) + (ms >= 10000)]++;
    return (int64_t)ms;
}

/* The entry of key, whatever its state; NULL: none. */
static PfEnt *pf_find(uint64_t key)
{
    for (PfEnt *e = g_pf.e; e < g_pf.e + g_pf_ents; e++) {
        if (e->key == key && e->state != PF_FREE) {
            return e;
        }
    }
    return NULL;
}

/* The oldest entry in this state but `not`. */
static PfEnt *pf_oldest(uint32_t state, const PfEnt *not)
{
    PfEnt *old = NULL;
    for (PfEnt *e = g_pf.e; e < g_pf.e + g_pf_ents; e++) {
        if (e->state == state && e != not && (!old || e->seq < old->seq)) {
            old = e;
        }
    }
    return old;
}

/* Frees a READY entry. */
static void pf_drop(PfEnt *e)
{
    free(e->buf);
    e->buf = NULL;
    e->state = PF_FREE;
    g_pf.bytes -= e->size;
}

/* Makes room: drops the oldest READY entry but `not`, read in vain. NULL:
   there is none. */
static PfEnt *pf_evict(const PfEnt *not)
{
    PfEnt *const old = pf_oldest(PF_READY, not);
    if (old) {
        pf_drop(old);
        g_pf.evicted++;
    }
    return old;
}

static bool pf_heap_room(uint32_t size)
{
    return g_pf_ents != PF_ENTS_MAX ||
           mallinfo().uordblks + (uint64_t)size + PF_HEAP_SPARE <= O2N_LAUNCHER_HEAP;
}

/* The thread's read of a pack entry, without the lock. NULL: failed, or
   *no_room. */
static uint8_t *pf_read(uint64_t key, uint32_t *size, bool *no_room)
{
    PackPart *part;
    const O2nPackIndex *ix = pack_find(key, &part);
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
    *size = ix->size;
    *no_room = !pf_heap_room(ix->size);
    uint8_t *buf = *no_room ? NULL : malloc(ix->size);
    if (buf && fseek(*f, (long)ix->off, SEEK_SET) == 0 && fread(buf, 1, ix->size, *f) == ix->size) {
        return buf;
    }
    free(buf);
    return NULL;
}

/* The oldest request, which is the thread's from now on. Waits for one. */
static PfEnt *pf_next(void)
{
    PfEnt *e = pf_oldest(PF_QUEUED, NULL);
    while (!e) {
        condvarWait(&g_pf.work, &g_pf.lock);
        e = pf_oldest(PF_QUEUED, NULL);
    }
    e->state = PF_READING;
    return e;
}

/* The end of the read of e: size bytes in buf for a load to find, or NULL. */
static void pf_ended(PfEnt *e, uint8_t *buf, uint32_t size)
{
    if (buf) {
        *e = (PfEnt){.key = e->key, .seq = ++g_pf.seq, .asked = e->asked, .buf = buf,
                     .size = size, .state = PF_READY};
        g_pf.bytes += size;
        while (g_pf.bytes > g_pf_bytes && pf_evict(e)) {
        }
    } else {
        e->state = PF_FREE;
    }
    condvarWakeAll(&g_pf.done);
}

static void pf_main(void *arg)
{
    (void)arg;
    mutexLock(&g_pf.lock);
    for (;;) {
        PfEnt *const e = pf_next();
        const uint64_t key = e->key, begun = armGetSystemTick();
        g_pf.queue_ticks += begun - e->asked;

        mutexUnlock(&g_pf.lock); /* the read takes long */
        uint32_t size = 0;
        bool no_room = false;
        uint8_t *const buf = pf_read(key, &size, &no_room);
        mutexLock(&g_pf.lock);

        g_pf.reads++;
        g_pf.read_ticks += armGetSystemTick() - begun;
        g_pf.heap_skips += !buf && no_room;
        g_pf.failed_reads += !buf && !no_room;
        pf_ended(e, buf, size);
    }
}

/* Starts the thread at the first request. One try. */
static bool pf_start(void)
{
    if (g_pf.up || g_pf.failed) {
        return g_pf.up;
    }
    condvarInit(&g_pf.done);
    condvarInit(&g_pf.work);
    mutexInit(&g_pf.lock);
    Thread *const t = &g_pf.t;
    Result rc = threadCreate(t, pf_main, NULL, NULL, PF_STACK, PF_PRIO, -2);
    const bool made = R_SUCCEEDED(rc);
    if (made) {
        svcSetThreadCoreMask(t->handle, -3, PF_CORES);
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
             PF_PRIO, PF_CORES, g_pf_bytes >> 20);
    return true;
}

static NvnShader *sh_kept(uint64_t key);

/* A place for a request: a free one, or that of the oldest READY entry. NULL:
   all are still to be read. */
static PfEnt *pf_place(void)
{
    for (PfEnt *e = g_pf.e; e < g_pf.e + g_pf_ents; e++) {
        if (e->state == PF_FREE) {
            return e;
        }
    }
    return pf_evict(NULL);
}

/* NC_SHADER_SEEN: the game registered key. Service thread. */
static void pf_request(uint64_t key)
{
    seen_note(key);
    pack_open();
    PackPart *part;
    const uint64_t src = swap_key(key); /* what its load will read */
    if (g_pf.failed || !warm_has(key) || sh_kept(key) || !pack_find(src, &part) || !pf_start()) {
        return;
    }
    mutexLock(&g_pf.lock);
    if (!pf_find(src)) {
        PfEnt *const e = pf_place();
        if (e) {
            *e = (PfEnt){.key = src, .seq = ++g_pf.seq, .asked = armGetSystemTick(),
                         .state = PF_QUEUED};
            condvarWakeOne(&g_pf.work);
        }
        g_pf.asked += e != NULL;
        g_pf.dropped += e == NULL;
    }
    mutexUnlock(&g_pf.lock);
}

/* The entry of key once the thread is not reading it, or still reads it
   PF_WAIT_MAX_NS after `since`; NULL: there is none. *waited: it had to wait
   for the thread. */
static PfEnt *pf_settled(uint64_t key, uint64_t since, bool *waited)
{
    PfEnt *e;
    *waited = false;
    while ((e = pf_find(key)) && e->state == PF_READING &&
           armTicksToNs(armGetSystemTick() - since) < PF_WAIT_MAX_NS) {
        *waited = true;
        condvarWaitTimeout(&g_pf.done, &g_pf.lock, 10000000ull);
    }
    return e;
}

/* What a load of size bytes gets of entry e: what was read, the caller's from
   now on, or NULL, and then the load reads it itself. */
static uint8_t *pf_claim(PfEnt *e, uint32_t size)
{
    uint8_t *buf = NULL;
    if (e->state == PF_READY) {
        if (e->size == size) {
            g_pf.found++;
            buf = e->buf;
            e->buf = NULL;
        }
        pf_drop(e);
        return buf;
    }
    g_pf.own++;
    if (e->state == PF_QUEUED) {
        e->state = PF_FREE;
    } /* else what comes of the read goes when it is the oldest */
    return buf;
}

/* For a load: the pack entry of key if the thread has read it (the caller
   frees it), after waiting for a read that has begun. NULL: the caller
   reads. */
static uint8_t *pf_take(uint64_t key, uint32_t size)
{
    uint8_t *buf = NULL;
    if (g_pf.up) {
        const uint64_t begun = armGetSystemTick();
        bool waited;
        mutexLock(&g_pf.lock);
        PfEnt *const e = pf_settled(key, begun, &waited);
        if (e) {
            buf = pf_claim(e, size);
        }
        if (waited) {
            g_pf.waited++;
            g_pf.wait_ticks += armGetSystemTick() - begun;
        }
        mutexUnlock(&g_pf.lock);
    }
    return buf;
}

/* --- diagnostics: shaders a run used, and their textures ---------------------------- */

/* logs/shaders-loaded.txt, a line for each key loaded: the key, "fix" or the
   number of its pack part, the uptime in ms, and the ms since the game had
   registered it (-1: it had not). Read-ahead can be tried offline with
   that. */
#define LOADED_SET 32768
static FILE *g_loaded_file;

static void note_loaded(uint64_t key, const PackPart *part)
{
    static uint64_t set[LOADED_SET];
    static uint32_t n;
    if (!key_add(set, LOADED_SET, &n, key)) {
        return;
    }
    const long gap = (long)seen_gap(key);
    warm_add(key);
    FILE *f = log_lazy(&g_loaded_file, "shaders-loaded.txt");
    if (!f) {
        return;
    }
    char from[16] = "fix";
    if (!from_fix(part)) {
        snprintf(from, sizeof(from), "%u", (uint32_t)(part - g_packs) - g_fix_open);
    }
    fprintf(f, "%016lx %s %lu %ld\n", LU(key), from,
            LU(armTicksToNs(armGetSystemTick()) / 1000000ull), gap);
    if (n % 64 == 1) {
        fflush(f);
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
#define IMG_NOTES_MAX 4096u
static FILE *g_img_file;
static uint32_t g_img_notes; /* IMG_NOTES_MAX: no more */

static const uint8_t *gpu_cpu_any(uint64_t gpu, uint64_t n);
static uint64_t tic_addr(const uint32_t *w);
static void tic_log(uint32_t qi, uint32_t id, const uint32_t *w, const char *why);

/* That file for one more line, NULL if it takes none. */
static FILE *img_log(void)
{
    FILE *f = NULL;
    if (g_img_notes < IMG_NOTES_MAX) {
        f = log_lazy(&g_img_file, "shader-images.txt");
        g_img_notes = f ? g_img_notes + 1 : IMG_NOTES_MAX;
    }
    /* The first shows at once that the file is there, the last ends it. */
    if (f && (g_img_notes == 1 || g_img_notes == IMG_NOTES_MAX)) {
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

/* The shader's image binding k got this handle: a line for the file, unless
   the last one for the binding had the same format. */
static void note_image(NvnShader *s, uint32_t k, uint64_t handle)
{
    uint32_t buffer = 0;
    const uint32_t format = image_format(handle, &buffer);
    if (!format || format > UINT16_MAX || format == s->img_fmt[k]) {
        return;
    }
    s->img_fmt[k] = (uint16_t)format;
    FILE *const out = img_log();
    if (out) {
        fprintf(out, "%016lx %u 0x%x %u\n", LU(s->key), s->img[k].slot & 7u, format, buffer);
    }
}

/* The pool of a GPU address, as o2n_nvn_gpu_pool. The notes ask that for all
   textures and buffers of each draw, so the replay thread keeps the answers,
   by page (blocks start on pages), until the index of blocks changes. */
static int note_pool(uint64_t gpu)
{
    static struct {
        uint64_t page; /* + 1; 0: free */
        uint32_t seq;
        int slot;
    } memo[1024];
    const uint32_t seq = __atomic_load_n(&g_nvn_gpu_spans.seq, __ATOMIC_ACQUIRE);
    const uint64_t page = (gpu >> 12) + 1;
    typeof(&memo[0]) m = &memo[(page ^ page >> 10) % 1024u];
    if (m->seq != seq || m->page != page) {
        m->slot = o2n_nvn_gpu_pool(gpu);
        m->seq = seq;
        m->page = page;
    }
    return m->slot;
}

/* The 8 words of descriptor id in the bound texture pool. NULL: past its end,
   or the CPU cannot read it. Where the pool is, is kept as in note_pool. */
static const uint32_t *tic_words(const NvnReplayState *rs, uint32_t id)
{
    static uint64_t at, count;
    static uint32_t seq;
    static const uint8_t *cpu;
    const uint64_t pool = rs->bound.tex_pool[0], n = rs->bound.tex_pool[1];
    if (!pool || id >= n) {
        return NULL;
    }
    const uint32_t now = __atomic_load_n(&g_nvn_gpu_spans.seq, __ATOMIC_ACQUIRE);
    if (seq != now || at != pool || count != n) {
        seq = now;
        at = pool;
        count = n;
        cpu = gpu_cpu_any(pool, n * 32);
    }
    /* A pool that does not lie in one piece of memory: only the descriptor. */
    const uint8_t *w = cpu ? cpu + id * 32ull : gpu_cpu_any(pool + id * 32ull, 32);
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
    static uint64_t told[128];
    static uint32_t n;
    static uint64_t recent[64]; /* by tag: nearly all calls end here */
    if (n == 128 || !slot || slot > nvn_pools_top()) {
        return;
    }
    const NvnPoolHost *h = &g_nvn.pools[slot - 1];
    if (!(h->flags & NVN_POOL_GPU_UNCACHED)) {
        return;
    }
    tag ^= (uint64_t)slot << 48;
    uint64_t *r = &recent[(tag ^ tag >> 20 ^ tag >> 44) % 64u];
    if (*r == tag) {
        return;
    }
    *r = tag;
    if (key_index(told, n, tag) < n) {
        return;
    }
    told[n++] = tag;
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

/* The same for a buffer at addr: "vertex", "index" or "uniform", each with a
   kind of its own. */
static void note_uncached_buf(uint64_t addr, uint64_t kind, const char *what)
{
    if (!g_o2n_gfx.diagnostics || !addr) {
        return;
    }
    const int pool = note_pool(addr);
    if (pool > 0) {
        note_uncached((uint32_t)pool, 1ull << 62 | kind, "%s buffers (first at 0x%lx)", what,
                      LU(addr));
    }
}

/* With diagnostics on: the shader's texture binding got handle h. For both
   notes above, a pitch-linear texture and one in a GPU-uncached pool. */
static void note_pitch(const NvnReplayState *rs, NvnShader *s, uint32_t binding, uint32_t h)
{
    const uint32_t bit = 1u << (binding & 31u);
    const uint32_t *w = s->pitch_noted & bit ? NULL : tic_words(rs, h & 0xFFFFFu);
    if (!w) {
        return;
    }
    const uint64_t addr = tic_addr(w);
    const int pool = addr ? note_pool(addr) : 0;
    if (pool > 0) {
        note_uncached((uint32_t)pool, s->key, "a texture of shader %016lx binding %u", LU(s->key),
                      binding);
    }
    const uint32_t kind = (w[2] >> 21) & 7u;
    if (kind == 1 || kind == 2) { /* pitch, with a colour key or without */
        s->pitch_noted |= bit;
        FILE *f = img_log();
        if (f) {
            fprintf(f, "%016lx t%u pitch\n", LU(s->key), binding);
        }
    }
}

static void flush_missing(void)
{
    FILE *const files[] = {g_missing_file, g_loaded_file, g_img_file};
    for (uint32_t i = 0; i < 3; i++) {
        if (files[i]) {
            fflush(files[i]);
        }
    }
}
