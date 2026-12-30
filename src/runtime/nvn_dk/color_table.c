/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- the color table (o2n/colortable.h) -----------------------------------------
 *
 * What a pass that knows a second color table gets instead of the game's
 * bindings: our table, and a copy of its uniform buffer with a weight of 1.
 * Nothing of the game's is changed but one texture descriptor among those that
 * belong to NVN's driver, which no handle of the game's names. */
#define COLOR_DESCRIPTOR (NVN_RESERVED_DESCRIPTORS - 1u)
#define COLOR_UNIFORMS 0x400u /* the most the copy holds */

static struct {
    O2nSpin lock;
    uint32_t wanted; /* one more with each call of o2n_color_table_set */
    bool on;
    O2nColorTable table;
} g_color_set;

/* The service thread's. */
static struct {
    DkMemBlock mem; /* the image, the uniforms' copy, then the texels for the image */
    DkImage image;
    DkImageDescriptor desc;
    uint32_t uniforms, texels; /* where in mem */
    bool failed;
    O2nColorTable table;
    uint32_t known; /* g_color_set.wanted as of `table`, */
    uint32_t built; /* and as of the image */
} g_color;

void o2n_color_table_set(const O2nColorTable *table)
{
    o2n_spin_lock(&g_color_set.lock);
    if (table) {
        g_color_set.table = *table;
    }
    __atomic_store_n(&g_color_set.on, table != NULL, __ATOMIC_RELAXED);
    g_color_set.wanted++;
    o2n_spin_unlock(&g_color_set.lock);
}

static SELDOM bool color_make(void)
{
    DkImageLayoutMaker lm;
    dkImageLayoutMakerDefaults(&lm, g_nvn.dev);
    lm.type = DkImageType_3D;
    lm.format = DkImageFormat_RGBA8_Unorm_sRGB;
    lm.dimensions[0] = lm.dimensions[1] = lm.dimensions[2] = O2N_COLOR_TABLE_SIDE;
    DkImageLayout layout;
    dkImageLayoutInitialize(&layout, &lm);
    g_color.uniforms = O2N_ALIGN_UP((uint32_t)dkImageLayoutGetSize(&layout), 0x100u);
    g_color.texels = g_color.uniforms + COLOR_UNIFORMS;
    const uint32_t size = g_color.texels + O2N_COLOR_TABLE_TEXELS * 4u;
    g_color.mem = queue_mem(O2N_ALIGN_UP(size, (uint32_t)DK_MEMBLOCK_ALIGNMENT),
                            MEM_COMMON | DkMemBlockFlags_Image);
    if (!g_color.mem) {
        O2N_ERR("NVN: no memory for the color table: the game's own colors stay");
        return false;
    }
    dkImageInitialize(&g_color.image, &layout, g_color.mem, 0);
    DkImageView view;
    dkImageViewDefaults(&view, &g_color.image);
    dkImageDescriptorInitialize(&g_color.desc, &view, false, false);
    return true;
}

static void color_drop(void)
{
    block_free(&g_color.mem);
    g_color.built = 0;
    g_color.failed = false;
}

static SELDOM void color_learn(void)
{
    o2n_spin_lock(&g_color_set.lock);
    g_color.table = g_color_set.table;
    g_color.known = g_color_set.wanted;
    o2n_spin_unlock(&g_color_set.lock);
}

/* The table goes into the image. */
static SELDOM void color_update(DkCmdBuf cb)
{
    o2n_color_table_fill((uint32_t *)((uint8_t *)dkMemBlockGetCpuAddr(g_color.mem) + g_color.texels),
                         g_color.table.matrix);
    DkImageView view;
    dkImageViewDefaults(&view, &g_color.image);
    /* A picture before may still read the image, and the L2 have the last texels. */
    dkCmdBufBarrier(cb, DkBarrier_Full, DkInvalidateFlags_L2Cache);
    const uint32_t slice = O2N_COLOR_TABLE_SIDE * O2N_COLOR_TABLE_SIDE * 4u;
    DkImageRect at = {0, 0, 0, O2N_COLOR_TABLE_SIDE, O2N_COLOR_TABLE_SIDE, 1};
    for (; at.z < O2N_COLOR_TABLE_SIDE; at.z++) {
        const DkCopyBuf from = {.addr = dkMemBlockGetGpuAddr(g_color.mem) + g_color.texels +
                                        at.z * slice};
        dkCmdBufCopyBufferToImage(cb, &from, &view, &at, 0);
    }
    dkCmdBufBarrier(cb, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
    g_color.built = g_color.known;
    /* As often as the player changes it. */
    O2N_INFO("NVN: color table %u is in the last scene pass", g_color.built);
}

/* The bound texture pool has our descriptor. False: the CPU does not reach it. */
static bool color_describe(DkCmdBuf cb, const uint64_t pool[2])
{
    void *const at = pool[0] && pool[1] > COLOR_DESCRIPTOR
                         ? (void *)gpu_cpu_any(pool[0] + COLOR_DESCRIPTOR * sizeof(g_color.desc),
                                               sizeof(g_color.desc))
                         : NULL;
    if (!at) {
        return false;
    }
    if (memcmp(at, &g_color.desc, sizeof(g_color.desc))) {
        memcpy(at, &g_color.desc, sizeof(g_color.desc));
        armDCacheFlush(at, sizeof(g_color.desc));
        dkCmdBufBarrier(cb, DkBarrier_Full, DkInvalidateFlags_Descriptors | DkInvalidateFlags_L2Cache);
    }
    return true;
}

static bool color_pass(uint64_t shader)
{
    for (uint32_t i = 0; i < g_color.table.shader_count; i++) {
        if (g_color.table.shaders[i] == shader) {
            return true;
        }
    }
    return false;
}

/* The binding that has a slot of the game's, -1 for none. */
static int color_binding(const NvnBind *b, uint32_t n, uint32_t slot)
{
    for (uint32_t i = 0; i < n; i++) {
        if (b[i].slot == slot) {
            return b[i].binding;
        }
    }
    return -1;
}

/* After the game's bindings of pixel shader s were gathered in w: ours take the
   place of two of them, or all stay as they are. */
static void color_bind(DkCmdBuf cb, const NvnReplayState *rs, StageBinds *w, const NvnShader *s)
{
    if (g_color.known != RLX(g_color_set.wanted)) {
        color_learn();
    }
    if (!color_pass(s->key) || g_color.failed) {
        return;
    }
    const O2nColorTable *const t = &g_color.table;
    const int tex = color_binding(s->tex, s->ntex, t->texture);
    const int ubo = color_binding(s->cbuf, s->ncbuf, O2N_PACK_CBUF_GAME + t->uniform);
    const uint64_t *const own = rs->bound.ubo[NVN_STAGE_FRAGMENT][t->uniform & 15u];
    const uint32_t size = own[1] < COLOR_UNIFORMS ? (uint32_t)own[1] & ~3u : COLOR_UNIFORMS;
    const void *const words = own[0] && size > t->weight ? gpu_cpu_any(own[0], size) : NULL;
    if (tex < 0 || ubo < 0 || !words) {
        ONCE("NVN: shader %016lx does not have what the color table needs: the game's own colors "
             "stay", LU(s->key));
        return;
    }
    uint32_t copy[COLOR_UNIFORMS / 4];
    float weight;
    memcpy(copy, words, size);
    memcpy(&weight, (const uint8_t *)copy + t->weight, sizeof(weight));
    if (weight != 0.0f) {
        ONCE_INFO("NVN: the game uses its second color table (weight %u %%): it stays",
                  (uint32_t)(weight * 100.0f));
        return;
    }
    if (!g_color.mem && !color_make()) {
        g_color.failed = true;
        return;
    }
    if (g_color.built != g_color.known) {
        color_update(cb);
    }
    if (!color_describe(cb, rs->bound.tex_pool)) {
        ONCE("NVN: the bound texture pool is not readable: the game's own colors stay");
        return;
    }
    weight = 1.0f;
    memcpy((uint8_t *)copy + t->weight, &weight, sizeof(weight));
    const DkGpuAddr uniforms = dkMemBlockGetGpuAddr(g_color.mem) + g_color.uniforms;
    const uint32_t whole = O2N_ALIGN_UP(size, (uint32_t)DK_UNIFORM_BUF_ALIGNMENT);
    dkCmdBufPushConstants(cb, uniforms, whole, 0, size, copy);
    bind_ubo(cb, w, DkStage_Fragment, (uint32_t)ubo, (DkBufExtents){uniforms, size});
    /* The game's sampler stays: linear, clamped to the edge. */
    const DkResHandle game = tex_handle(rs, NVN_STAGE_FRAGMENT, t->texture);
    bind_tex(cb, w, DkStage_Fragment, (uint32_t)tex, (game & ~0xFFFFFu) | COLOR_DESCRIPTOR);
}
