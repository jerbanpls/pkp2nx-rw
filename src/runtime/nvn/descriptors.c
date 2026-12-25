/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn.c, which includes it. */

/* --- texture and sampler pools ----------------------------------------------------------------------- */

#define DESC_SIZE 32u
_Static_assert(sizeof(DkImageDescriptor) == DESC_SIZE && sizeof(DkSamplerDescriptor) == DESC_SIZE,
               "descriptors");

/* The descriptor of an id in the game's memory, NULL if it is outside. */
static uint8_t *desc_at(const NvnDescPool *dp, int id)
{
    if (!dp || !dp->pool || id < 0 || id >= dp->n) {
        return NULL;
    }
    uint64_t off = (uint64_t)dp->off + (uint64_t)id * DESC_SIZE;
    return off + DESC_SIZE <= dp->pool->size ? dp->pool->mem + off : NULL;
}

/* To be called when n descriptors from id on were written. */
static void desc_flush(const NvnDescPool *dp, int id, int n)
{
    cache_flush(dp->pool, dp->off + (int64_t)id * DESC_SIZE, (size_t)n * DESC_SIZE);
}

/* A new pool of n descriptors. The first ones belong to NVN's driver and get
   the placeholder. */
static void desc_pool_init(NvnDescPool *dp, const NvnPool *p, int64_t off, int n,
                           const void *placeholder)
{
    ensure_device();
    *dp = (NvnDescPool){.pool = p, .off = off, .n = n, .magic = NVN_DPOOL_MAGIC};
    if (!g_nvn_dummy.ok) {
        return;
    }
    int reserved = n < NVN_RESERVED_DESCRIPTORS ? n : NVN_RESERVED_DESCRIPTORS;
    for (int id = 0; id < reserved; id++) {
        uint8_t *d = desc_at(dp, id);
        if (d) {
            o2n_memcpy(d, placeholder, DESC_SIZE);
        }
    }
    desc_flush(dp, 0, reserved);
}

/* What tex_skip works on: the game's texture pools (it has one or two), and
   the lock for the descriptors in them. That is held where a descriptor and its
   table entry are written, and where tex_skip checks and replaces one: a
   texture registered in between would get the other's descriptor. */
static struct {
    O2nSpin lock;
    NvnDescPool *pool[8]; /* NULL: a free place */
} g_shown_tex;
#define EACH_TEX_POOL(p)                                                                           \
    for (NvnDescPool **p = g_shown_tex.pool; p < (&g_shown_tex.pool)[1]; p++)

/* Puts `to` in a place where `from` is; returns what was there. */
static NvnDescPool *tex_pool_swap(NvnDescPool **place, NvnDescPool *from, NvnDescPool *to)
{
    __atomic_compare_exchange_n(place, &from, to, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
    return from;
}

static bool nvnTexturePoolInitialize(NvnDescPool *tp, const NvnPool *pool, int64_t start,
                                     int count)
{
    FIRST_CALL();
    desc_pool_init(tp, pool, start, count, &g_nvn_dummy.texture);
    EACH_TEX_POOL(place) {
        const NvnDescPool *const was = tex_pool_swap(place, NULL, tp);
        if (!was || was == tp) {
            break;
        }
    }
    return true;
}

/* Also nvnSamplerPoolFinalize: a sampler pool is in no place. */
static void nvnTexturePoolFinalize(NvnDescPool *dp)
{
    EACH_TEX_POOL(place) {
        tex_pool_swap(place, dp, NULL);
    }
    dp->magic = 0; /* for a tex_skip that has read the place already */
}

GETTER(nvnTexturePoolGetMemoryPool, NvnDescPool, const NvnPool *, o->pool)
GETTER(nvnTexturePoolGetMemoryOffset, NvnDescPool, int64_t, o->off)
GETTER(nvnTexturePoolGetSize, NvnDescPool, int, o->n)

/* Which texture and view each id was registered with (nvn_reg_find): pages
   of entries, given to a range of ids at its first registration. */
NvnRegEntry g_nvn_reg_tex[NVN_REG_TEX_PAGES * NVN_REG_PAGE];
NvnRegEntry g_nvn_reg_img[NVN_REG_IMG_PAGES * NVN_REG_PAGE];
uint16_t g_nvn_reg_tex_dir[NVN_REG_IDS / NVN_REG_PAGE];
uint16_t g_nvn_reg_img_dir[NVN_REG_IDS / NVN_REG_PAGE];

/* The two tables: textures, images. */
typedef struct {
    uint16_t *dir;
    NvnRegEntry *entries;
    uint32_t pages, taken;
    const char *what;
} RegTable;
static RegTable g_reg[] = {
    {g_nvn_reg_tex_dir, g_nvn_reg_tex, NVN_REG_TEX_PAGES, 0, "texture"},
    {g_nvn_reg_img_dir, g_nvn_reg_img, NVN_REG_IMG_PAGES, 0, "image"},
};

static NvnRegEntry *reg_in_page(const RegTable *r, uint32_t page, uint32_t id)
{
    return &r->entries[(page - 1) * NVN_REG_PAGE + id % NVN_REG_PAGE];
}

/* Gives the range of ids that *dir stands for a page of the table. Returns its
   number, 0 if all are taken. */
static uint32_t reg_page_take(RegTable *r, uint16_t *dir)
{
    /* The load keeps the count from running on once all are taken. */
    const uint32_t mine = COUNTED(r->taken) < r->pages ? COUNT(r->taken, 1) : 0;
    if (!mine || mine > r->pages) {
        return 0;
    }
    uint16_t was = 0;
    const bool first = __atomic_compare_exchange_n(dir, &was, (uint16_t)mine, false,
                                                   __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
    return first ? mine : was; /* another thread's page; mine stays unused */
}

/* The entry of an id to write to; NULL if the tables do not go that far, or all
   pages are taken. */
static NvnRegEntry *reg_entry(bool image, uint32_t id)
{
    RegTable *const r = &g_reg[image];
    NvnRegEntry *e = NULL;
    if (id / NVN_REG_PAGE < sizeof(g_nvn_reg_tex_dir) / sizeof(g_nvn_reg_tex_dir[0])) {
        uint16_t *const dir = r->dir + id / NVN_REG_PAGE;
        const uint32_t had = __atomic_load_n(dir, __ATOMIC_ACQUIRE);
        const uint32_t page = had ? had : reg_page_take(r, dir);
        if (page) {
            e = reg_in_page(r, page, id);
        } else {
            ONCE("NVN: no room for more %s registrations (%u ranges of %u ids are in use): id %u "
                 "and others outside those ranges have no name in the diagnostics",
                 r->what, r->pages, NVN_REG_PAGE, id);
        }
    }
    return e;
}

/* Whether the layers of such a texture can be chosen by a view. */
static bool layered_target(uint32_t target)
{
    switch (target) {
    case NVN_TARGET_1D_ARRAY:
    case NVN_TARGET_2D_ARRAY:
    case NVN_TARGET_2D_MULTISAMPLE_ARRAY:
    case NVN_TARGET_CUBEMAP_ARRAY:
        return true;
    default:
        return false;
    }
}

/* Layers or levels of a view. */
typedef struct {
    uint32_t from, count;
} Span;

/* s, cut to an image that has `all` of them; if it is outside altogether, the
   image's last one. */
static Span span_inside(Span s, uint32_t all)
{
    if (s.from >= all) {
        return (Span){all - 1, 1};
    }
    const uint32_t most = all - s.from;
    return (Span){s.from, s.count > most ? most : s.count};
}

static bool span_same(Span a, Span b)
{
    return a.from == b.from && a.count == b.count;
}

/* Keeps a view that is about to be registered inside its image: deko3d's
   release build checks nothing there (for targets and copies nvn_dk.c
   view_fits does). A layer offset past the end makes the descriptor start
   behind the image, with a layer count that wraps to thousands; too many
   layers or levels let the shader read on behind it: a page fault of the
   texture unit either way. What the game did not set is the image's own. */
static void view_inside(DkImageView *view, const NvnView *v, uint32_t slot)
{
    const NvnTexHost *const h = nvn_tex_host(slot);
    if (!h || !h->ok) {
        return;
    }
    const Span layers = {view->layerOffset, view->layerCount};
    const Span levels = {view->mipLevelOffset, view->mipLevelCount};
    Span in = layers, mips = levels;
    if ((v->set & NVN_VIEW_LAYERS) && h->layers && layered_target(h->target)) {
        in = span_inside(layers, h->layers);
        view->layerOffset = (uint16_t)in.from;
        view->layerCount = (uint16_t)in.count;
    }
    if ((v->set & NVN_VIEW_LEVELS) && h->levels && levels.from >= h->levels) {
        mips = span_inside(levels, h->levels);
        view->mipLevelOffset = (uint8_t)mips.from;
        view->mipLevelCount = (uint8_t)mips.count;
    }
    if (!span_same(in, layers) || !span_same(mips, levels)) {
        LOG_SOME(16, O2N_ERR,
                 "NVN: texture %u (%ux%u, format 0x%x, target %u, pool %u) has %u layers and %u "
                 "levels, and the game registers a view of layers %u+%u and levels from %u on: "
                 "cut to what the image has, as deko3d checks nothing",
                 slot, h->width, h->height, h->format, h->target, h->pool, h->layers, h->levels,
                 layers.from, layers.count, levels.from);
    }
}

/* Takes the image's first n levels, which hold no data (tex_skip), out of the
   view. If it has no others, it shows the first with data. */
static void view_skip(DkImageView *view, uint32_t n)
{
    const uint32_t from = view->mipLevelOffset, count = view->mipLevelCount;
    if (from >= n) {
        return;
    }
    view->mipLevelOffset = (uint8_t)n;
    if (count) { /* 0: up to the last one, as before */
        view->mipLevelCount = from + count > n ? (uint8_t)(from + count - n) : 1;
    }
}

/* deko3d writes the image's size in the image's own texels, wrong for a view
   whose format has another block size (BC7 blocks written as RGBA32_Uint).
   True: *d was corrected. */
static bool desc_fix_size(const NvnTex *t, uint32_t seen_as, DkImageDescriptor *d)
{
    const O2nNvnFormat *const own = seen_as ? o2n_nvn_format(t->format) : NULL;
    uint32_t words[DESC_SIZE / 4];
    if (!own) {
        return false;
    }
    o2n_memcpy(words, d, sizeof(words));
    if (!o2n_nvn_tic_view_dims(words, own->image, seen_as)) {
        return false;
    }
    o2n_memcpy(d, words, sizeof(words));
    return true;
}

/* How shaders are to see a texture: as the game's view says (NULL: as it is),
   as an image that they write or a texture that they sample, and without the
   first levels. */
typedef struct {
    const NvnView *view;
    bool image;
    uint32_t skip;
} SeenAs;

/* The descriptor for that. *view is what o2n_nvn_view made of t for it, and is
   used up. */
static void desc_make(DkImageDescriptor *d, const NvnTex *t, const SeenAs *as, DkImageView *view)
{
    const NvnTexHost *const h = nvn_tex_host(t->slot);
    if (as->view) {
        view_inside(view, as->view, t->slot);
    }
    if (h && as->skip < h->levels) {
        view_skip(view, as->skip);
    }
    dkImageDescriptorInitialize(d, view, as->image, false);
    if (desc_fix_size(t, (uint32_t)view->format, d)) {
        const bool own = !as->view || !(as->view->set & NVN_VIEW_FORMAT);
        ONCE("NVN: texture %u (format 0x%x) is %s of format 0x%x to the shaders, whose blocks "
             "have another size; the descriptor counts that format's texels",
             t->slot, t->format, as->image ? "an image" : "a texture", own ? 0 : as->view->format);
    }
}

/* The descriptor in the game's memory at `at`, for all that is known of it from
   its table entry e, if it is that of texture t with `was` levels skipped: made
   anew with skip. The table knows ids, not pools: only an equal descriptor is
   t's. The caller has the lock. */
static bool desc_replace(uint8_t *at, const NvnRegEntry *e, const NvnTex *t, uint32_t was,
                         uint32_t skip)
{
    SeenAs as = {.view = &e->view, .skip = was};
    DkImageView view;
    if (!o2n_nvn_view(t->slot, as.view, &view)) {
        return false;
    }
    DkImageDescriptor d;
    desc_make(&d, t, &as, &view);
    if (o2n_memcmp(at, &d, sizeof(d)) || !o2n_nvn_view(t->slot, as.view, &view)) {
        return false;
    }
    as.skip = skip;
    desc_make(&d, t, &as, &view);
    o2n_memcpy(at, &d, sizeof(d));
    return true;
}

static bool reg_is(const NvnRegEntry *e, const NvnTex *t)
{
    return __atomic_load_n(&e->slot, __ATOMIC_ACQUIRE) == t->slot;
}

/* Makes the descriptors anew that pool tp has of t, of `was` levels skipped. */
static void pool_skip(const NvnDescPool *tp, const NvnTex *t, uint32_t was, uint32_t skip)
{
    for (uint32_t id = 0; id < NVN_REG_IDS && (int)id < tp->n; id++) {
        const uint32_t page =
            __atomic_load_n(&g_nvn_reg_tex_dir[id / NVN_REG_PAGE], __ATOMIC_ACQUIRE);
        if (!page) { /* no texture in that range */
            id |= NVN_REG_PAGE - 1;
            continue;
        }
        const NvnRegEntry *const e = reg_in_page(&g_reg[false], page, id);
        uint8_t *const at = desc_at(tp, (int)id);
        if (!at || !reg_is(e, t)) {
            continue; /* most ids: without the lock */
        }
        o2n_spin_lock(&g_shown_tex.lock);
        const bool written = reg_is(e, t) && desc_replace(at, e, t, was, skip);
        o2n_spin_unlock(&g_shown_tex.lock);
        if (written) {
            desc_flush(tp, (int)id, 1);
        }
    }
}

/* The first n levels of t get no data (put_t2t): it is drawn from level n
   on, like a texture loaded with fewer levels. This goes for descriptors
   from now on (NvnTexHost.skip) and for the ones there already. */
static void tex_skip(const NvnTex *t, uint32_t n)
{
    NvnTexHost *const h = nvn_tex_host(t->slot);
    const uint32_t skip = n > t->cut ? n - t->cut : 0; /* the image has none of the cut ones */
    const uint32_t was = h && skip ? __atomic_load_n(&h->skip, __ATOMIC_ACQUIRE) : skip;
    if (skip <= was) {
        return;
    }
    __atomic_store_n(&h->skip, (uint8_t)skip, __ATOMIC_RELEASE);
    LOG_SOME(4, O2N_INFO,
             "NVN: the game fills texture %u (%dx%d format 0x%x, %d levels) by copies of "
             "smaller block-compressed textures; they go to the levels of their size, and "
             "sampling starts at level %u",
             t->slot, t->width, t->height, t->format, t->levels, skip);
    EACH_TEX_POOL(place) {
        const NvnDescPool *const tp = __atomic_load_n(place, __ATOMIC_ACQUIRE);
        if (tp && tp->magic == NVN_DPOOL_MAGIC) {
            pool_skip(tp, t, was, skip);
        }
    }
}

/* The id at `at`, whose table entry is e, shows texture t from now on: *shown,
   which o2n_nvn_view made for as (its skip is found out here). Or none (NULL):
   then it gets the placeholder. True: written; else there is no placeholder,
   and the game's memory stays as it is. */
static bool register_as(uint8_t *at, NvnRegEntry *e, const NvnTex *t, SeenAs *as,
                        DkImageView *shown)
{
    const NvnTexHost *const h = shown ? nvn_tex_host(t->slot) : NULL;
    DkImageDescriptor made; /* never in place: the GPU may be reading there */
    const void *from = g_nvn_dummy.ok ? &g_nvn_dummy.texture : NULL;
    o2n_spin_lock(&g_shown_tex.lock);
    if (shown) {
        as->skip = h && !as->image ? __atomic_load_n(&h->skip, __ATOMIC_ACQUIRE) : 0;
        desc_make(&made, t, as, shown);
        from = &made;
    }
    if (from) {
        o2n_memcpy(at, from, DESC_SIZE);
    }
    if (e) {
        /* The diagnostics read the slot and then the view, without the lock. */
        if (shown) {
            e->view = as->view ? *as->view : (NvnView){0};
        }
        __atomic_store_n(&e->slot, shown ? t->slot : 0, __ATOMIC_RELEASE);
    }
    o2n_spin_unlock(&g_shown_tex.lock);
    return from != NULL;
}

/* Puts texture t, seen as v says, at id of the pool. */
static void register_tex(const NvnDescPool *tp, int id, const NvnTex *t, const NvnView *v,
                         bool image)
{
    uint8_t *const at = desc_at(tp, id);
    const bool made = t && t->magic == NVN_TEX_MAGIC;
    if (!at || !made) {
        ONCE("NVN: a texture is registered at %d, which its pool does not have, or was never "
             "initialized",
             id);
        return;
    }
    NvnRegEntry *const e = reg_entry(image, (uint32_t)id);
    DkImageView view;
    const bool shown = o2n_nvn_view(t->slot, v, &view);
    if (!shown) {
        ONCE("NVN: format 0x%x gave texture %u no image: shaders that sample it see one white "
             "texel",
             t->format, t->slot);
    }
    SeenAs as = {.view = v, .image = image};
    if (register_as(at, e, t, &as, shown ? &view : NULL)) {
        desc_flush(tp, id, 1);
    }
    if (shown && t->has_layout) {
        watch_registered(t->slot);
    }
}

/* An image is a texture that shaders can write. */
static void nvnTexturePoolRegisterImage(const NvnDescPool *pool, int id, const NvnTex *tex,
                                        const NvnView *view)
{
    static bool told;
    FIRST_CALL();
    if (!__atomic_load_n(&told, __ATOMIC_RELAXED)) {
        /* First the note: another thread is not to tell it, too, meanwhile. */
        __atomic_store_n(&told, true, __ATOMIC_RELEASE);
        o2n_nvn_rx_put(RX_FIRST, RX_FIRST);
    }
    register_tex(pool, id, tex, view, true);
}

static void nvnTexturePoolRegisterTexture(const NvnDescPool *pool, int id, const NvnTex *tex,
                                          const NvnView *view)
{
    FIRST_CALL();
    register_tex(pool, id, tex, view, false);
}

static bool nvnSamplerPoolInitialize(NvnDescPool *sp, const NvnPool *pool, int64_t start,
                                     int count)
{
    FIRST_CALL();
    desc_pool_init(sp, pool, start, count, &g_nvn_dummy.sampler);
    return true;
}

static void register_sampler(const NvnDescPool *sp, int id, const NvnSamplerParams *p)
{
    uint8_t *at = desc_at(sp, id);
    if (!at) {
        ONCE("NVN: a sampler is registered at %d, which its pool does not have", id);
        return;
    }
    DkSamplerDescriptor made;
    NvnCall c = {.op = NC_SAMPLER_DESC, .p = {p}, .out = {&made}};
    if (!rpc(&c)) {
        o2n_memcpy(at, &made, sizeof(made));
        desc_flush(sp, id, 1);
    }
}

/* The same for a sampler and for a builder no sampler was made of. */
static void nvnSamplerPoolRegisterSamplerBuilder(const NvnDescPool *pool, int id,
                                                 const NvnSamplerBuilder *from)
{
    FIRST_CALL();
    register_sampler(pool, id, &from->p);
}

static void nvnSamplerPoolRegisterSampler(const NvnDescPool *pool, int id, const NvnSampler *from)
{
    FIRST_CALL();
    register_sampler(pool, id, &from->p);
}

/* --- samplers ------------------------------------------------------------------------------------------- */

SETTER(nvnSamplerBuilderSetDevice, NvnSamplerBuilder, void *, dev)
SETTER(nvnSamplerBuilderSetLodBias, NvnSamplerBuilder, float, p.lod_bias)
SETTER(nvnSamplerBuilderSetMaxAnisotropy, NvnSamplerBuilder, float, p.aniso)

static void nvnSamplerBuilderSetReductionFilter(NvnSamplerBuilder *b, int r)
{
    b->p.reduction = (uint8_t)r;
}

static void nvnSamplerBuilderSetMinMagFilter(NvnSamplerBuilder *b, int min, int mag)
{
    b->p.min_filter = (uint8_t)min;
    b->p.mag_filter = (uint8_t)mag;
}

static void nvnSamplerBuilderSetWrapMode(NvnSamplerBuilder *b, int s, int t, int r)
{
    NvnSamplerParams *p = &b->p;
    p->wrap_r = (uint8_t)r;
    p->wrap_t = (uint8_t)t;
    p->wrap_s = (uint8_t)s;
}

static void nvnSamplerBuilderSetLodClamp(NvnSamplerBuilder *b, float min, float max)
{
    b->p.lod_min = min;
    b->p.lod_max = max;
}

static void nvnSamplerBuilderSetCompare(NvnSamplerBuilder *b, int mode, int func)
{
    b->p.compare_mode = (uint8_t)mode;
    b->p.compare_func = (uint8_t)func;
}

static void nvnSamplerBuilderSetBorderColor(NvnSamplerBuilder *b, const float *c)
{
    o2n_memcpy(b->p.border, c, sizeof(b->p.border));
}

static bool nvnSamplerInitialize(NvnSampler *s, const NvnSamplerBuilder *from)
{
    FIRST_CALL();
    *s = (NvnSampler){.magic = NVN_SAMPLER_MAGIC, .p = from->p};
    return true;
}

/* For objects of which nothing is kept here: a sampler, an event. They start
   with their type mark. */
static void unmark(uint32_t *object)
{
    *object = 0;
}
