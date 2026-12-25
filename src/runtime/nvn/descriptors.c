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

/* The game's texture pools (it has one or two), which tex_skip looks
   through. */
#define TEX_POOLS 8u
static NvnDescPool *g_tex_pools[TEX_POOLS];

static bool nvnTexturePoolInitialize(NvnDescPool *tp, const NvnPool *p, int64_t off, int n)
{
    FIRST("nvnTexturePoolInitialize");
    desc_pool_init(tp, p, off, n, &g_nvn_dummy.texture);
    for (uint32_t i = 0; i < TEX_POOLS; i++) {
        NvnDescPool *was = NULL;
        if (__atomic_compare_exchange_n(&g_tex_pools[i], &was, tp, false, __ATOMIC_ACQ_REL,
                                        __ATOMIC_ACQUIRE) ||
            was == tp) {
            break;
        }
    }
    return true;
}

static void nvnTexturePoolFinalize(NvnDescPool *tp)
{
    for (uint32_t i = 0; i < TEX_POOLS; i++) {
        NvnDescPool *was = tp;
        __atomic_compare_exchange_n(&g_tex_pools[i], &was, NULL, false, __ATOMIC_ACQ_REL,
                                    __ATOMIC_ACQUIRE);
    }
    tp->magic = 0;
}

GETTER(nvnTexturePoolGetMemoryPool, NvnDescPool, const NvnPool *, o->pool)
GETTER(nvnTexturePoolGetMemoryOffset, NvnDescPool, int64_t, o->off)
GETTER(nvnTexturePoolGetSize, NvnDescPool, int, o->n)

/* Which texture and view each id was registered with (nvn_reg_find): pages
   of entries, given to a range of ids at its first registration. */
uint16_t g_nvn_reg_img_dir[NVN_REG_IDS >> NVN_REG_PAGE_BITS]; /* range -> page, 0: none */
NvnRegEntry g_nvn_reg_img[NVN_REG_IMG_PAGES * NVN_REG_PAGE];
uint16_t g_nvn_reg_tex_dir[NVN_REG_IDS >> NVN_REG_PAGE_BITS];
NvnRegEntry g_nvn_reg_tex[NVN_REG_TEX_PAGES * NVN_REG_PAGE];

static NvnRegEntry *reg_in_page(bool image, uint32_t page, uint32_t id)
{
    NvnRegEntry *all = image ? g_nvn_reg_img : g_nvn_reg_tex;
    return &all[(page - 1) * NVN_REG_PAGE + id % NVN_REG_PAGE];
}

/* Gives the range of ids that *dir stands for a page of the table. Returns its
   number, 0 if all are taken. */
static uint32_t reg_page_take(bool image, uint16_t *dir)
{
    static uint32_t taken[2]; /* pages: textures, images */
    const uint32_t pages = image ? NVN_REG_IMG_PAGES : NVN_REG_TEX_PAGES;
    /* The load keeps the count from running on once all are taken. */
    const uint32_t mine = COUNTED(taken[image]) < pages ? COUNT(taken[image], 1) : 0;
    if (!mine || mine > pages) {
        return 0;
    }
    uint16_t was = 0;
    const bool first = __atomic_compare_exchange_n(dir, &was, (uint16_t)mine, false,
                                                   __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
    return first ? mine : was; /* another thread's page; mine stays unused */
}

/* The entry of an id to write to; NULL if all pages are taken. */
static NvnRegEntry *reg_entry(bool image, uint32_t id)
{
    if (id >= NVN_REG_IDS) {
        return NULL;
    }
    uint16_t *const dir = (image ? g_nvn_reg_img_dir : g_nvn_reg_tex_dir) + id / NVN_REG_PAGE;
    uint32_t page = __atomic_load_n(dir, __ATOMIC_ACQUIRE);
    page = page ? page : reg_page_take(image, dir);
    if (!page) {
        ONCE("NVN: no room for more %s registrations (%u ranges of %u ids are in use): id %u and "
             "others outside those ranges have no name in the diagnostics",
             image ? "image" : "texture", image ? NVN_REG_IMG_PAGES : NVN_REG_TEX_PAGES,
             NVN_REG_PAGE, id);
        return NULL;
    }
    return reg_in_page(image, page, id);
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

/* Keeps a view that is about to be registered inside its image: deko3d's
   release build checks nothing there (for targets and copies nvn_dk.c
   view_fits does). A layer offset past the end makes the descriptor start
   behind the image, with a layer count that wraps to thousands; too many
   layers or levels let the shader read on behind it: a page fault of the
   texture unit either way. */
static void view_keep_inside(uint32_t slot, const NvnView *v, DkImageView *view)
{
    const NvnTexHost *h = v ? nvn_tex_host(slot) : NULL;
    if (!h || !h->ok) {
        return; /* without a game view it is the image's own */
    }
    const uint32_t layer = view->layerOffset, layers = view->layerCount;
    const uint32_t level = view->mipLevelOffset;
    bool cut = false;
    if ((v->set & NVN_VIEW_LAYERS) && h->layers && layered_target(h->target)) {
        if (layer >= h->layers) { /* all outside: the last one instead */
            view->layerOffset = (uint16_t)(h->layers - 1);
            view->layerCount = 1;
            cut = true;
        } else if (layers > h->layers - layer) {
            view->layerCount = (uint16_t)(h->layers - layer);
            cut = true;
        }
    }
    if ((v->set & NVN_VIEW_LEVELS) && h->levels && level >= h->levels) {
        view->mipLevelOffset = (uint8_t)(h->levels - 1);
        view->mipLevelCount = 1;
        cut = true;
    }
    if (cut) {
        LOG_SOME(16, O2N_ERR,
                 "NVN: texture %u (%ux%u, format 0x%x, target %u, pool %u) has %u layers and %u "
                 "levels, and the game registers a view of layers %u+%u and levels from %u on: "
                 "cut to what the image has, as deko3d checks nothing",
                 slot, h->width, h->height, h->format, h->target, h->pool, h->layers, h->levels,
                 layer, layers, level);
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

/* The descriptor for `view`, which o2n_nvn_view made of t and v, without the
   first skip levels. */
static void desc_make(const NvnTex *t, const NvnView *v, DkImageView *view, bool image,
                      uint32_t skip, DkImageDescriptor *d)
{
    const NvnTexHost *const h = nvn_tex_host(t->slot);
    view_keep_inside(t->slot, v, view);
    if (h && skip < h->levels) {
        view_skip(view, skip);
    }
    dkImageDescriptorInitialize(d, view, image, false);
    if (desc_fix_size(t, (uint32_t)view->format, d)) {
        ONCE("NVN: texture %u (format 0x%x) is %s of format 0x%x to the shaders, whose blocks "
             "have another size; the descriptor counts that format's texels",
             t->slot, t->format, image ? "an image" : "a texture",
             v && (v->set & NVN_VIEW_FORMAT) ? v->format : 0);
    }
}

/* Held where a descriptor and its table entry are written, and where
   tex_skip checks and replaces one: a texture registered in between would
   get the other's descriptor. */
static O2nSpin g_desc_lock = O2N_SPIN_INIT;

/* The descriptor in the game's memory at `at`, for all that is known of it from
   its table entry e, if it is that of texture t with `was` levels skipped: made
   anew with skip. The table knows ids, not pools: only an equal descriptor is
   t's. The caller has g_desc_lock. */
static bool desc_replace(uint8_t *at, const NvnRegEntry *e, const NvnTex *t, uint32_t was,
                         uint32_t skip)
{
    DkImageView view;
    DkImageDescriptor d;
    if (!o2n_nvn_view(t->slot, &e->view, &view)) {
        return false;
    }
    desc_make(t, &e->view, &view, false, was, &d);
    if (o2n_memcmp(at, &d, sizeof(d)) || !o2n_nvn_view(t->slot, &e->view, &view)) {
        return false;
    }
    desc_make(t, &e->view, &view, false, skip, &d);
    o2n_memcpy(at, &d, sizeof(d));
    return true;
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
        const NvnRegEntry *const e = reg_in_page(false, page, id);
        uint8_t *const at = desc_at(tp, (int)id);
        if (!at || __atomic_load_n(&e->slot, __ATOMIC_ACQUIRE) != t->slot) {
            continue;
        }
        o2n_spin_lock(&g_desc_lock);
        const bool written = __atomic_load_n(&e->slot, __ATOMIC_ACQUIRE) == t->slot &&
                             desc_replace(at, e, t, was, skip);
        o2n_spin_unlock(&g_desc_lock);
        if (written) {
            desc_flush(tp, (int)id, 1);
        }
    }
}

/* The first n levels of t get no data (t2t_put): it is drawn from level n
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
    for (NvnDescPool **p = g_tex_pools; p < g_tex_pools + TEX_POOLS; p++) {
        const NvnDescPool *const tp = __atomic_load_n(p, __ATOMIC_ACQUIRE);
        if (tp && tp->magic == NVN_DPOOL_MAGIC) {
            pool_skip(tp, t, was, skip);
        }
    }
}

/* The id at `at`, whose table entry is e, has no texture from now on: it gets
   the placeholder. True: written; else there is none, and the game's memory
   stays as it is. */
static bool register_none(uint8_t *at, NvnRegEntry *e)
{
    const bool written = g_nvn_dummy.ok;
    o2n_spin_lock(&g_desc_lock);
    if (written) {
        o2n_memcpy(at, &g_nvn_dummy.texture, DESC_SIZE);
    }
    if (e) {
        __atomic_store_n(&e->slot, 0, __ATOMIC_RELEASE);
    }
    o2n_spin_unlock(&g_desc_lock);
    return written;
}

/* The same id gets t as v shows it, which is *view so far. */
static void register_view(uint8_t *at, NvnRegEntry *e, const NvnTex *t, const NvnView *v,
                          DkImageView *view, bool image)
{
    const NvnTexHost *const h = nvn_tex_host(t->slot);
    DkImageDescriptor d;
    o2n_spin_lock(&g_desc_lock);
    const uint32_t skip = h && !image ? __atomic_load_n(&h->skip, __ATOMIC_ACQUIRE) : 0;
    desc_make(t, v, view, image, skip, &d);
    o2n_memcpy(at, &d, sizeof(d));
    if (e) {
        e->view = v ? *v : (NvnView){0};
        __atomic_store_n(&e->slot, t->slot, __ATOMIC_RELEASE);
    }
    o2n_spin_unlock(&g_desc_lock);
}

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
    if (shown) {
        register_view(at, e, t, v, &view, image);
    } else {
        ONCE("NVN: format 0x%x gave texture %u no image: shaders that sample it see one white "
             "texel",
             t->format, t->slot);
    }
    if (shown || register_none(at, e)) {
        desc_flush(tp, id, 1);
    }
    if (shown && t->has_layout) {
        watch_registered(t->slot);
    }
}

/* 1 once the game registered an image (one a shader can write). */
volatile uint32_t g_nvn_first_image;

static void nvnTexturePoolRegisterImage(const NvnDescPool *pool, int id, const NvnTex *tex,
                                        const NvnView *view)
{
    FIRST("nvnTexturePoolRegisterImage");
    if (g_nvn_first_image == 0) {
        __atomic_store_n(&g_nvn_first_image, 1, __ATOMIC_RELEASE);
        o2n_nvn_rx_put(RX_FIRST, RX_FIRST);
    }
    register_tex(pool, id, tex, view, true);
}

static void nvnTexturePoolRegisterTexture(const NvnDescPool *pool, int id, const NvnTex *tex,
                                          const NvnView *view)
{
    FIRST("nvnTexturePoolRegisterTexture");
    register_tex(pool, id, tex, view, false);
}

static bool nvnSamplerPoolInitialize(NvnDescPool *sp, const NvnPool *pool, int64_t start,
                                     int count)
{
    FIRST("nvnSamplerPoolInitialize");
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
    DkSamplerDescriptor d;
    NvnCall c = {.op = NC_SAMPLER_DESC, .p = {p}, .out = {&d}};
    if (!rpc(&c)) {
        o2n_memcpy(at, &d, sizeof(d));
        desc_flush(sp, id, 1);
    }
}

/* The same for a sampler and for a builder no sampler was made of. */
static void nvnSamplerPoolRegisterSamplerBuilder(const NvnDescPool *pool, int id,
                                                 const NvnSamplerBuilder *from)
{
    FIRST("nvnSamplerPoolRegisterSamplerBuilder");
    register_sampler(pool, id, &from->p);
}

static void nvnSamplerPoolRegisterSampler(const NvnDescPool *pool, int id, const NvnSampler *from)
{
    FIRST("nvnSamplerPoolRegisterSampler");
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

static bool nvnSamplerInitialize(NvnSampler *s, const NvnSamplerBuilder *b)
{
    FIRST("nvnSamplerInitialize");
    *s = (NvnSampler){.magic = NVN_SAMPLER_MAGIC, .p = b->p};
    return true;
}

static void nvnSamplerFinalize(NvnSampler *s)
{
    s->magic = 0;
}
