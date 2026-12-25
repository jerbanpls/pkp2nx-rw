/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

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
#define C0_ROWS 16u           /* storage buffers of a stage */
#define C0_CS_GROUPS 4u       /* where the workgroup counts are in compute's bank 0, */
#define C0_BASE_INSTANCE 0x644u /* and the base instance in the vertex stage's */
/* Bytes of the banks: a uniform buffer comes in multiples of 0x100. */
#define C0_GFX_SIZE 0x700u /* the last table ends at 0x610, the base instance at 0x648 */
#define C0_CS_SIZE 0x500u  /* its table ends at 0x410 */
#define C2_SIZE 0xA00u     /* O2N_PACK_C2_END */
#define C2_GFX_BASE (DkStage_MaxGraphics * C0_GFX_SIZE)
#define PUSH_GFX_BASE (C2_GFX_BASE + DkStage_MaxGraphics * C2_SIZE)
#define C0_GFX_BLOCK (PUSH_GFX_BASE + O2N_PUSH_GROUP) /* a queue's banks for graphics */

/* Where bank 0 of a deko3d stage has the table of storage buffers. 0: that is
   not known, as for tessellation. */
static inline uint32_t c0_table(uint32_t st)
{
    switch (st) {
    case DkStage_Vertex:
        return 0x110;
    case DkStage_Compute:
        return 0x310;
    case DkStage_Geometry:
        return 0x410;
    case DkStage_Fragment:
        return 0x510;
    default:
        return 0;
    }
}

/* The compute ring. The replay writes slots ahead of the GPU, so before the
   ring comes round to a part (a quarter of it), the lists that read slots
   there must be over. */
#define CS_RING_SIZE ((uint32_t)MIB(2))
#define CS_PARTS 4u
#define CS_PART_SIZE (CS_RING_SIZE / CS_PARTS)
#define CS_NO_QUEUE ~0u
/* For a part and a queue: */
#define CS_READ_OPEN 1u   /* the queue's open list reads it */
#define CS_READ_FENCED 2u /* the pair's fence is behind the last list that did */
static struct {
    DkMemBlock mem; /* NULL: compute has no such banks */
    uint32_t next;  /* the byte after the newest slot */
    uint32_t part;  /* the part written last */
    uint32_t round; /* one more each time it starts over */
    /* The queue whose list reads what is bound now; for a dispatch on a
       big-scratch queue the game queue it came from, which waits for it. */
    uint32_t owner;
    /* The banks' slots are bound on this queue only, the last that bound
       compute bindings, and only in that round. */
    uint32_t bound_on, bound_round;
    uint64_t waits; /* for the GPU */
    uint8_t readers[CS_PARTS][NVN_MAX_QUEUES];
    DkFence fence[CS_PARTS][NVN_MAX_QUEUES];
} g_ring = {.bound_on = CS_NO_QUEUE};

/* The compute banks: each one's newest slot (0: none it may still use), and
   what the CPU put there. */
enum { CS_BANK0, CS_BANK2, CS_PUSH, CS_BANKS };
static const uint32_t k_cs_size[CS_BANKS] = {C0_CS_SIZE, C2_SIZE, O2N_PUSH_GROUP};
static struct {
    DkGpuAddr slot[CS_BANKS];
    /* The workgroup counts in the slot, and those the next dispatch wants. All
       ones: indirect, the GPU copies its counts in from the dispatch's
       buffer. */
    uint32_t groups[3], groups_want[3];
    uint32_t rows[C0_ROWS][4];
    uint32_t c2[O2N_PACK_C2_END / 4];
    uint8_t push[O2N_PUSH_GROUP];
} g_cs_banks;
static uint64_t g_c0_groups_sent, g_c0_groups_copied;

/* Waits until no list reads this part of the ring. */
static void cs_part_wait(uint32_t part)
{
    for (uint32_t qi = 0; qi < NVN_MAX_QUEUES; qi++) {
        const uint8_t readers = g_ring.readers[part][qi];
        if (!readers) {
            continue;
        }
        g_ring.readers[part][qi] = 0;
        if (readers & CS_READ_OPEN) {
            ONCE("NVN: the constants of a single command list filled the compute ring and "
                 "overwrote the list's first ones, which the GPU may not have read");
        }
        const DkQueue dq = g_nvn.queues[qi].q;
        DkFence *const fence = &g_ring.fence[part][qi];
        if (!(readers & CS_READ_FENCED) || !dq || dkQueueIsInErrorState(dq) ||
            dkFenceWait(fence, 0) == DkResult_Success) {
            continue;
        }
        const uint64_t n = ++g_ring.waits;
        if (!(n & (n - 1))) {
            O2N_INFO("NVN: compute constant ring full of what the GPU has still to read, time %lu: "
                     "waited for it",
                     LU(n));
        }
        dkFenceWait(fence, -1);
    }
}

/* The end of queue qi's open list: fences for the parts of the ring it read. */
static void cs_list_ends(DkCmdBuf cb, uint32_t qi)
{
    for (uint32_t part = 0; part < CS_PARTS; part++) {
        if (g_ring.readers[part][qi] & CS_READ_OPEN) {
            g_ring.readers[part][qi] = CS_READ_FENCED;
            dkCmdBufSignalFence(cb, &g_ring.fence[part][qi], false);
        }
    }
}

/* Queue qi goes, and is through with all it read. */
static void cs_queue_gone(uint32_t qi)
{
    for (uint32_t part = 0; part < CS_PARTS; part++) {
        g_ring.readers[part][qi] = 0;
    }
}

/* Queue qi's open list reads the size bytes at off of the ring. */
static inline void cs_mark(uint32_t qi, uint32_t off, uint32_t size)
{
    const uint32_t last = (off + size - 1) / CS_PART_SIZE;
    for (uint32_t p = off / CS_PART_SIZE; p <= last && p < CS_PARTS; p++) {
        g_ring.readers[p][qi] |= CS_READ_OPEN;
    }
}

/* The next size bytes of the ring. When it comes round no bank may go on
   with its slot: so a slot is written again only a full round after its last
   use, and behind cs_part_wait. */
static uint32_t cs_ring_take(uint32_t size)
{
    if (size > CS_RING_SIZE - g_ring.next) {
        g_ring.next = 0;
        g_ring.round++;
        memset(g_cs_banks.slot, 0, sizeof(g_cs_banks.slot));
    }
    const uint32_t off = g_ring.next;
    g_ring.next = off + size;
    /* Only parts it has not been writing already can still be read. */
    const uint32_t last = (off + size - 1) / CS_PART_SIZE;
    for (uint32_t part = off / CS_PART_SIZE; part <= last; part++) {
        if (part == g_ring.part) {
            continue;
        }
        cs_part_wait(part);
        g_ring.part = part;
    }
    if (g_ring.owner < NVN_MAX_QUEUES) {
        cs_mark(g_ring.owner, off, size);
    }
    return off;
}

/* A new slot for a bank: where the CPU writes all of it. The GPU may have its
   old contents in a cache, from a round ago. */
static uint8_t *cs_slot_new(DkCmdBuf cb, uint32_t bank)
{
    g_cs_banks.slot[bank] = 0; /* none, should deko3d raise an error */
    const uint32_t off = cs_ring_take(k_cs_size[bank]);
    dkCmdBufBarrier(cb, DkBarrier_None, DkInvalidateFlags_Shader);
    g_cs_banks.slot[bank] = dkMemBlockGetGpuAddr(g_ring.mem) + off;
    return (uint8_t *)dkMemBlockGetCpuAddr(g_ring.mem) + off;
}

/* Queue qi's open list reads the bank's slot, if there is one, also when an
   earlier list, or another queue's, had it written: otherwise the ring would
   only wait for that one, and could write over the slot under this one. */
static inline void cs_use(uint32_t qi, uint32_t bank)
{
    const DkGpuAddr slot = g_cs_banks.slot[bank];
    if (slot && g_ring.mem && qi < NVN_MAX_QUEUES) {
        cs_mark(qi, (uint32_t)(slot - dkMemBlockGetGpuAddr(g_ring.mem)), k_cs_size[bank]);
    }
}

/* The bank's slot, for a shader of the owner's list. */
static inline DkBufExtents cs_bank(uint32_t bank)
{
    cs_use(g_ring.owner, bank);
    return (DkBufExtents){g_cs_banks.slot[bank], k_cs_size[bank]};
}

/* Queue qi is about to bind the slots; CS_NO_QUEUE: it is none of the game's. */
static inline void cs_binds(uint32_t qi)
{
    g_ring.bound_on = qi;
    g_ring.bound_round = g_ring.round;
}

/* A dispatch of queue qi goes out with the slots it has bound. False: they are
   not bound there any more, or the ring has come round since. */
static bool cs_bound_use(uint32_t qi)
{
    if (g_ring.bound_on != qi || g_ring.bound_round != g_ring.round) {
        return false;
    }
    for (uint32_t bank = 0; bank < CS_BANKS; bank++) {
        cs_use(qi, bank);
    }
    return true;
}

/* A device's ring, zeroed, with nothing in it. What the queues still have of
   an older one is not theirs any more. */
static void cs_ring_make(void)
{
    g_ring.round++;
    g_ring.bound_on = CS_NO_QUEUE;
    g_ring.next = g_ring.part = 0;
    memset(g_ring.readers, 0, sizeof(g_ring.readers));
    memset(g_cs_banks.slot, 0, sizeof(g_cs_banks.slot));

    DkMemBlockMaker maker;
    dkMemBlockMakerDefaults(&maker, g_nvn.dev, CS_RING_SIZE);
    g_ring.mem = memblock_create(&maker);
    if (g_ring.mem) {
        memset(dkMemBlockGetCpuAddr(g_ring.mem), 0, CS_RING_SIZE);
    } else {
        O2N_ERR("NVN: no ring for constant bank 0 of compute work; compute shaders that use it get "
                "no values");
    }
}

/* The device goes. */
static void cs_ring_drop(void)
{
    block_free(&g_ring.mem);
    memset(g_cs_banks.slot, 0, sizeof(g_cs_banks.slot));
}

/* The word at byte off of bank 2 for NVN stage ns. A row is 8 bytes: the low
   32 bits of a handle, then 0. */
static inline uint32_t c2_word(const NvnReplayState *rs, uint32_t ns, uint32_t off)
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

/* A bind changed row `row` of the table at byte `table` for NVN stage ns: c2_lo
   to c2_hi are the bytes the graphics block is behind with (none if equal). */
static inline void c2_changed(NvnReplayState *rs, uint32_t ns, uint32_t table, uint32_t row)
{
    const uint32_t start = table + 8 * row, end = start + 8;
    if (ns >= NVN_STAGES || end > O2N_PACK_C2_END) {
        return;
    }
    uint16_t *lo = &rs->bound.c2_lo[ns], *hi = &rs->bound.c2_hi[ns];
    const bool none = *lo >= *hi;
    if (none || start < *lo) {
        *lo = (uint16_t)start;
    }
    if (none || end > *hi) {
        *hi = (uint16_t)end;
    }
}

/* The driver's banks, each brought up to date before it is bound. The compute
   stage has them in slots of the ring, the graphics stages (st, and ns as NVN
   counts them) in the queue's own block. */

static inline DkBufExtents c2_compute(DkCmdBuf cb, const NvnReplayState *rs, uint32_t ns)
{
    bool stale = !g_cs_banks.slot[CS_BANK2];
    for (uint32_t i = 0; i < O2N_PACK_C2_END / 4; i += 2) {
        const uint32_t word = c2_word(rs, ns, i * 4);
        stale |= word != g_cs_banks.c2[i];
        g_cs_banks.c2[i] = word;
    }
    if (stale) {
        memcpy(cs_slot_new(cb, CS_BANK2), g_cs_banks.c2, sizeof(g_cs_banks.c2));
    }
    return cs_bank(CS_BANK2);
}

static inline DkBufExtents c2_graphics(DkCmdBuf cb, NvnReplayState *rs, uint32_t st, uint32_t ns)
{
    const DkGpuAddr bank = rs->own.gpu + C2_GFX_BASE + st * C2_SIZE;
    const uint32_t lo = rs->bound.c2_lo[ns], hi = rs->bound.c2_hi[ns], n = hi > lo ? hi - lo : 0;
    if (n) {
        /* Off the stack, which is short here; only the service thread draws. */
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

static inline DkBufExtents push_compute(DkCmdBuf cb, const NvnReplayState *rs)
{
    if (!g_cs_banks.slot[CS_PUSH] ||
        memcmp(g_cs_banks.push, rs->own.push_cs, sizeof(g_cs_banks.push))) {
        uint8_t *const cpu = cs_slot_new(cb, CS_PUSH);
        memcpy(cpu, rs->own.push_cs, sizeof(g_cs_banks.push));
        memcpy(g_cs_banks.push, rs->own.push_cs, sizeof(g_cs_banks.push));
    }
    return cs_bank(CS_PUSH);
}

/* Brings rows up to date with a stage's storage buffers. True: something
   changed. */
static inline bool c0_rows_update(uint32_t rows[C0_ROWS][4], uint64_t ssbo[C0_ROWS][2])
{
    uint32_t changed = 0;
    for (uint32_t r = 0; r < C0_ROWS; r++) {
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
    const bool rows = c0_rows_update(g_cs_banks.rows, rs->bound.ssbo[ns]);
    if (rows || !g_cs_banks.slot[CS_BANK0] ||
        memcmp(g_cs_banks.groups, g_cs_banks.groups_want, sizeof(g_cs_banks.groups))) {
        uint8_t *const cpu = cs_slot_new(cb, CS_BANK0);
        memcpy(cpu + C0_CS_GROUPS, g_cs_banks.groups_want, sizeof(g_cs_banks.groups));
        memcpy(cpu + c0_table(DkStage_Compute), g_cs_banks.rows, sizeof(g_cs_banks.rows));
        memcpy(g_cs_banks.groups, g_cs_banks.groups_want, sizeof(g_cs_banks.groups));
    }
    return cs_bank(CS_BANK0);
}

static inline DkBufExtents c0_graphics(DkCmdBuf cb, NvnReplayState *rs, uint32_t st, uint32_t ns)
{
    const DkGpuAddr bank = rs->own.gpu + st * C0_GFX_SIZE;
    const uint32_t table = c0_table(st);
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

/* Bank `bank` of the driver's for a stage. {0, 0}: it has no such bank, or there
   is no memory for them. */
static DkBufExtents driver_bank(DkCmdBuf cb, NvnReplayState *rs, uint32_t st, uint32_t ns,
                                uint32_t bank)
{
    const bool compute = st == DkStage_Compute;
    if (compute ? !g_ring.mem : !rs->own.gpu) {
        return (DkBufExtents){0, 0};
    }
    switch (bank) {
    case 0:
        return compute ? c0_compute(cb, rs, ns) : c0_graphics(cb, rs, st, ns);
    case O2N_PACK_CBUF_C2:
        return compute ? c2_compute(cb, rs, ns) : c2_graphics(cb, rs, st, ns);
    case O2N_PACK_CBUF_PUSH:
        /* The graphics stages share theirs, which op_push_const keeps up to date. */
        return compute ? push_compute(cb, rs)
                       : (DkBufExtents){rs->own.gpu + PUSH_GFX_BASE, O2N_PUSH_GROUP};
    default:
        return (DkBufExtents){0, 0};
    }
}

/* Before a draw: its base instance, for the vertex stage's bank 0. */
static inline void c0_base_instance(DkCmdBuf cb, NvnReplayState *rs, uint32_t first)
{
    if (rs->own.base_instance != first && rs->own.gpu) {
        rs->own.base_instance = first;
        dkCmdBufPushConstants(cb, rs->own.gpu + DkStage_Vertex * C0_GFX_SIZE, C0_GFX_SIZE,
                              C0_BASE_INSTANCE, sizeof(first), &first);
    }
}

static bool c0_read_by(const NvnShader *cs)
{
    return cs && reads_bank(cs, 0);
}

/* Before a dispatch of cs: the workgroup counts its bank 0 has to have, if it
   reads that. groups NULL: indirect, which always takes a new slot, as the
   GPU writes the counts into it (c0_copy_groups). True: the compute bindings
   must be made again, for a slot with these counts. */
static bool c0_want_groups(const NvnShader *cs, const uint32_t *groups)
{
    if (!c0_read_by(cs)) {
        return false;
    }
    uint32_t *const want = g_cs_banks.groups_want;
    if (groups) {
        memcpy(want, groups, sizeof(g_cs_banks.groups_want));
        if (g_cs_banks.slot[CS_BANK0] &&
            !memcmp(want, g_cs_banks.groups, sizeof(g_cs_banks.groups))) {
            return false;
        }
    } else {
        memset(want, 0xFF, sizeof(g_cs_banks.groups_want));
        g_cs_banks.slot[CS_BANK0] = 0;
    }
    if (!g_c0_groups_sent++) {
        O2N_INFO("NVN: the driver's constant bank 0 is read by compute shader %016lx: words 4, 8 "
                 "and 12 get the workgroup counts of its dispatch (first %s)",
                 LU(cs->key), groups ? "direct" : "indirect");
    }
    return true;
}

/* Between the bindings and an indirect dispatch of cs: has the GPU copy the
   counts at `from` into the slot just bound, if that waits for them. */
static void c0_copy_groups(DkCmdBuf cb, const NvnShader *cs, DkGpuAddr from)
{
    const DkGpuAddr slot = g_cs_banks.slot[CS_BANK0];
    if (c0_read_by(cs) && slot && g_cs_banks.groups[0] == UINT32_MAX) {
        g_c0_groups_copied++;
        dkCmdBufCopyBuffer(cb, from, slot + C0_CS_GROUPS, sizeof(g_cs_banks.groups));
        dkCmdBufBarrier(cb, DkBarrier_Full, DkInvalidateFlags_Shader); /* the dispatch reads them */
    }
}

/* --- the device ----------------------------------------------------------------- */

static uint32_t g_gpu_warps, g_gpu_sms;

/* The support buffer of the translated shaders, binding 0 in each: a page, of
   which they read this much. */
typedef struct {
    float reserved[0x90 / 4];
    float viewport[2][4]; /* 2 / size, and the size */
    float unused[4];
    float scale[73][4]; /* render scale of each texture and image: x */
} SupportData;
#define SUPPORT_SIZE DK_MEMBLOCK_ALIGNMENT
_Static_assert(offsetof(SupportData, scale) == 0xC0 && sizeof(SupportData) <= SUPPORT_SIZE,
               "where the shaders look");

/* Blocks a device has from the start. */
static struct {
    DkMemBlock support, dummy;
} g_shared;

/* Where the shaders read the support buffer; address 0: there is none. */
static inline DkBufExtents support_extents(void)
{
    const DkGpuAddr at = g_shared.support ? dkMemBlockGetGpuAddr(g_shared.support) : 0;
    return (DkBufExtents){at, at ? SUPPORT_SIZE : 0};
}

/* A white texture of one texel and a default sampler, for descriptors the
   game should have but does not. Game threads look at `ok` first. */
NvnDummy g_nvn_dummy;

static void dummy_make(void)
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
    g_shared.dummy = memblock_create(&mk);
    if (!g_shared.dummy) {
        O2N_ERR("NVN: no memory for the placeholder texture");
        return;
    }
    memset(dkMemBlockGetCpuAddr(g_shared.dummy), 0xFF, size); /* all channels 1 */
    DkImage image; /* a descriptor has all it needs of it */
    DkImageView view;
    dkImageInitialize(&image, &layout, g_shared.dummy, 0);
    dkImageViewDefaults(&view, &image);
    dkImageDescriptorInitialize(&g_nvn_dummy.texture, &view, false, false);
    DkSampler sampler;
    dkSamplerDefaults(&sampler);
    dkSamplerDescriptorInitialize(&g_nvn_dummy.sampler, &sampler);
    g_nvn_dummy.ok = true;
}

/* A render scale of 1 for all, no alpha test, no BGRA targets. The viewport
   fields change with the viewport; these are for the first draws. */
static void support_make(void)
{
    DkMemBlockMaker mk;
    dkMemBlockMakerDefaults(&mk, g_nvn.dev, SUPPORT_SIZE);
    g_shared.support = memblock_create(&mk);
    if (!g_shared.support) {
        return;
    }
    static const float viewport[2][4] = {
        {2.0f / O2N_OUTPUT_WIDTH, 2.0f / O2N_OUTPUT_HEIGHT, 1.0f, 0.0f},
        {O2N_OUTPUT_WIDTH, O2N_OUTPUT_HEIGHT, 1.0f, 0.0f},
    };
    SupportData *const s = dkMemBlockGetCpuAddr(g_shared.support);
    memset(s, 0, SUPPORT_SIZE);
    memcpy(s->viewport, viewport, sizeof(viewport));
    for (uint32_t i = 0; i < sizeof(s->scale) / sizeof(s->scale[0]); i++) {
        s->scale[i][0] = 1.0f;
    }
}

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
    const uint32_t scratch = g_first_queue.scratch;
    const uint64_t bytes = (uint64_t)scratch * g_gpu_sms * g_gpu_warps;
    O2N_INFO("NVN: a queue has 0x%x bytes of scratch per warp, %u KiB in all (GPU with %u SMs x %u "
             "warps)",
             scratch, (unsigned)(bytes >> 10), g_gpu_sms, g_gpu_warps);
}

/* The checks of the linked deko3d, once: the device is made again after the
   self-test. */
static void device_check(DkDevice dev)
{
    static bool checked;
    if (!checked) {
        dk_clear_check(dev);
        dk_zcull_check(dev);
        checked = true;
    }
}

/* Makes the deko3d device, with the NVN modes origin and depth, and what every
   queue needs. False: deko3d says no; it can be tried again. */
static bool device_make(uint32_t origin, uint32_t depth)
{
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
        return false;
    }
    device_check(dev);
    support_make();
    cs_ring_make();
    dummy_make();
    own_queues(true);
    g_nvn.origin = origin;
    g_nvn.depth = depth;
    /* Game threads use all of the above once they see this. */
    __atomic_store_n(&g_nvn.device_up, true, __ATOMIC_RELEASE);
    O2N_INFO("NVN: deko3d device up: origin %s, depth %s; %lu KiB of the runtime heap in use",
             origin_text, depth_text, LU(mallinfo().uordblks >> 10));
    pack_open(); /* before any queue: the first one's scratch is the pack's to say */
    gpu_size_note();
    return true;
}

/* Whether there is a device, for whatever needs one: it is made at the first
   call, with the modes the game asked for so far (nvn/device.c). */
static bool device_ready(void)
{
    return g_nvn.device_up || device_make(g_nvn.origin, g_nvn.depth);
}
