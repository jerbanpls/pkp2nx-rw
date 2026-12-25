/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* A queue of the runtime's own for copies and fences: no scratch or zcull
   memory, and a high priority, so that the GPU turns to it soon while the
   game's queues are busy. what: for queue_try. */
static DkQueue copy_queue_make(const char *what)
{
    DkQueueMaker maker;
    dkQueueMakerDefaults(&maker, g_nvn.dev);
    maker.perWarpScratchMemorySize = 0;
    maker.flags = DkQueueFlags_DisableZcull | DkQueueFlags_HighPrio;
    return queue_try(&maker, what);
}

/* --- texels of block-linear textures (service thread) ------------------------
   nvnTextureWriteTexels and ReadTexels on block-linear textures the CPU does
   not do itself (nvn.c bl_cpu_read). The texels, packed rows as the calls
   have them, pass through a staging block and a GPU copy that is waited for,
   since the calls are synchronous. A write is ordered after the earlier
   submits of the first live queue. A read has a queue of its own: in NVN it
   is a CPU read of memory the game has waited for, ordered after nothing it
   queued since, and behind the first live queue's work it could take a frame
   and more on a GPU-bound game. */
enum {
    TEXEL_CMDMEM = 0x4000,      /* the commands of one copy */
    TEXEL_STAGING_STEP = MIB(1),
    TEXEL_STAGING_MAX = MIB(32) /* 2048 x 2048 with 8 bytes a texel */
};

static struct {
    DkMemBlock staging;
    uint64_t staging_size;
    /* For the reads, made for the first one. */
    DkMemBlock cmd;
    DkCmdBuf cb;
    DkQueue q;
    enum {
        READS_NOT_YET, /* there was none on this device */
        READS_OWN,
        READS_WITH_GAME, /* the queue could not be made, or a fault lost it */
    } reads;
} g_texel;

/* What of it was made before a failure stays until texel_drop. */
static bool texel_queue_make(void)
{
    DkCmdBufMaker recorder;
    dkCmdBufMakerDefaults(&recorder, g_nvn.dev);
    g_texel.cmd = queue_mem(TEXEL_CMDMEM, MEM_COMMON);
    g_texel.cb = g_texel.cmd ? dkCmdBufCreate(&recorder) : NULL;
    if (!g_texel.cb) {
        return false;
    }
    dkCmdBufAddMemory(g_texel.cb, g_texel.cmd, 0, TEXEL_CMDMEM);
    g_texel.q = copy_queue_make("dkQueueCreate (texel read queue)");
    return g_texel.q != NULL;
}

/* Whether reads go on a queue of their own; tried once on each device. */
static bool texel_reads_own(void)
{
    if (g_texel.reads == READS_NOT_YET) {
        const bool made = texel_queue_make();
        g_texel.reads = made ? READS_OWN : READS_WITH_GAME;
        if (made) {
            O2N_INFO("NVN: texel reads from block-linear textures have a queue of their own, for "
                     "copies, with high priority: they no longer wait for the game's work");
        } else {
            O2N_ERR("NVN: no queue of its own for texel reads: those of block-linear textures come "
                    "after all work on the game's first queue");
        }
    }
    return g_texel.reads == READS_OWN;
}

/* Before the device goes. The queue first, as it may still name the memory. */
static void texel_drop(void)
{
    queue_drop(&g_texel.q, &g_texel.cb);
    block_free(&g_texel.cmd);
    block_free(&g_texel.staging);
    memset(&g_texel, 0, sizeof(g_texel)); /* the next device tries again */
}

/* The lowest queue the game has, NULL for none. */
static NvnQueueHost *first_queue(void)
{
    for (uint32_t i = 0; i < NVN_MAX_QUEUES; i++) {
        if (g_nvn.queues[i].q) {
            return &g_nvn.queues[i];
        }
    }
    return NULL;
}

/* Makes the staging block larger when bytes do not fit it. */
static bool texel_staging(uint64_t bytes, bool read)
{
    if (bytes <= g_texel.staging_size) {
        return true;
    }
    /* Every copy was waited for, so nothing uses the old one. */
    block_free(&g_texel.staging);
    g_texel.staging_size = 0;
    const uint32_t mib = (uint32_t)((bytes + TEXEL_STAGING_STEP - 1) / TEXEL_STAGING_STEP);
    const uint32_t size = mib * TEXEL_STAGING_STEP;
    /* Uncached on both sides, so no line of it goes stale in the L2. */
    g_texel.staging = queue_mem(size, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuUncached);
    if (!g_texel.staging) {
        ONCE("NVN: %u MiB for the staging of texels were not to be had", mib);
        return false;
    }
    g_texel.staging_size = size;
    O2N_INFO("NVN: %u MiB for the staging of texels, made at the first %s of a block-linear "
             "texture",
             mib, read ? "read" : "write");
    return true;
}

/* The game's first queue takes a list with one copy: behind all it has drawn. */
static DkCmdBuf texel_list_open(NvnQueueHost *q)
{
    ring_begin(q);
    dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
    return q->cb;
}

static void texel_list_run(NvnQueueHost *q)
{
    ring_submit(q);
    dkQueueWaitIdle(q->q);
}

/* From the staging block into the image. */
static void texel_write(NvnQueueHost *q, const DkCopyBuf *rows, const DkImageView *v,
                        const DkImageRect *at)
{
    const DkCmdBuf cb = texel_list_open(q);
    dkCmdBufCopyBufferToImage(cb, rows, v, at, 0);
    /* What samples it later must not find old texture cache lines. */
    dkCmdBufBarrier(cb, DkBarrier_Full, DkInvalidateFlags_Image);
    texel_list_run(q);
}

/* From the image into the staging block, on the queue for reads if there is
   one, whose command memory starts over each time. False: the GPU lost that
   queue. */
static bool texel_read(NvnQueueHost *q, uint32_t slot, const DkImageView *v,
                       const DkImageRect *at, const DkCopyBuf *rows)
{
    if (!texel_reads_own()) {
        dkCmdBufCopyImageToBuffer(texel_list_open(q), v, at, rows, 0);
        texel_list_run(q);
        return true;
    }
    dkCmdBufClear(g_texel.cb);
    dkCmdBufCopyImageToBuffer(g_texel.cb, v, at, rows, 0);
    dkQueueSubmitCommands(g_texel.q, dkCmdBufFinishList(g_texel.cb));
    dkQueueWaitIdle(g_texel.q);
    if (!dkQueueIsInErrorState(g_texel.q)) {
        return true;
    }
    g_texel.reads = READS_WITH_GAME;
    O2N_ERR("NVN: the texel read queue is lost to a GPU fault while it copied texture %u; "
            "this read fails, and the ones after it go on the game's first queue",
            slot);
    return false;
}

/* The bytes of region rg in a format, rows without gaps; 0: not one to
   copy. */
static uint64_t texel_region_bytes(uint32_t format, const NvnCopyRegion *rg)
{
    const O2nNvnFormat *const f = o2n_nvn_format(format);
    uint32_t bw = 1, bh = 1;
    const uint64_t bpb = f ? o2n_dk_format_block(f->image, &bw, &bh) : 0;
    const uint64_t blocks = (uint64_t)(((uint32_t)rg->width + bw - 1) / bw) *
                            (((uint32_t)rg->height + bh - 1) / bh);
    return blocks * bpb * (uint64_t)rg->depth;
}

/* The image a call names, if the copy can be made: it needs a region that is
   not empty and memory on the game's side. */
static bool texel_view(const RecTarget *t, const NvnCopyRegion *rg, const void *game,
                       DkImageView *v)
{
    const NvnTexHost *const h = nvn_tex_host(t->tex);
    const bool region = rg && rg->width > 0 && rg->height > 0 && rg->depth > 0;
    return h && h->ok && region && game && target_view(t, v);
}

/* For nvn.c bl_check: a[4] bytes of the texture's storage at a[3], as they are
   right after the GPU's copy and before any other work is sent. */
static void texel_raw_copy(const NvnCall *c)
{
    void *const storage = (void *)(uintptr_t)c->a[3];
    if (storage && c->a[4] && c->out[1]) {
        armDCacheFlush(storage, c->a[4]); /* the pool may be CPU-cached */
        memcpy(c->out[1], storage, c->a[4]);
    }
}

/* NC_TEXELS: region p[1] of texture a[1], by the view p[0] if there is one,
   read (a[2]) into out[0] or written from p[2]. */
static uint32_t call_texels(NvnCall *c)
{
    const bool read = c->a[2] != 0;
    const char *const what = read ? "read" : "write";
    const NvnCopyRegion *const rg = c->p[1];
    const NvnView *const view = c->p[0];
    const RecTarget t = {.tex = (uint32_t)c->a[1], .view = view ? *view : (NvnView){0}};
    NvnQueueHost *const q = first_queue();
    DkImageView v;
    if (!q || !texel_view(&t, rg, read ? c->out[0] : c->p[2], &v)) {
        ONCE("NVN: skipped: a texel %s on texture %u, which needs an image, a queue of the game "
             "and a region that is not empty",
             what, t.tex);
        return k_fail;
    }
    const uint32_t own = nvn_tex_host(t.tex)->format;
    const uint32_t seen_as = t.view.set & NVN_VIEW_FORMAT ? t.view.format : own;
    const uint64_t bytes = texel_region_bytes(seen_as, rg);
    const bool fits = bytes && bytes <= TEXEL_STAGING_MAX;
    if (!fits) {
        ONCE("NVN: texel %s left out: texture %u in format 0x%x, 0x%lx bytes at once", what,
             t.tex, own, UL(bytes));
    }
    if (!fits || !texel_staging(bytes, read)) {
        return k_fail;
    }
    uint8_t *const staging = dkMemBlockGetCpuAddr(g_texel.staging);
    const DkCopyBuf rows = {dkMemBlockGetGpuAddr(g_texel.staging), 0, 0}; /* packed */
    DkImageRect at = rect(rg);
    at.z += view_slices(&t).first;
    if (!read) {
        memcpy(staging, c->p[2], bytes);
        __asm__ volatile("dsb sy" ::: "memory"); /* the GPU reads it next */
        texel_write(q, &rows, &v, &at);
        return 0;
    }
    if (!texel_read(q, t.tex, &v, &at, &rows)) {
        return k_fail;
    }
    memcpy(c->out[0], staging, bytes);
    texel_raw_copy(c);
    return 0;
}
