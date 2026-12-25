/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- diagnostics: what a GPU fault report looks up ----------------------------
 *
 * Kept while all is well, so that a fault can be told from its address: GPU
 * ranges that came and went, the targets written lately, and all writes in
 * order. "submits" is always o2n_nvn_submits_all at that time. Service thread,
 * but blocks can also come and go on others. */

static inline uint32_t queue_index(const NvnQueueHost *q)
{
    return (uint32_t)(q - g_nvn.queues);
}

/* The submits of all queues so far: the date of these notes. */
uint64_t o2n_nvn_submits_all(void)
{
    uint64_t n = 0;
    for (uint32_t i = 0; i < NVN_MAX_QUEUES; i++) {
        n += g_nvn.queues[i].submits;
    }
    return n;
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

/* What a slot's texture and its image are now; all 0 if there is none. */
typedef struct {
    uint64_t img, bytes; /* the image's address may be 0 alone */
    uint32_t w, h, format;
} TexNow;

/* A later part of the unit has it (capture.c). */
static uint64_t tex_img_gpu(const NvnTexHost *t);

static TexNow tex_now(uint32_t slot)
{
    const NvnTexHost *const t = nvn_tex_host(slot);
    return t ? (TexNow){tex_img_gpu(t), t->ibytes, t->width, t->height, t->format} : (TexNow){0};
}

/* What a view of a texture sets of its own, else 0. */
typedef struct {
    uint32_t format;
    uint16_t level, layer;
} ViewPart;

static ViewPart view_part(const NvnView *v)
{
    ViewPart p = {0};
    if (v->set & NVN_VIEW_FORMAT) {
        p.format = v->format;
    }
    if (v->set & NVN_VIEW_LEVELS) {
        p.level = v->base_level;
    }
    if (v->set & NVN_VIEW_LAYERS) {
        p.layer = v->min_layer;
    }
    return p;
}

/* The last render targets bound, an entry for each texture, image and view;
   the one bound longest ago makes room. They are described as they were
   then: before a fault the slot may get another texture, and the memory of
   the record may be used again. The flight recorder alone does not do, as
   its window can start after the pass that faulted. */
typedef struct {
    TexNow was;
    ViewPart view;
    uint32_t tex, queue;     /* the texture's slot; the queue counted from 1 */
    uint64_t first, last;    /* records */
    uint64_t submits, binds; /* binds 0: the entry is free */
} SeenTarget;
#define DEPTH_SEEN_N 32u
#define COLOR_SEEN_N 64u
#define COLOR_LOG_MAX 12u
static SeenTarget g_depth_seen[DEPTH_SEEN_N], g_color_seen[COLOR_SEEN_N];

/* An entry is found again by the texture, its image and the view. */
static bool target_same(const SeenTarget *s, uint32_t tex, uint64_t img, ViewPart view)
{
    return s->tex == tex && s->was.img == img && s->view.format == view.format &&
           s->view.level == view.level && s->view.layer == view.layer && s->binds;
}

/* For each target that is bound: the texture tex as `view` shows it goes into
   the list. */
static void target_note(SeenTarget *list, uint32_t n, const NvnQueueHost *q, uint32_t tex,
                        ViewPart view)
{
    const TexNow now = tex_now(tex);
    SeenTarget *at = list; /* its entry, or the one to go: a free one first */
    for (SeenTarget *s = list; s < list + n; s++) {
        if (target_same(s, tex, now.img, view)) {
            at = s;
            break;
        }
        if (at->binds && (!s->binds || s->last < at->last)) {
            at = s;
        }
    }
    if (!target_same(at, tex, now.img, view)) {
        *at = (SeenTarget){.was = now, .view = view, .tex = tex, .first = q->records};
    }
    at->binds++;
    at->last = q->records;
    at->queue = queue_index(q) + 1;
    at->submits = o2n_nvn_submits_all();
}

static void depth_seen_note(const NvnQueueHost *q, uint32_t tex)
{
    target_note(g_depth_seen, DEPTH_SEEN_N, q, tex, (ViewPart){0});
}

/* Colour targets, and whatever else writes textures: clears, copies,
   resolves. */
static void color_seen_note(const NvnQueueHost *q, const RecTarget *to)
{
    target_note(g_color_seen, COLOR_SEEN_N, q, to->tex, view_part(&to->view));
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
    for (const SeenTarget *s = g_color_seen; s < g_color_seen + COLOR_SEEN_N; s++) {
        uint64_t d;
        if (s->binds && s->was.img && near_range(addr, s->was.img, s->was.bytes, &d)) {
            nearest_put(&near, COLOR_LOG_MAX, d, (uint32_t)(s - g_color_seen));
        }
    }
    const uint64_t now = o2n_nvn_submits_all();
    for (uint32_t i = 0; i < near.n; i++) {
        const SeenTarget *s = &g_color_seen[near.e[i].id];
        const TexNow *const was = &s->was;
        char rel[64], as[16] = "", use[SEEN_USE_MAX];
        near_text(rel, sizeof(rel), addr, was->img, was->bytes);
        seen_use(use, s, now);
        if (s->view.format) {
            snprintf(as, sizeof(as), " as 0x%x", s->view.format);
        }
        O2N_ERR("NVN:   written lately: texture %u (%ux%u format 0x%x%s L%u/%u) image "
                "0x%lx+0x%lx %s, %s",
                s->tex, was->w, was->h, was->format, as, s->view.level, s->view.layer,
                LU(was->img), LU(was->bytes), rel, use);
    }
    if (!near.n) {
        O2N_ERR("NVN:   none of the colour textures drawn into of late is close to it");
    }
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
    const uint64_t now = o2n_nvn_submits_all();
    for (uint32_t i = 0; i < order.n; i++) {
        const SeenTarget *s = &g_depth_seen[order.e[i].id];
        const TexNow is = tex_now(s->tex); /* its size may be another by now */
        char use[SEEN_USE_MAX];
        seen_use(use, s, now);
        O2N_ERR("NVN:   depth target lately: texture %u (%ux%u format 0x%x) image 0x%lx+0x%lx, %s",
                s->tex, is.w, is.h, is.format, LU(s->was.img), LU(s->was.bytes), use);
    }
}

/* The write log: each write the replay sends, in order, with its record and
   the GPU range it may touch (for a target its whole image). The lists above
   have one entry a texture, and lose the older writes of a long window; a
   fault report lists these from the first list the GPU had not finished. */
#define WLOG_DUMP_MAX 800u /* lines of it in a report */
#define WLOG_N 4096u       /* entries: a power of two */
enum { /* what wrote; 0 is none of these */
    W_COLOR = 1, W_DEPTH, W_CLEAR, W_COPY, W_BLIT, W_B2T, W_RESOLVE, W_DLSS, W_REPORT, W_BUF
};

static const char *wlog_name(uint32_t kind)
{
    switch (kind) {
    case W_COLOR:
        return "colour target";
    case W_DEPTH:
        return "depth target";
    case W_CLEAR:
        return "texture clear";
    case W_COPY:
        return "texture copy";
    case W_BLIT:
        return "texture blit";
    case W_B2T:
        return "buffer-to-texture copy";
    case W_RESOLVE:
        return "resolve";
    case W_DLSS:
        return "DLSS stand-in";
    case W_REPORT:
        return "report";
    case W_BUF:
        return "buffer write";
    default:
        return "?";
    }
}

/* About three frames of writes. An entry is one cache line, as each clear,
   copy and target adds one. */
typedef struct {
    uint64_t rec, lo, n; /* n 0: the size is not known */
    uint32_t tex, fmt;   /* tex 0: a buffer */
    ViewPart view;
    struct {
        int32_t x, y;
        uint32_t w, h; /* w 0: all of it is written */
    } part;
    uint16_t w, h; /* the texture's size */
    uint8_t kind, queue;
} WlogEntry;
_Static_assert(sizeof(WlogEntry) <= 64, "a cache line");
static struct {
    uint64_t n; /* so far */
    WlogEntry e[WLOG_N];
} g_wlog;

static inline WlogEntry *wlog_at(uint64_t i)
{
    return &g_wlog.e[i & (WLOG_N - 1)];
}

/* A new entry, for a write that the current record of q makes from address lo
   on. */
static WlogEntry *wlog_add(const NvnQueueHost *q, uint32_t kind, uint64_t lo, uint64_t n)
{
    WlogEntry *const e = wlog_at(g_wlog.n++);
    *e = (WlogEntry){.rec = q->records, .lo = lo, .n = n, .kind = (uint8_t)kind,
                     .queue = (uint8_t)(queue_index(q) + 1)};
    return e;
}

/* n bytes at GPU address a are written, 0 for not known. */
static void wlog_buf(const NvnQueueHost *q, uint32_t kind, uint64_t a, uint64_t n)
{
    wlog_add(q, kind, a, n);
}

/* A side of a region: the game may pass anything. */
static inline uint32_t wlog_side(int32_t texels)
{
    return texels > 0 ? (uint32_t)texels : 0;
}

/* A texture is written, all of it or the part. */
static void wlog_tex(const NvnQueueHost *q, uint32_t kind, const RecTarget *to,
                     const NvnCopyRegion *part)
{
    const TexNow now = tex_now(to->tex);
    WlogEntry *const e = wlog_add(q, kind, now.img, now.bytes);
    e->tex = to->tex;
    e->fmt = now.format;
    e->w = (uint16_t)now.w;
    e->h = (uint16_t)now.h;
    e->view = view_part(&to->view);
    if (part) {
        e->part.x = part->x;
        e->part.y = part->y;
        e->part.w = wlog_side(part->width);
        e->part.h = wlog_side(part->height);
    }
}

/* One write in a fault report. True: it is near the fault address addr. */
static bool wlog_line(const WlogEntry *e, uint64_t addr)
{
    char what[96] = "", region[64] = "", rel[64] = "";
    if (e->tex) {
        /* The view: its own format, if it has one, and its place. */
        char view[40];
        const ViewPart *const v = &e->view;
        const int at = v->format ? snprintf(view, sizeof(view), " as 0x%x", v->format) : 0;
        snprintf(view + at, sizeof(view) - (size_t)at, " L%u/%u)", v->level, v->layer);
        snprintf(what, sizeof(what), " texture %u (%ux%u format 0x%x%s", e->tex, e->w, e->h,
                 e->fmt, view);
    }
    if (e->part.w) {
        snprintf(region, sizeof(region), " region %d,%d %ux%u", e->part.x, e->part.y, e->part.w,
                 e->part.h);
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
            wlog_name(e->kind), what, LU(e->lo), LU(e->n), region, rel);
    return inside || behind;
}

/* Lists queue qi's writes from record lo on, as far back as the log goes. */
static void wlog_dump(uint32_t qi, uint64_t lo, uint64_t addr)
{
    const uint64_t end = g_wlog.n, oldest = end > WLOG_N ? end - WLOG_N : 0;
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

/* GPU ranges that the runtime mapped or unmapped. What was at the fault
   address when the work that faulted was sent need not be what is there now;
   and a fault in a range that went is work that ran after it had gone. */
#define GONE_ANY UINT32_MAX
typedef struct {
    uint64_t gpu, size, submits;
    uint32_t slot; /* the pool whose block it is, 0 for an image mapping of the runtime's,
                      GONE_ANY for any other deko3d block */
} RangeNote;

/* What happened to it: O2N_SPACE_* came, and these went. */
enum { WENT_POOL_BLOCK = O2N_SPACE_XDEPTH + 1, WENT_BLOCK, WENT_IMAGES };
typedef struct {
    RangeNote at;
    uint64_t maker; /* the call that made a block */
    uint8_t kind;
} SpaceNote;

/* The last ones that went (a scene change frees some hundred blocks), and the
   last changes either way (enough for a loading phase). Blocks come and go on
   several threads: each claims its entry, and one read while it is written
   only spoils a line. */
#define GONE_KEPT 512u
#define SPACE_KEPT 2048u
#define SPACE_LINES 16u
static struct {
    uint32_t n; /* so far */
    RangeNote e[GONE_KEPT];
} g_gone;
static struct {
    uint32_t n;
    SpaceNote e[SPACE_KEPT];
} g_space;

static uint32_t note_claim(uint32_t *n)
{
    return __atomic_fetch_add(n, 1, __ATOMIC_RELAXED);
}

static void space_add(SpaceNote note)
{
    if (note.at.gpu == DK_GPU_ADDR_INVALID || !note.at.size) {
        return;
    }
    g_space.e[note_claim(&g_space.n) % SPACE_KEPT] = note;
}

/* A GPU range came. */
void o2n_nvn_space_note(uint32_t kind, uint32_t slot, uint64_t gpu, uint64_t size, uint64_t maker)
{
    space_add((SpaceNote){{gpu, size, o2n_nvn_submits_all(), slot}, maker, (uint8_t)kind});
}

/* And one goes; slot as in RangeNote. */
void o2n_nvn_gone_note(uint32_t slot, uint64_t gpu, uint64_t size)
{
    const RangeNote r = {gpu, size, o2n_nvn_submits_all(), slot};
    g_gone.e[note_claim(&g_gone.n) % GONE_KEPT] = r;
    const uint8_t kind = !slot ? WENT_IMAGES : slot == GONE_ANY ? WENT_BLOCK : WENT_POOL_BLOCK;
    space_add((SpaceNote){.at = r, .kind = kind});
}

/* The newest range that went and held addr, NULL if none did. */
static const RangeNote *gone_find(uint64_t addr)
{
    const uint32_t n = g_gone.n;
    for (uint32_t back = 1; back <= n && back <= GONE_KEPT; back++) {
        const RangeNote *const r = &g_gone.e[(n - back) % GONE_KEPT];
        if (addr >= r->gpu && addr - r->gpu < r->size) {
            return r;
        }
    }
    return NULL;
}

/* What a noted range was. */
static void space_what(const SpaceNote *s, char *out, size_t n)
{
    const uint32_t slot = s->at.slot;
    if (s->kind == O2N_SPACE_BLOCK) {
        char maker[48];
        o2n_gate_describe(s->maker, maker, sizeof(maker));
        if (!slot) {
            snprintf(out, n, "a deko3d block made by the runtime itself (in %s)", maker);
        } else {
            snprintf(out, n, "a block of pool %u (made at %s)", slot, maker);
        }
        return;
    }
    /* The others by their kind, with the pool's slot where %u is. */
    static const char *const k_say[] = {
        [O2N_SPACE_XGENERIC] = "pool %u's block-linear image mapping",
        [O2N_SPACE_XDEPTH] = "pool %u's depth image mapping",
        [WENT_POOL_BLOCK] = "a block of pool %u",
        [WENT_BLOCK] = "a deko3d memory block",
        [WENT_IMAGES] = "an image mapping of the runtime's",
    };
    snprintf(out, n, k_say[s->kind <= WENT_IMAGES ? s->kind : WENT_BLOCK], slot);
}

static void space_line(const SpaceNote *s, uint64_t addr, uint64_t submits_now)
{
    const RangeNote *const at = &s->at;
    char place[64], what[96];
    near_text(place, sizeof(place), addr, at->gpu, at->size);
    space_what(s, what, sizeof(what));
    O2N_ERR("NVN:   %s 0x%lx..0x%lx: %s, %s %lu submits before",
            s->kind >= WENT_POOL_BLOCK ? "unmapped" : "mapped", LU(at->gpu),
            LU(at->gpu + at->size), place, what, LU(submits_now - at->submits));
}

/* In a fault report: the noted ranges near addr, nearest first and the newest
   first among equals. */
static void space_log(uint64_t addr)
{
    const uint32_t made = g_space.n, top = made < SPACE_KEPT ? made : SPACE_KEPT;
    Nearest near = {0};
    uint32_t found = 0;
    for (uint32_t back = 1; back <= top; back++) {
        const uint32_t k = (made - back) % SPACE_KEPT;
        const RangeNote *const at = &g_space.e[k].at;
        uint64_t d;
        if (near_range(addr, at->gpu, at->size, &d)) {
            found++;
            nearest_put(&near, SPACE_LINES, d, k);
        }
    }
    const uint64_t now = o2n_nvn_submits_all();
    for (uint32_t i = 0; i < near.n; i++) {
        space_line(&g_space.e[near.e[i].id], addr, now);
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
static Nearest images_near(uint64_t addr)
{
    Nearest near = {0};
    for (uint32_t slot = 1; slot <= NVN_TEX_BLOCKS * NVN_TEX_BLOCK; slot++) {
        if (!nvn_tex_host(slot)) {
            slot += NVN_TEX_BLOCK - 1; /* a block that was never made */
            continue;
        }
        const TexNow now = tex_now(slot);
        uint64_t d;
        if (now.img && now.bytes && near_range(addr, now.img, now.bytes, &d)) {
            nearest_put(&near, IMG_NEAR_MAX, d, slot);
        }
    }
    return near;
}

static void images_near_log(uint64_t addr)
{
    const Nearest near = images_near(addr);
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
void __real_dkMemBlockDestroy(DkMemBlock obj);
void __wrap_dkMemBlockDestroy(DkMemBlock obj)
{
    if (obj) { /* before it goes: it has no address after */
        const DkGpuAddr gpu = dkMemBlockGetGpuAddr(obj);
        const uint32_t size = dkMemBlockGetSize(obj), n = RLX(g_gone.n);
        const bool noted = n && g_gone.e[(n - 1) % GONE_KEPT].gpu == gpu;
        if (!noted && size && gpu != DK_GPU_ADDR_INVALID) {
            o2n_nvn_gone_note(GONE_ANY, gpu, size);
        }
    }
    __real_dkMemBlockDestroy(obj);
}
