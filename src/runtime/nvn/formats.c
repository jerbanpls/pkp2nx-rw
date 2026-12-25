/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn.c, which includes it. */

/* --- formats, layouts and views (nvn_dk.c uses these too) ------------------- */

/* The block of an NVN format in pixels, width << 4 | height: 4x4 for
   BC1..BC7, 1x1 for formats that are not compressed. */
static uint32_t format_block(uint32_t format)
{
    /* ASTC block sizes in NVN's order: 14 linear formats, then 14 sRGB. */
    static const uint8_t astc[14] = {0x44, 0x54, 0x55, 0x65, 0x66, 0x85, 0x86,
                                     0x88, 0xA5, 0xA6, 0xA8, 0xAA, 0xCA, 0xCC};
    if (format - 0x41u <= 0x50u - 0x41u) {
        return 0x44;
    }
    uint32_t a = format - 0x79u;
    return a < 28 ? astc[a < 14 ? a : a - 14] : 0x11;
}

void o2n_nvn_block_size(uint32_t format, uint32_t *bw, uint32_t *bh)
{
    uint32_t block = format_block(format);
    *bw = block >> 4;
    *bh = block & 0xF;
}

/* How many rows of blocks cover h pixels. */
static uint32_t block_rows(uint32_t format, uint32_t h)
{
    uint32_t bh = format_block(format) & 0xF;
    return (h + bh - 1) / bh;
}

static uint32_t at_least_one(int32_t v)
{
    return v > 0 ? (uint32_t)v : 1;
}

/* log2 of the block height, in GOBs, that NVN gives a texture tiled in 2D.
   Asset data and data the game tiles itself on the CPU is laid out with it,
   so deko3d has to be told the same one: left alone, deko3d rounds up and is
   one step higher at 6-10, 17-21, 38-42 and 81-85 block rows. NVN's rule: a
   packaged layout states it (low nibble of byte 0), any other texture gets
   the largest power of two up to 16 that fits in block rows * 1.5 / 8. Known
   from the first NVN; NVN2 is taken to do the same. MINIMAL_LAYOUT can still
   lower it to one GOB (layout_make). */
static uint32_t nvn_tile_h(const NvnTex *t)
{
    if (t->has_layout) {
        uint32_t stated = t->layout[0] & 0xF;
        return stated > DkTileSize_ThirtyTwoGobs ? DkTileSize_SixteenGobs : stated;
    }
    uint32_t sample_rows = t->samples >= 4 ? 2 : 1;
    uint32_t gobs = block_rows(t->format, at_least_one(t->height) * sample_rows) * 3 / 16;
    uint32_t log2 = 0;
    while (log2 < DkTileSize_SixteenGobs && gobs >= (2u << log2)) {
        log2++;
    }
    return log2;
}

/* The usage flags for an image of this format. NVN does not say what a
   texture is for: a game may draw into any, and the 2D engine copies window
   textures at each present. So the image gets every use its format has;
   which ones a format lacks is in deko3d's maxwell/format_traits.inc. */
static uint32_t format_usage(uint32_t dk, uint32_t target)
{
    bool rgb32 = dk >= DkImageFormat_RGB32_Float && dk <= DkImageFormat_RGB32_Sint;
    bool packed16 = dk >= DkImageFormat_RGBA4_Unorm && dk <= DkImageFormat_RGB565_Unorm;
    uint32_t usage = 0;
    if (!rgb32 && !packed16 && dk != DkImageFormat_E5BGR9_Float &&
        dk != DkImageFormat_A5BGR5_Unorm) {
        usage = DkImageFlags_UsageRender;
    }
    if (!rgb32 && target != NVN_TARGET_3D) {
        usage |= DkImageFlags_Usage2DEngine; /* deko3d has no 2D engine use of 3D images */
    }
    return usage;
}

/* How the texels of a texture lie in its storage. */
typedef enum {
    LIE_UNKNOWN, /* deko3d has no layout for it */
    LIE_ROW,     /* texels in a row at the storage offset */
    LIE_PITCH,   /* rows, the game's stride apart */
    LIE_BLOCKS,  /* blocks of GOBs */
    LIE_SLICES   /* the same as 2D slices, whose block height is known */
} TexLie;

static bool compressed_image(uint32_t image)
{
    /* One range of deko3d's list. */
    return image - DkImageFormat_RGB_BC1 <= DkImageFormat_RGBA_ASTC_12x12_sRGB - DkImageFormat_RGB_BC1;
}

static TexLie tex_lie(const NvnTex *t, uint32_t image)
{
    enum {
        SLICED = 1u << NVN_TARGET_2D | 1u << NVN_TARGET_2D_ARRAY |
                 1u << NVN_TARGET_2D_MULTISAMPLE | 1u << NVN_TARGET_2D_MULTISAMPLE_ARRAY |
                 1u << NVN_TARGET_RECTANGLE | 1u << NVN_TARGET_CUBEMAP |
                 1u << NVN_TARGET_CUBEMAP_ARRAY
    };
    if (!image || t->target > NVN_TARGET_BUFFER) {
        return LIE_UNKNOWN;
    }
    if (t->target == NVN_TARGET_BUFFER) { /* whatever its flags say */
        return LIE_ROW;
    }
    if (t->flags & (NVN_TEX_LINEAR | NVN_TEX_LINEAR_RENDER_TARGET)) {
        return LIE_PITCH;
    }
    return SLICED >> t->target & 1 ? LIE_SLICES : LIE_BLOCKS;
}

/* What the image may be used for, as deko3d's flags. */
static uint32_t tex_usage(const NvnTex *t, uint32_t image, TexLie lie)
{
    const bool row = lie == LIE_ROW, plain = !compressed_image(image);
    uint32_t usage = plain && !row ? format_usage(image, t->target) : 0;
    /* Games ask for IMAGE on nearly everything, compressed textures (which
       cannot be stored to) included. deko3d reads the flag in its debug
       checks only. */
    if (plain && (t->flags & NVN_TEX_IMAGE)) {
        usage |= DkImageFlags_UsageLoadStore;
    }
    if (!row && (t->flags & NVN_TEX_DISPLAY)) {
        usage |= DkImageFlags_UsagePresent;
    }
    return usage;
}

/* The size of the block in GOBs, for a texture in blocks: true if deko3d is
   told one, else it chooses. */
static bool tex_tile(const NvnTex *t, TexLie lie, DkTileSize *tile)
{
    const uint32_t stated = t->has_layout ? t->layout[0] : 0;
    const uint32_t pad = t->has_layout ? t->layout[1] & 0xF : 0;
    const bool volume = t->has_layout && t->target == NVN_TARGET_3D;
    if (volume) {
        /* For a 3D image deko3d takes the custom size as the block's depth
           and always uses a height of one GOB. */
        const uint32_t deep = stated >> 4, high = stated & 0xF;
        *tile = deep > DkTileSize_ThirtyTwoGobs ? DkTileSize_SixteenGobs : (DkTileSize)deep;
        if (high) {
            ONCE("NVN: a packaged 3D texture is laid out in blocks %u GOBs high; in deko3d "
                 "the blocks of a 3D image are one GOB high",
                 1u << high);
        }
    } else if (lie == LIE_SLICES) {
        *tile = (DkTileSize)nvn_tile_h(t);
    }
    if (pad) {
        ONCE("NVN: the width of a packaged texture is padded to %u GOBs (sparse tiles), "
             "which a deko3d layout leaves out",
             1u << pad);
    }
    return volume || lie == LIE_SLICES;
}

static DkMsMode tex_ms_mode(const NvnTex *t)
{
    int32_t mode = DkMsMode_1x; /* each step is twice the samples */
    while (mode < DkMsMode_8x && t->samples >= 2 << mode) {
        mode++;
    }
    return (DkMsMode)mode;
}

/* The whole texture, as deko3d is asked for it. False: it cannot be made. */
static bool maker_fill(const NvnTex *t, uint32_t image, TexLie lie, DkImageLayoutMaker *m)
{
    dkImageLayoutMakerDefaults(m, g_nvn.dev);
    m->format = (DkImageFormat)image;
    m->flags = tex_usage(t, image, lie);
    m->dimensions[0] = at_least_one(t->width);
    if (lie == LIE_ROW) { /* no levels or samples; dk_image.cpp aligns it to one texel */
        m->type = DkImageType_Buffer;
        m->msMode = DkMsMode_1x;
        m->dimensions[1] = m->dimensions[2] = m->mipLevels = 1;
        return !compressed_image(image); /* there is no row of texels in blocks */
    }
    bool uneven;
    m->type = (DkImageType)(t->target + 1);
    m->msMode = tex_ms_mode(t);
    m->mipLevels = at_least_one(t->levels);
    m->dimensions[1] = at_least_one(t->height);
    m->dimensions[2] = o2n_nvn_dk_depth(t->target, t->depth, &uneven);
    if (uneven) {
        ONCE("NVN: a cube map array of depth %d, not a multiple of the 6 faces of a cube: deko3d "
             "gets the %u whole cubes",
             t->depth, m->dimensions[2]);
    }
    if (lie == LIE_PITCH) {
        m->flags |= DkImageFlags_PitchLinear;
        m->pitchStride = t->stride;
        return t->stride != 0;
    }
    if (tex_tile(t, lie, &m->tileSize)) {
        m->flags |= DkImageFlags_CustomTileSize;
    }
    return true;
}

/* Turns the maker of a whole 2D chain into that of its levels from cut on.
   deko3d sizes each level from the level's own size and the chain's block
   height (dk_image.cpp calcLevelOffset), so a chain that starts at level cut
   with the block height that level has in the full chain lies exactly as those
   levels do there. tex_cut checks that the sizes add up. */
static void maker_cut(const NvnTex *t, uint32_t cut, DkImageLayoutMaker *m)
{
    m->mipLevels -= cut;
    m->dimensions[0] = at_least_one((int32_t)(m->dimensions[0] >> cut));
    m->dimensions[1] = at_least_one((int32_t)(m->dimensions[1] >> cut));
    /* An image's first level gets its block height as set, only later levels
       shrink it (deko3d adjustTileSize halves it while half of it still covers
       the level's rows). So shrink it here, as the full chain would have by
       this level. */
    const uint32_t rows = block_rows(t->format, m->dimensions[1]);
    while (m->tileSize && (4u << m->tileSize) >= rows) {
        m->tileSize = (DkTileSize)(m->tileSize - 1);
    }
}

/* MINIMAL_LAYOUT keeps the taller blocks of the layout *out only where they
   cost no memory over blocks of one GOB. */
static void layout_minimal(DkImageLayoutMaker *m, DkImageLayout *out)
{
    DkImageLayout low;
    m->tileSize = DkTileSize_OneGob;
    dkImageLayoutInitialize(&low, m);
    if (dkImageLayoutGetSize(&low) != dkImageLayoutGetSize(out)) {
        *out = low;
    }
}

/* The deko3d layout of t from level cut on; 0 is the whole chain. */
static bool layout_make(const NvnTex *t, uint32_t cut, DkImageLayout *out)
{
    const O2nNvnFormat *const known = o2n_nvn_format(t->format);
    const uint32_t image = known ? known->image : 0;
    const TexLie lie = tex_lie(t, image);
    DkImageLayoutMaker m;
    /* The maker reads the deko3d device. */
    if (lie == LIE_UNKNOWN || !__atomic_load_n(&g_nvn.device_up, __ATOMIC_ACQUIRE) ||
        !maker_fill(t, image, lie, &m)) {
        return false;
    }
    if (cut && lie != LIE_ROW) { /* a row has one level */
        if (t->target != NVN_TARGET_2D || lie != LIE_SLICES || cut >= m.mipLevels) {
            return false;
        }
        maker_cut(t, cut, &m);
    }
    dkImageLayoutInitialize(out, &m);
    if (!cut && lie == LIE_SLICES && (t->flags & NVN_TEX_MINIMAL_LAYOUT) && !t->has_layout &&
        m.tileSize != DkTileSize_OneGob) {
        layout_minimal(&m, out);
    }
    return true;
}

bool o2n_nvn_layout(const NvnTex *t, DkImageLayout *out)
{
    return layout_make(t, 0, out);
}

bool o2n_nvn_layout_cut(const NvnTex *t, DkImageLayout *out)
{
    return layout_make(t, t->cut, out);
}

static void view_swizzle(DkImageView *out, const uint8_t *channel)
{
    for (uint32_t i = 0; i < 4; i++) {
        out->swizzle[i] = (DkImageSwizzle)channel[i];
    }
}

/* The levels a view sets. The image starts at the texture's level cut
   (texture_size): the range moves down by that, and at least one level of it
   stays. A count of 0 (all the rest) stays 0. */
static void view_levels(DkImageView *out, const NvnView *v, uint32_t cut)
{
    const uint32_t from = v->base_level, to = from + v->nlevels;
    const uint32_t first = from > cut ? from - cut : 0;
    const uint32_t left = to > cut + first ? to - cut - first : 1;
    out->mipLevelOffset = (uint8_t)first;
    out->mipLevelCount = v->nlevels ? (uint8_t)left : 0;
}

/* What the game's view v sets, over what the view *out of texture h has. */
static void view_over(const NvnTexHost *h, const NvnView *v, DkImageView *out)
{
    if (v->set & NVN_VIEW_DSMODE) {
        out->dsSource = v->dsmode ? DkDsSource_Stencil : DkDsSource_Depth;
    }
    if (v->set & NVN_VIEW_SWIZZLE) {
        view_swizzle(out, v->swizzle);
    }
    /* Texels in a row cannot be seen as a tiled image, nor the reverse. */
    if ((v->set & NVN_VIEW_TARGET) && !h->buffer && v->target < NVN_TARGET_BUFFER) {
        out->type = (DkImageType)(v->target + 1);
    }
    if (v->set & NVN_VIEW_LAYERS) {
        out->layerCount = v->nlayers;
        out->layerOffset = v->min_layer;
    }
    if (v->set & NVN_VIEW_LEVELS) {
        view_levels(out, v, h->cut);
    }
    const O2nNvnFormat *const seen_as =
        v->set & NVN_VIEW_FORMAT ? o2n_nvn_format(v->format) : NULL;
    if (seen_as && seen_as->image) { /* else the texture's own format stays */
        out->format = (DkImageFormat)seen_as->image;
    }
}

/* The deko3d view of texture slot tex: what the texture itself was made
   with, then what the game's view v (may be NULL) sets over it. */
bool o2n_nvn_view(uint32_t tex, const NvnView *v, DkImageView *out)
{
    const NvnTexHost *const h = nvn_tex_host(tex);
    if (!h || !h->ok) {
        return false;
    }
    dkImageViewDefaults(out, &h->img);
    if (h->has_swizzle) {
        view_swizzle(out, h->swizzle);
    }
    if (h->dsmode) {
        out->dsSource = DkDsSource_Stencil;
    }
    if (v) {
        view_over(h, v, out);
    }
    return true;
}
