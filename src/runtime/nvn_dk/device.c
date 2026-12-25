/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- device and memory blocks ------------------------------------------------------ */

static DkMemBlock g_support, g_dummy_mem;

/* --- the driver's constant banks ------------------------------------------------
 *
 * Shaders also read constants that NVN's driver fills in, and GLSLC fixes
 * where they are. Translated shaders find them at the same offsets:
 *
 *  Bank 0: a table for each stage of its 16 storage buffers, {address (64
 *    bits), size (32 bits), 0}. Translated global memory accesses look their
 *    address up in it; with no match a load reads 0 and a store is dropped.
 *    The vertex stage also has the draw's base instance (GLSLC adds it to
 *    the instance ID), and compute the dispatch's workgroup counts x, y, z
 *    at 4, 8 and 12, below the per-shader part from 0x10 on (a shader
 *    compares c0[4] and c0[8] with its workgroup ID to know the last group
 *    of a row or column). All else reads 0.
 *  Bank 2: the tables of texture handles (nvn_pack.h O2N_PACK_C2_*), for
 *    shaders that pair separate textures and samplers or index a table. Made
 *    from the handles the replay keeps (NvnReplayState.bound: tex, img,
 *    sep_tex, sep_samp).
 *  Bank 24: NVN2's push constants (RecPush).
 *
 * The graphics stages have all of it in one block a queue (its draws run in
 * order): bank 0 for each stage, bank 2 for each stage, the push constants.
 * dkCmdBufPushConstants changes it in step with the draws. Those updates
 * belong to the 3D engine and are not in step with compute jobs, so compute
 * gets a new slot of a ring, written by the CPU, each time something in a
 * bank changes; all queues share the ring. */
#define C0_SSBO_SLOTS 16u
#define C0_CS_GROUPS 0x4u
#define C0_BASE_INSTANCE 0x644u
#define C0_GFX_SIZE 0x700u
#define C0_CS_SIZE 0x500u /* its table ends at 0x410; sizes are multiples of 0x100 */
#define C2_SIZE 0xA00u    /* O2N_PACK_C2_END, the same */
#define C2_GFX_BASE (DkStage_MaxGraphics * C0_GFX_SIZE)
#define PUSH_GFX_BASE (C2_GFX_BASE + DkStage_MaxGraphics * C2_SIZE)
#define C0_GFX_BLOCK (PUSH_GFX_BASE + O2N_PUSH_GROUP)

/* Where bank 0 has each deko3d stage's table; 0: no table is known for it. */
static const uint16_t k_c0_ssbo[DkStage_MaxGraphics + 1] = {
    [DkStage_Compute] = 0x310,
    [DkStage_Vertex] = 0x110,
    [DkStage_Geometry] = 0x410,
    [DkStage_Fragment] = 0x510,
};

/* The compute ring. For each bank: its newest slot (0: none it may still
   use) and what the CPU put there. */
#define C0_RING_SIZE (2u << 20)
static DkMemBlock g_c0_ring;
static uint32_t g_c0_ring_off;
static DkGpuAddr g_c0_cs_slot, g_c2_cs_slot, g_push_cs_slot;
static uint32_t g_c0_cs_rows[C0_SSBO_SLOTS][4];
static uint32_t g_c2_cs_words[O2N_PACK_C2_END / 4];
static uint8_t g_push_cs[O2N_PUSH_GROUP];
/* The workgroup counts in the slot, and those the next dispatch wants. All
   ones: indirect, the GPU copies its counts in from the dispatch's buffer. */
static uint32_t g_c0_cs_groups[3], g_c0_want_groups[3];
static uint64_t g_c0_groups_sent, g_c0_groups_copied;

/* The replay writes slots ahead of the GPU, so before the ring comes round
   to a part (a quarter of it), the lists that read slots there must be over.
   For each part and queue, bit 0: the queue's open list reads it; bit 1:
   g_cs_fence is behind the last list that did (ring_submit). g_cs_owner is
   the queue whose list reads what is bound now; for a dispatch on a
   big-scratch queue the game queue it came from, which waits for it. */
#define C0_RING_PARTS 4u
#define C0_PART_SIZE (C0_RING_SIZE / C0_RING_PARTS)
static uint8_t g_cs_state[C0_RING_PARTS][NVN_MAX_QUEUES];
static DkFence g_cs_fence[C0_RING_PARTS][NVN_MAX_QUEUES];
static uint32_t g_cs_part; /* the part written last */
static uint32_t g_cs_owner;
static uint64_t g_cs_waits;
/* The slots above are bound on one queue only, the last that bound compute
   bindings (~0u: none), and only in that round of the ring. Any other
   dispatch must bind again (cs_bound_by). */
static uint32_t g_cs_round, g_cs_last_round, g_cs_last_q = ~0u;

/* Waits until no list reads part p of the ring. */
static void cs_part_wait(uint32_t p)
{
    for (uint32_t qi = 0; qi < NVN_MAX_QUEUES; qi++) {
        const uint8_t state = g_cs_state[p][qi];
        if (!state) {
            continue;
        }
        g_cs_state[p][qi] = 0;
        if (state & 1) {
            ONCE("NVN: the constants of a single command list filled the compute ring and "
                 "overwrote the list's first ones, which the GPU may not have read");
        }
        const DkQueue dq = g_nvn.queues[qi].q;
        if (!(state & 2) || !dq || dkQueueIsInErrorState(dq) ||
            dkFenceWait(&g_cs_fence[p][qi], 0) == DkResult_Success) {
            continue;
        }
        const uint64_t n = ++g_cs_waits;
        if (!(n & (n - 1))) {
            O2N_INFO("NVN: compute constant ring full of what the GPU has still to read, time %lu: "
                     "waited for it",
                     (unsigned long)n);
        }
        dkFenceWait(&g_cs_fence[p][qi], -1);
    }
}

/* Marks the size bytes at off of the ring as read by queue qi's open list. */
static inline void cs_mark(uint32_t qi, uint32_t off, uint32_t size)
{
    const uint32_t last = (off + size - 1) / C0_PART_SIZE;
    for (uint32_t p = off / C0_PART_SIZE; p <= last && p < C0_RING_PARTS; p++) {
        g_cs_state[p][qi] |= 1;
    }
}

/* The next size bytes of the ring. When it comes round no bank may go on
   with its slot: so a slot is written again only a full round after its last
   use, and behind cs_part_wait. */
static uint32_t cs_ring_take(uint32_t size)
{
    if (size > C0_RING_SIZE - g_c0_ring_off) {
        g_cs_round++;
        g_c0_ring_off = 0;
        g_c0_cs_slot = g_c2_cs_slot = g_push_cs_slot = 0;
    }
    const uint32_t off = g_c0_ring_off;
    g_c0_ring_off = off + size;
    /* Only parts it has not been writing already can still be read. */
    const uint32_t last = (off + size - 1) / C0_PART_SIZE;
    for (uint32_t part = off / C0_PART_SIZE; part <= last; part++) {
        if (part == g_cs_part) {
            continue;
        }
        cs_part_wait(part);
        g_cs_part = part;
    }
    if (g_cs_owner < NVN_MAX_QUEUES) {
        cs_mark(g_cs_owner, off, size);
    }
    return off;
}

/* A new slot of size bytes: its GPU address, and in *cpu where to write it.
   The GPU may have its old contents in a cache, from a round ago. */
static DkGpuAddr cs_slot_new(DkCmdBuf cb, uint32_t size, uint8_t **cpu)
{
    const uint32_t off = cs_ring_take(size);
    dkCmdBufBarrier(cb, DkBarrier_None, DkInvalidateFlags_Shader);
    *cpu = (uint8_t *)dkMemBlockGetCpuAddr(g_c0_ring) + off;
    return dkMemBlockGetGpuAddr(g_c0_ring) + off;
}

/* Queue qi's open list reads the slot at gpu (0: none), also when an earlier
   list, or another queue's, had it written: otherwise the ring would only
   wait for that one, and could write over the slot under this one. */
static DkGpuAddr cs_use(uint32_t qi, DkGpuAddr gpu, uint32_t size)
{
    if (gpu && g_c0_ring && qi < NVN_MAX_QUEUES) {
        cs_mark(qi, (uint32_t)(gpu - dkMemBlockGetGpuAddr(g_c0_ring)), size);
    }
    return gpu;
}

/* Whether the slots above are what queue qi has bound. */
static bool cs_bound_by(uint32_t qi)
{
    return g_cs_last_round == g_cs_round && g_cs_last_q == qi;
}

/* A dispatch of queue qi goes out with the slots it has bound. */
static void cs_bound_use(uint32_t qi)
{
    cs_use(qi, g_push_cs_slot, O2N_PUSH_GROUP);
    cs_use(qi, g_c2_cs_slot, C2_SIZE);
    cs_use(qi, g_c0_cs_slot, C0_CS_SIZE);
}

/* The word at byte off of bank 2 for NVN stage ns. A row is 8 bytes: the low
   32 bits of a handle, then 0. */
static uint32_t c2_word(const NvnReplayState *rs, uint32_t ns, uint32_t off)
{
    if (ns >= NVN_STAGES || off % 8 || off < O2N_PACK_C2_TEX || off >= O2N_PACK_C2_END) {
        return 0;
    }
    if (off < O2N_PACK_C2_IMG) {
        return (uint32_t)rs->bound.tex[ns][(off - O2N_PACK_C2_TEX) / 8];
    }
    if (off < O2N_PACK_C2_SEPTEX) {
        const uint32_t image = (off - O2N_PACK_C2_IMG) / 8;
        return image < 8 ? (uint32_t)rs->bound.img[ns][image] : 0;
    }
    if (off < O2N_PACK_C2_SEPSAMP) {
        return rs->bound.sep_tex[ns][(off - O2N_PACK_C2_SEPTEX) / 8];
    }
    return rs->bound.sep_samp[ns][(off - O2N_PACK_C2_SEPSAMP) / 8];
}

/* A bind changed the row at byte off for NVN stage ns: c2_lo to c2_hi are
   the bytes the graphics block is behind with (none if equal). */
static void c2_touch(NvnReplayState *rs, uint32_t ns, uint32_t off)
{
    const uint32_t end = off + 8;
    if (ns >= NVN_STAGES || end > O2N_PACK_C2_END) {
        return;
    }
    uint16_t *lo = &rs->bound.c2_lo[ns], *hi = &rs->bound.c2_hi[ns];
    const bool none = *lo >= *hi;
    if (none || off < *lo) {
        *lo = (uint16_t)off;
    }
    if (none || end > *hi) {
        *hi = (uint16_t)end;
    }
}

/* c2_stage, push_stage and c0_stage: a bank for a deko3d stage (ns: the same
   as NVN's), brought up to date first. {0, 0}: there is no memory for it. */

static inline DkBufExtents cs_bank(DkGpuAddr slot, uint32_t size)
{
    return (DkBufExtents){cs_use(g_cs_owner, slot, size), size};
}

static inline DkBufExtents c2_compute(DkCmdBuf cb, const NvnReplayState *rs, uint32_t ns)
{
    bool stale = !g_c2_cs_slot;
    for (uint32_t i = 0; i < O2N_PACK_C2_END / 4; i += 2) {
        const uint32_t word = c2_word(rs, ns, i * 4);
        stale |= word != g_c2_cs_words[i];
        g_c2_cs_words[i] = word;
    }
    if (stale) {
        uint8_t *cpu;
        const DkGpuAddr slot = cs_slot_new(cb, C2_SIZE, &cpu);
        memcpy(cpu, g_c2_cs_words, sizeof(g_c2_cs_words));
        g_c2_cs_slot = slot;
    }
    return cs_bank(g_c2_cs_slot, C2_SIZE);
}

static DkBufExtents c2_stage(DkCmdBuf cb, NvnReplayState *rs, uint32_t st, uint32_t ns)
{
    const DkBufExtents none = {0, 0};
    if (st == DkStage_Compute) {
        return g_c0_ring ? c2_compute(cb, rs, ns) : none;
    }
    if (!rs->own.gpu || st >= DkStage_MaxGraphics || ns >= NVN_STAGES) {
        return none;
    }
    const DkGpuAddr bank = rs->own.gpu + C2_GFX_BASE + st * C2_SIZE;
    const uint32_t lo = rs->bound.c2_lo[ns], hi = rs->bound.c2_hi[ns], n = hi > lo ? hi - lo : 0;
    if (n) {
        static uint32_t w[O2N_PACK_C2_END / 4];
        for (uint32_t i = 0; i < n / 4; i += 2) {
            w[i] = c2_word(rs, ns, lo + i * 4);
            w[i + 1] = 0;
        }
        dkCmdBufPushConstants(cb, bank, C2_SIZE, lo, n, w);
        rs->bound.c2_lo[ns] = rs->bound.c2_hi[ns] = 0;
    }
    return (DkBufExtents){bank, C2_SIZE};
}

static DkBufExtents push_stage(DkCmdBuf cb, const NvnReplayState *rs, uint32_t st)
{
    DkGpuAddr at = 0;
    if (st != DkStage_Compute) {
        at = rs->own.gpu ? rs->own.gpu + PUSH_GFX_BASE : 0;
    } else if (g_c0_ring) {
        if (!g_push_cs_slot || memcmp(g_push_cs, rs->own.push_cs, sizeof(g_push_cs))) {
            uint8_t *cpu;
            const DkGpuAddr slot = cs_slot_new(cb, O2N_PUSH_GROUP, &cpu);
            memcpy(g_push_cs, rs->own.push_cs, sizeof(g_push_cs));
            memcpy(cpu, g_push_cs, sizeof(g_push_cs));
            g_push_cs_slot = slot;
        }
        at = cs_use(g_cs_owner, g_push_cs_slot, O2N_PUSH_GROUP);
    }
    return (DkBufExtents){at, at ? O2N_PUSH_GROUP : 0};
}

/* Brings rows up to date with a stage's storage buffers. True: something
   changed. */
static inline bool c0_rows_update(uint32_t rows[C0_SSBO_SLOTS][4],
                                  uint64_t ssbo[C0_SSBO_SLOTS][2])
{
    uint32_t changed = 0;
    for (uint32_t r = 0; r < C0_SSBO_SLOTS; r++) {
        const uint64_t at = ssbo[r][0], size = ssbo[r][1];
        const uint32_t w[3] = {(uint32_t)at, (uint32_t)(at >> 32),
                               size < UINT32_MAX ? (uint32_t)size : UINT32_MAX};
        for (uint32_t i = 0; i < 3; i++) {
            changed |= rows[r][i] ^ w[i];
            rows[r][i] = w[i];
        }
    }
    return changed;
}

static inline DkBufExtents c0_compute(DkCmdBuf cb, NvnReplayState *rs, uint32_t ns)
{
    const bool rows = c0_rows_update(g_c0_cs_rows, rs->bound.ssbo[ns]);
    if (rows || !g_c0_cs_slot ||
        memcmp(g_c0_cs_groups, g_c0_want_groups, sizeof(g_c0_cs_groups))) {
        uint8_t *cpu;
        const DkGpuAddr slot = cs_slot_new(cb, C0_CS_SIZE, &cpu);
        memcpy(g_c0_cs_groups, g_c0_want_groups, sizeof(g_c0_cs_groups));
        memcpy(cpu + C0_CS_GROUPS, g_c0_cs_groups, sizeof(g_c0_cs_groups));
        memcpy(cpu + k_c0_ssbo[DkStage_Compute], g_c0_cs_rows, sizeof(g_c0_cs_rows));
        g_c0_cs_slot = slot;
    }
    return cs_bank(g_c0_cs_slot, C0_CS_SIZE);
}

static DkBufExtents c0_stage(DkCmdBuf cb, NvnReplayState *rs, uint32_t st, uint32_t ns)
{
    const DkBufExtents none = {0, 0};
    if (st == DkStage_Compute) {
        return g_c0_ring ? c0_compute(cb, rs, ns) : none;
    }
    if (!rs->own.gpu || st >= DkStage_MaxGraphics) {
        return none;
    }
    const DkGpuAddr bank = rs->own.gpu + st * C0_GFX_SIZE;
    const uint32_t table = k_c0_ssbo[st];
    if (table) {
        const bool rows = c0_rows_update(rs->own.rows[st], rs->bound.ssbo[ns]);
        if (rows || !rs->own.rows_count[st]) {
            rs->own.rows_count[st] = 1;
            dkCmdBufPushConstants(cb, bank, C0_GFX_SIZE, table, sizeof(rs->own.rows[st]),
                                  rs->own.rows[st]);
        }
    }
    return (DkBufExtents){bank, C0_GFX_SIZE};
}

/* Before a draw: its base instance, for the vertex stage's bank 0. */
static void c0_base_instance(DkCmdBuf cb, NvnReplayState *rs, uint32_t base_instance)
{
    if (rs->own.base_instance == base_instance || !rs->own.gpu) {
        return;
    }
    rs->own.base_instance = base_instance;
    dkCmdBufPushConstants(cb, rs->own.gpu + DkStage_Vertex * C0_GFX_SIZE, C0_GFX_SIZE,
                          C0_BASE_INSTANCE, sizeof(base_instance), &base_instance);
}

/* Before a dispatch of cs: the workgroup counts its bank 0 has to have.
   groups NULL: indirect, which always takes a new slot, as the GPU writes
   the counts into it (c0_cs_copy_groups). True: the compute bindings must be
   made again, for a slot with these counts. */
static bool c0_cs_groups(const NvnShader *cs, const uint32_t *groups)
{
    if (!cs || !reads_bank(cs, 0)) {
        return false;
    }
    if (groups) {
        memcpy(g_c0_want_groups, groups, sizeof(g_c0_want_groups));
        if (g_c0_cs_slot && !memcmp(groups, g_c0_cs_groups, sizeof(g_c0_cs_groups))) {
            return false;
        }
    } else {
        memset(g_c0_want_groups, 0xFF, sizeof(g_c0_want_groups));
        g_c0_cs_slot = 0;
    }
    if (!g_c0_groups_sent) {
        O2N_INFO("NVN: the driver's constant bank 0 is read by compute shader %016lx: words 4, 8 "
                 "and 12 get the workgroup counts of its dispatch (first %s)",
                 LU(cs->key), groups ? "direct" : "indirect");
    }
    g_c0_groups_sent++;
    return true;
}

/* Between the bindings and an indirect dispatch: has the GPU copy the counts
   at counts into the slot just bound, if that waits for them. */
static void c0_cs_copy_groups(DkCmdBuf cb, DkGpuAddr counts)
{
    if (g_c0_cs_slot && g_c0_cs_groups[0] == ~0u) {
        g_c0_groups_copied++;
        dkCmdBufCopyBuffer(cb, counts, g_c0_cs_slot + C0_CS_GROUPS, sizeof(g_c0_cs_groups));
        dkCmdBufBarrier(cb, DkBarrier_Full, DkInvalidateFlags_Shader);
    }
}

/* --- the device ----------------------------------------------------------------- */

static uint32_t g_gpu_sms, g_gpu_warps; /* the GPU's SMs and warps an SM; 0: not known */

/* A white texture of one texel and a default sampler, for descriptors the
   game should have but does not. */
NvnDummy g_nvn_dummy;
static DkImage g_dummy_img;

static void make_dummies(void)
{
    DkImageLayout layout;
    DkImageLayoutMaker one;
    dkImageLayoutMakerDefaults(&one, g_nvn.dev);
    one.dimensions[0] = one.dimensions[1] = 1;
    one.format = DkImageFormat_RGBA8_Unorm;
    dkImageLayoutInitialize(&layout, &one);
    const uint32_t size = O2N_ALIGN_UP((uint32_t)dkImageLayoutGetSize(&layout),
                                       (uint32_t)DK_MEMBLOCK_ALIGNMENT);
    DkMemBlockMaker mk;
    dkMemBlockMakerDefaults(&mk, g_nvn.dev, size);
    mk.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image;
    if (!(g_dummy_mem = memblock_create(&mk))) {
        O2N_ERR("NVN: no memory for the placeholder texture");
        return;
    }
    memset(dkMemBlockGetCpuAddr(g_dummy_mem), 0xFF, size); /* all channels 1 */
    DkImageView view;
    dkImageInitialize(&g_dummy_img, &layout, g_dummy_mem, 0);
    dkImageViewDefaults(&view, &g_dummy_img);
    dkImageDescriptorInitialize(&g_nvn_dummy.texture, &view, false, false);
    DkSampler sampler;
    dkSamplerDefaults(&sampler);
    dkSamplerDescriptorInitialize(&g_nvn_dummy.sampler, &sampler);
    g_nvn_dummy.ok = true;
}

/* The support buffer of the translated shaders, binding 0 in each: a render
   scale of 1 for all its 73 entries, no alpha test, no BGRA targets. The
   viewport fields change with the viewport; these are for the first draws. */
static void make_support(void)
{
    DkMemBlockMaker mk;
    dkMemBlockMakerDefaults(&mk, g_nvn.dev, SUPPORT_SIZE);
    g_support = memblock_create(&mk);
    if (!g_support) {
        return;
    }
    static const float viewport[2][4] = {
        {2.0f / SC_WIDTH, 2.0f / SC_HEIGHT, 1.0f, 0.0f}, /* 0x90: the inverse */
        {SC_WIDTH, SC_HEIGHT, 1.0f, 0.0f},               /* 0xA0: the size */
    };
    float *f = dkMemBlockGetCpuAddr(g_support);
    memset(f, 0, SUPPORT_SIZE);
    memcpy(f + 0x90 / 4, viewport, sizeof(viewport));
    for (uint32_t i = 0; i < 73; i++) {
        f[(0xC0 + 16 * i) / 4] = 1.0f;
    }
}

/* The compute constant ring, zeroed, with nothing in it. */
static void make_cs_ring(void)
{
    /* What the queues still have of an older one is not theirs any more. */
    g_cs_round++;
    g_cs_last_q = ~0u;
    g_cs_part = g_c0_ring_off = 0;
    g_push_cs_slot = g_c2_cs_slot = g_c0_cs_slot = 0;
    memset(g_cs_state, 0, sizeof(g_cs_state));

    DkMemBlockMaker maker;
    dkMemBlockMakerDefaults(&maker, g_nvn.dev, C0_RING_SIZE);
    g_c0_ring = memblock_create(&maker);
    if (!g_c0_ring) {
        O2N_ERR("NVN: no ring for constant bank 0 of compute work; compute shaders that use it get "
                "no values");
        return;
    }
    memset(dkMemBlockGetCpuAddr(g_c0_ring), 0, C0_RING_SIZE);
}

static void own_queues(bool device_up);

/* A queue takes its scratch per warp times these numbers of the GPU; deko3d
   reads the same ones when it makes the device. */
static void gpu_size_note(void)
{
    const nvioctl_gpu_characteristics *const gpu = nvGpuGetCharacteristics();
    if (!gpu) {
        return;
    }
    g_gpu_warps = gpu->sm_arch_warp_count;
    g_gpu_sms = gpu->num_gpc * gpu->num_tpc_per_gpc;
    const uint64_t bytes = (uint64_t)g_queue_scratch * g_gpu_sms * g_gpu_warps;
    O2N_INFO("NVN: a queue has 0x%x bytes of scratch per warp, %u KiB in all (GPU with %u SMs x %u "
             "warps)",
             g_queue_scratch, (unsigned)(bytes >> 10), g_gpu_sms, g_gpu_warps);
}

/* The deko3d device and what every queue needs, at the first call. 0, or an
   error result. */
static uint32_t make_device(uint32_t origin, uint32_t depth)
{
    if (g_nvn.device_up) {
        return 0;
    }
    DkDeviceMaker want;
    dkDeviceMakerDefaults(&want); /* origin upper left, depth 0 to 1 */
    const char *origin_text = "upper left", *depth_text = "0..1";
    if (origin == NVN_ORIGIN_LOWER_LEFT) {
        want.flags |= DkDeviceFlags_OriginLowerLeft;
        origin_text = "lower left";
    }
    if (depth == NVN_DEPTH_NEAR_IS_MINUS_W) {
        want.flags |= DkDeviceFlags_DepthMinusOneToOne;
        depth_text = "-1..1";
    }
    want.cbAlloc = dk_alloc;
    want.cbFree = dk_free;
    want.cbDebug = dk_debug;
    const DkDevice dev = g_nvn.dev = dkDeviceCreate(&want);
    if (!dev) {
        O2N_ERR("NVN: deko3d made no device");
        return k_fail;
    }
    static bool checked; /* the device is made again after the self-test */
    if (!checked) {
        dk_clear_check(dev);
        dk_zcull_check(dev);
        checked = true;
    }
    make_support();
    make_cs_ring();
    make_dummies();
    own_queues(true);
    /* What a later call asks for again. */
    g_nvn.depth = depth;
    g_nvn.origin = origin;
    __atomic_store_n(&g_nvn.device_up, true, __ATOMIC_RELEASE);
    O2N_INFO("NVN: deko3d device up: origin %s, depth %s; %lu KiB of the runtime heap in use",
             origin_text, depth_text, LU(mallinfo().uordblks >> 10));
    pack_open(); /* before any queue: the first one's scratch is the pack's to say */
    gpu_size_note();
    return 0;
}
