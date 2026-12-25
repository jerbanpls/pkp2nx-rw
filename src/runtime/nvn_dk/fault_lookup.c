/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- diagnostics: what a GPU fault report looks up ----------------------------
 *
 * Kept while all is well, so that a fault can be told from its address: GPU
 * ranges that came and went, the targets written lately, and all writes in
 * order. "submits" is always submits_all at that time. Service thread, but
 * blocks can also come and go on others. */

static inline uint32_t queue_index(const NvnQueueHost *q)
{
    return (uint32_t)(q - g_nvn.queues);
}

static uint64_t submits_all(void)
{
    uint64_t n = 0;
    for (const NvnQueueHost *q = g_nvn.queues; q < g_nvn.queues + NVN_MAX_QUEUES; q++) {
        n += q->submits;
    }
    return n;
}

uint64_t o2n_nvn_submits_all(void)
{
    return submits_all();
}

/* A fault address is near a range when it is in it, this far behind its end
   (writes past the end), or this far ahead of its start. */
#define SPACE_NEAR_BELOW (64ull << 20)
#define SPACE_NEAR_ABOVE (4ull << 20)

/* Whether addr is near [lo, lo + size); *d: how far off, 0 inside. */
static bool near_range(uint64_t addr, uint64_t lo, uint64_t size, uint64_t *d)
{
    const uint64_t end = lo + size;
    if (addr < lo) {
        *d = lo - addr;
        return *d < SPACE_NEAR_ABOVE;
    }
    if (addr < end) {
        *d = 0;
        return true;
    }
    *d = addr - end + 1;
    return *d <= SPACE_NEAR_BELOW;
}

/* Where [lo, lo + size) lies from addr, in words. */
static void near_text(char *s, size_t n, uint64_t addr, uint64_t lo, uint64_t size)
{
    if (addr < lo) {
        snprintf(s, n, "starts 0x%lx above it", LU(lo - addr));
    } else if (addr < lo + size) {
        snprintf(s, n, "holds it at +0x%lx", LU(addr - lo));
    } else {
        snprintf(s, n, "ends 0x%lx below it", LU(addr - (lo + size)));
    }
}

/* The NEAREST_MAX entries with the smallest keys, in order; among equals the
   one put first. */
#define NEAREST_MAX 32u
typedef struct {
    uint32_t n;
    struct {
        uint64_t key;
        uint32_t id;
    } e[NEAREST_MAX];
} Nearest;

static void nearest_put(Nearest *l, uint32_t max, uint64_t key, uint32_t id)
{
    if (l->n == max) {
        if (l->e[max - 1].key <= key) {
            return;
        }
        l->n--;
    }
    uint32_t i = l->n++;
    for (; i && l->e[i - 1].key > key; i--) {
        l->e[i] = l->e[i - 1];
    }
    l->e[i].key = key;
    l->e[i].id = id;
}

/* The last GPU ranges that went, for gpu_addr_describe: a fault there is
   work that ran after they had gone. slot: the pool whose block it was, 0
   for an image mapping of the runtime's, GONE_ANY for any other deko3d block
   (__wrap_dkMemBlockDestroy). */
#define GONE_N 512
#define GONE_ANY UINT32_MAX
static struct {
    uint64_t gpu, size, submits;
    uint32_t slot;
} g_gone[GONE_N];
static uint32_t g_gone_n;

/* The last render targets bound, an entry for each texture, image and view;
   the one bound longest ago makes room. They are described as they were
   then: before a fault the slot may get another texture, and the memory of
   the record may be used again. The flight recorder alone does not do, as
   its window can start after the pass that faulted. */
typedef struct {
    uint64_t img, bytes;       /* its image */
    uint64_t first, last;      /* records */
    uint64_t submits, binds;   /* binds 0: the entry is free */
    uint32_t tex, queue;
    uint32_t w, h, fmt, vfmt;  /* vfmt: the view's own format, or 0 */
    uint16_t level, layer;
} SeenTarget;
#define DEPTH_SEEN_N 32u
#define COLOR_SEEN_N 64u
#define COLOR_LOG_MAX 12u
static SeenTarget g_depth_seen[DEPTH_SEEN_N], g_color_seen[COLOR_SEEN_N];

static uint64_t tex_img_gpu(const NvnTexHost *t);

static void target_note(SeenTarget *list, uint32_t n, const NvnQueueHost *q, uint32_t tex,
                        const SeenTarget *view)
{
    const NvnTexHost *t = nvn_tex_host(tex);
    const uint64_t img = tex_img_gpu(t);
    SeenTarget *e = NULL, *oldest = list;
    uint64_t oldest_at = UINT64_MAX;
    for (SeenTarget *s = list; s < list + n && !e; s++) {
        if (s->binds && s->tex == tex && s->img == img && s->vfmt == view->vfmt &&
            s->level == view->level && s->layer == view->layer) {
            e = s;
        }
        const uint64_t at = s->binds ? s->last + 1 : 0;
        if (at < oldest_at) {
            oldest_at = at;
            oldest = s;
        }
    }
    if (!e) {
        e = oldest;
        *e = *view;
        e->tex = tex;
        e->img = img;
        e->first = q->records;
        if (t) {
            e->bytes = t->ibytes;
            e->w = t->width;
            e->h = t->height;
            e->fmt = t->format;
        }
    }
    e->binds++;
    e->last = q->records;
    e->queue = queue_index(q) + 1;
    e->submits = submits_all();
}

static void depth_seen_note(const NvnQueueHost *q, uint32_t tex)
{
    static const SeenTarget whole;
    target_note(g_depth_seen, DEPTH_SEEN_N, q, tex, &whole);
}

/* Colour targets, and whatever else writes textures: clears, copies,
   resolves. */
static void color_seen_note(const NvnQueueHost *q, uint32_t tex, const NvnView *v)
{
    const SeenTarget view = {
        .vfmt = (v->set & NVN_VIEW_FORMAT) ? v->format : 0,
        .level = (uint16_t)((v->set & NVN_VIEW_LEVELS) ? v->base_level : 0),
        .layer = (uint16_t)((v->set & NVN_VIEW_LAYERS) ? v->min_layer : 0),
    };
    target_note(g_color_seen, COLOR_SEEN_N, q, tex, &view);
}

/* For a fault report: who bound the target, when and how often. */
#define SEEN_USE_MAX 160u
static void seen_use(char text[SEEN_USE_MAX], const SeenTarget *s, uint64_t submits_now)
{
    snprintf(text, SEEN_USE_MAX,
             "queue %u records %lu..%lu (%lu binds), last %lu submits before", s->queue,
             LU(s->first), LU(s->last), LU(s->binds), LU(submits_now - s->submits));
}

/* In a fault report: the colour textures of that list near addr, nearest
   first. */
static void color_seen_log(uint64_t addr)
{
    Nearest near = {0};
    for (uint32_t i = 0; i < COLOR_SEEN_N; i++) {
        const SeenTarget *s = &g_color_seen[i];
        uint64_t d;
        if (s->binds && s->img && near_range(addr, s->img, s->bytes, &d)) {
            nearest_put(&near, COLOR_LOG_MAX, d, i);
        }
    }
    const uint64_t now = submits_all();
    for (uint32_t i = 0; i < near.n; i++) {
        const SeenTarget *s = &g_color_seen[near.e[i].id];
        char rel[64], as[16] = "", use[SEEN_USE_MAX];
        near_text(rel, sizeof(rel), addr, s->img, s->bytes);
        seen_use(use, s, now);
        if (s->vfmt) {
            snprintf(as, sizeof(as), " as 0x%x", s->vfmt);
        }
        O2N_ERR("NVN:   written lately: texture %u (%ux%u format 0x%x%s L%u/%u) image "
                "0x%lx+0x%lx %s, %s",
                s->tex, s->w, s->h, s->fmt, as, s->level, s->layer, LU(s->img), LU(s->bytes), rel,
                use);
    }
    if (!near.n) {
        O2N_ERR("NVN:   none of the colour textures drawn into of late is close to it");
    }
}

typedef struct {
    uint32_t w, h, format;
} TexFacts;

/* For the lines: a slot's size and format, zeros if it has no texture. */
static TexFacts tex_facts(uint32_t slot)
{
    const NvnTexHost *t = slot ? nvn_tex_host(slot) : NULL;
    return t ? (TexFacts){t->width, t->height, t->format} : (TexFacts){0, 0, 0};
}

/* And all of the depth targets, by their last bind, the newest at the end. */
static void depth_seen_log(void)
{
    _Static_assert(DEPTH_SEEN_N <= NEAREST_MAX, "all depth targets listed");
    Nearest order = {0};
    for (const SeenTarget *s = g_depth_seen; s < g_depth_seen + DEPTH_SEEN_N; s++) {
        if (s->binds) {
            nearest_put(&order, DEPTH_SEEN_N, s->last, (uint32_t)(s - g_depth_seen));
        }
    }
    const uint64_t now = submits_all();
    for (uint32_t i = 0; i < order.n; i++) {
        const SeenTarget *s = &g_depth_seen[order.e[i].id];
        const TexFacts is = tex_facts(s->tex); /* as it is by now */
        char use[SEEN_USE_MAX];
        seen_use(use, s, now);
        O2N_ERR("NVN:   depth target lately: texture %u (%ux%u format 0x%x) image 0x%lx+0x%lx, %s",
                s->tex, is.w, is.h, is.format, LU(s->img), LU(s->bytes), use);
    }
}

/* The write log: each write the replay sends, in order, with its record and
   the GPU range it may touch (for a target its whole image). The lists above
   have one entry a texture, and lose the older writes of a long window; a
   fault report lists these from the first list the GPU had not finished. */
#define WLOG_DUMP_MAX 800u /* lines of it in a report */
#define WLOG_N 4096u       /* entries: a power of two */
enum { /* what wrote; 0 is none of these */
    W_COLOR = 1, W_DEPTH, W_CLEAR, W_COPY, W_BLIT, W_B2T, W_RESOLVE, W_DLSS, W_REPORT, W_BUF,
    W_KINDS
};
static const char *const k_wlog_name[W_KINDS] = {
    [0] = "?",
    [W_COLOR] = "colour target",
    [W_DEPTH] = "depth target",
    [W_CLEAR] = "texture clear",
    [W_COPY] = "texture copy",
    [W_BLIT] = "texture blit",
    [W_B2T] = "buffer-to-texture copy",
    [W_RESOLVE] = "resolve",
    [W_DLSS] = "DLSS stand-in",
    [W_REPORT] = "report",
    [W_BUF] = "buffer write",
};
typedef struct {
    uint64_t rec, lo, n;     /* n 0: the size is not known */
    uint32_t tex, fmt, vfmt; /* tex 0: a buffer */
    int32_t rx, ry;          /* the region written, if any (rw not 0) */
    uint32_t rw, rh;
    uint16_t w, h;           /* the texture's size */
    uint16_t level, layer;
    uint8_t kind, queue;
} WlogEntry;
static WlogEntry g_wlog[WLOG_N];
static uint64_t g_wlog_n; /* writes logged so far */

static inline WlogEntry *wlog_at(uint64_t i)
{
    return &g_wlog[i & (WLOG_N - 1)];
}

/* Texture tex is written through view v (NULL: as it is), all of it or the
   region r. */
static void wlog_tex(const NvnQueueHost *q, uint8_t kind, uint32_t tex, const NvnView *v,
                     const NvnCopyRegion *r)
{
    const uint32_t set = v ? v->set : 0;
    const NvnTexHost *const t = nvn_tex_host(tex);
    WlogEntry *e = wlog_at(g_wlog_n++);
    *e = (WlogEntry){
        .rec = q->records,
        .lo = tex_img_gpu(t),
        .tex = tex,
        .vfmt = (set & NVN_VIEW_FORMAT) ? v->format : 0,
        .level = (uint16_t)((set & NVN_VIEW_LEVELS) ? v->base_level : 0),
        .layer = (uint16_t)((set & NVN_VIEW_LAYERS) ? v->min_layer : 0),
        .kind = kind,
        .queue = (uint8_t)(queue_index(q) + 1),
    };
    if (t) {
        e->n = t->ibytes;
        e->fmt = t->format;
        e->w = (uint16_t)t->width;
        e->h = (uint16_t)t->height;
    }
    if (r) {
        e->rx = r->x;
        e->ry = r->y;
        e->rw = r->width > 0 ? (uint32_t)r->width : 0;
        e->rh = r->height > 0 ? (uint32_t)r->height : 0;
    }
}

/* n bytes at GPU address a are written, 0 for not known. */
static void wlog_buf(const NvnQueueHost *q, uint8_t kind, uint64_t a, uint64_t n)
{
    *wlog_at(g_wlog_n++) = (WlogEntry){.rec = q->records, .lo = a, .n = n, .kind = kind,
                                       .queue = (uint8_t)(queue_index(q) + 1)};
}

/* One write in a fault report. True: it is near the fault address addr. */
static bool wlog_line(const WlogEntry *e, uint64_t addr)
{
    char what[96] = "", region[64] = "", rel[64] = "";
    if (e->tex) {
        /* The view: its own format, if it has one, and its place. */
        char view[40];
        const int at = e->vfmt ? snprintf(view, sizeof(view), " as 0x%x", e->vfmt) : 0;
        snprintf(view + at, sizeof(view) - (size_t)at, " L%u/%u)", e->level, e->layer);
        snprintf(what, sizeof(what), " texture %u (%ux%u format 0x%x%s", e->tex, e->w, e->h,
                 e->fmt, view);
    }
    if (e->rw) {
        snprintf(region, sizeof(region), " region %d,%d %ux%u", e->rx, e->ry, e->rw, e->rh);
    }
    const uint64_t end = e->lo + e->n;
    const bool known = e->lo && e->n && addr >= e->lo;
    const bool inside = known && addr < end;
    const bool behind = known && !inside && addr - end < SPACE_NEAR_BELOW;
    if (inside) {
        snprintf(rel, sizeof(rel), " <- holds the fault address at +0x%lx", LU(addr - e->lo));
    } else if (behind) {
        snprintf(rel, sizeof(rel), " <- ends 0x%lx below the fault address", LU(addr - end));
    }
    O2N_ERR("NVN:   #%lu %s%s at 0x%lx+0x%lx%s%s", LU(e->rec),
            k_wlog_name[e->kind < W_KINDS ? e->kind : 0], what, LU(e->lo), LU(e->n), region, rel);
    return inside || behind;
}

/* Lists queue qi's writes from record lo on, as far back as the log goes. */
static void wlog_dump(uint32_t qi, uint64_t lo, uint64_t addr)
{
    const uint64_t end = g_wlog_n, oldest = end > WLOG_N ? end - WLOG_N : 0;
    uint64_t start = end;
    while (start > oldest && wlog_at(start - 1)->rec >= lo) {
        start--;
    }
    uint32_t n = 0;
    for (uint64_t i = start; i < end; i++) {
        n += wlog_at(i)->queue == qi + 1;
    }
    O2N_ERR("NVN: queue %u: it sent %u writes since record %lu%s%s", qi + 1, n, LU(lo),
            oldest && start == oldest ? " (more came before them, but the write log no longer has "
                                        "those)" : "",
            n > WLOG_DUMP_MAX ? " (the first ones listed)" : "");
    uint32_t near = 0, left = WLOG_DUMP_MAX;
    for (uint64_t i = start; i < end && left; i++) {
        if (wlog_at(i)->queue == qi + 1) {
            near += wlog_line(wlog_at(i), addr);
            left--;
        }
    }
    O2N_ERR("NVN: queue %u: %u of them went to places close to the fault address", qi + 1, near);
}

/* The last GPU ranges the runtime mapped and unmapped, with where: what was
   at the fault address when the work that faulted was sent need not be what
   is there now. what: O2N_SPACE_* or, for one that went, SPACE_*. */
#define SPACE_N 2048
#define SPACE_LOG_MAX 16u
enum { SPACE_POOL_BLOCK = 3, SPACE_ANY_BLOCK, SPACE_XIMG };
typedef struct {
    uint64_t gpu, size, submits, ra; /* ra: the call that made a block */
    uint32_t slot;
    uint8_t what, gone;
} SpaceNote;
static SpaceNote g_space[SPACE_N];
static uint32_t g_space_n;

static void space_note_at(uint32_t what, uint32_t slot, uint64_t gpu, uint64_t size, uint64_t ra,
                          bool gone)
{
    if (gpu == DK_GPU_ADDR_INVALID || !size) {
        return;
    }
    const uint32_t i = __atomic_fetch_add(&g_space_n, 1, __ATOMIC_RELAXED);
    g_space[i % SPACE_N] = (SpaceNote){.gpu = gpu, .size = size, .submits = submits_all(),
                                       .ra = ra, .slot = slot, .what = (uint8_t)what,
                                       .gone = gone};
}

/* A GPU range came, for the lists of a fault report. */
void o2n_nvn_space_note(uint32_t what, uint32_t slot, uint64_t gpu, uint64_t size)
{
    space_note_at(what, slot, gpu, size, 0, false);
}

/* And one of pool slot that goes. */
void o2n_nvn_gone_note(uint32_t slot, uint64_t gpu, uint64_t size)
{
    const uint32_t i = __atomic_fetch_add(&g_gone_n, 1, __ATOMIC_RELAXED) % GONE_N;
    g_gone[i].gpu = gpu;
    g_gone[i].size = size;
    g_gone[i].slot = slot;
    g_gone[i].submits = submits_all();
    if (slot == GONE_ANY) {
        space_note_at(SPACE_ANY_BLOCK, 0, gpu, size, 0, true);
    } else {
        space_note_at(slot ? SPACE_POOL_BLOCK : SPACE_XIMG, slot, gpu, size, 0, true);
    }
}

/* What a noted range was. */
static void space_what(const SpaceNote *s, char *out, size_t n)
{
    char maker[48];
    if (s->what == O2N_SPACE_BLOCK) {
        o2n_gate_describe(s->ra, maker, sizeof(maker));
        if (!s->slot) {
            snprintf(out, n, "a deko3d block made by the runtime itself (in %s)", maker);
        } else {
            snprintf(out, n, "a block of pool %u (made at %s)", s->slot, maker);
        }
        return;
    }
    /* The others by their kind, with the pool's slot where %u is. */
    static const char *const k_say[] = {
        [O2N_SPACE_XGENERIC] = "pool %u's block-linear image mapping",
        [O2N_SPACE_XDEPTH] = "pool %u's depth image mapping",
        [SPACE_POOL_BLOCK] = "a block of pool %u",
        [SPACE_ANY_BLOCK] = "a deko3d memory block",
        [SPACE_XIMG] = "an image mapping of the runtime's",
    };
    snprintf(out, n, k_say[s->what <= SPACE_XIMG ? s->what : SPACE_ANY_BLOCK], s->slot);
}

/* In a fault report: the noted ranges near addr, nearest first and the newest
   first among equals. */
static void space_log(uint64_t addr)
{
    const uint32_t made = g_space_n, top = made < SPACE_N ? made : SPACE_N;
    Nearest near = {0};
    uint32_t found = 0;
    for (uint32_t back = 1; back <= top; back++) {
        const uint32_t k = (made - back) % SPACE_N;
        uint64_t d;
        if (near_range(addr, g_space[k].gpu, g_space[k].size, &d)) {
            found++;
            nearest_put(&near, SPACE_LOG_MAX, d, k);
        }
    }
    const uint64_t now = submits_all();
    for (uint32_t i = 0; i < near.n; i++) {
        const SpaceNote *s = &g_space[near.e[i].id];
        char what[128], rel[64];
        space_what(s, what, sizeof(what));
        near_text(rel, sizeof(rel), addr, s->gpu, s->size);
        O2N_ERR("NVN:   %s 0x%lx..0x%lx: %s, %s %lu submits before",
                s->gone ? "unmapped" : "mapped", LU(s->gpu), LU(s->gpu + s->size), rel, what,
                LU(now - s->submits));
    }
    if (!near.n) {
        O2N_ERR("NVN:   of the last %u changes the runtime made to GPU mappings, none was near it",
                top);
    } else if (found > near.n) {
        O2N_ERR("NVN:   (left out here: %u more out of the %u newest around it)",
                found - near.n, top);
    }
}

/* In a fault report: the images nearest addr of all textures the runtime
   still has a record of. A write past an image's end faults behind its
   mapping. */
#define IMG_NEAR_MAX 6u
static void img_near_log(uint64_t addr)
{
    Nearest near = {0};
    for (uint32_t b = 0; b < NVN_TEX_BLOCKS; b++) {
        const NvnTexHost *t = __atomic_load_n(&g_nvn.tex[b], __ATOMIC_ACQUIRE);
        for (uint32_t i = 0; t && i < NVN_TEX_BLOCK; i++, t++) {
            const uint64_t img = tex_img_gpu(t);
            uint64_t d;
            if (img && t->ibytes && near_range(addr, img, t->ibytes, &d)) {
                nearest_put(&near, IMG_NEAR_MAX, d, b * NVN_TEX_BLOCK + i + 1);
            }
        }
    }
    for (uint32_t i = 0; i < near.n; i++) {
        const uint32_t slot = near.e[i].id;
        const NvnTexHost *t = nvn_tex_host(slot);
        const uint64_t img = tex_img_gpu(t);
        char rel[64];
        near_text(rel, sizeof(rel), addr, img, t->ibytes);
        O2N_ERR("NVN:   0x%lx..0x%lx is an image: %s, of texture %u (%ux%u format 0x%x, pool %u "
                "+0x%lx, %s)",
                LU(img), LU(img + t->ibytes), rel, slot, t->width, t->height, t->format, t->pool,
                LU(t->poff), !t->used ? "freed" : t->fini ? "finalized, kept" : "live");
    }
    if (!near.n) {
        O2N_ERR("NVN:   and no texture's image is near it");
    }
}

/* All dkMemBlockDestroy calls come here (app/Makefile): the block is noted,
   unless the one before was noted for the same address, with its pool. */
void __real_dkMemBlockDestroy(DkMemBlock mb);
void __wrap_dkMemBlockDestroy(DkMemBlock mb)
{
    if (mb) {
        const DkGpuAddr gpu = dkMemBlockGetGpuAddr(mb);
        const uint32_t size = dkMemBlockGetSize(mb), n = __atomic_load_n(&g_gone_n, __ATOMIC_RELAXED);
        const bool noted = n && g_gone[(n - 1) % GONE_N].gpu == gpu;
        if (!noted && size && gpu != DK_GPU_ADDR_INVALID) {
            o2n_nvn_gone_note(GONE_ANY, gpu, size);
        }
    }
    __real_dkMemBlockDestroy(mb);
}
