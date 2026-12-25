/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn.c, which includes it. */

/* --- state --------------------------------------------------------------------------------------- */

CMD(BindVertexAttribState, (int n, const NvnVertexAttribState *s),
    put_states(c, OP_VATTRIB, n, s, 1))
CMD(BindVertexStreamState, (int n, const NvnVertexStreamState *s),
    put_states(c, OP_VSTREAM, n, s, 2))
CMD(BindBlendState, (const NvnBlendState *s), put_states(c, OP_BLEND, 1, s, 2))
CMD(BindColorState, (const NvnColorState *s), put_states(c, OP_COLOR, 1, s, 1))
CMD(BindChannelMaskState, (const NvnChannelMaskState *s), put_states(c, OP_CHMASK, 1, s, 1))
CMD(BindDepthStencilState, (const NvnDepthStencilState *s),
    put_states(c, OP_DEPTH_STENCIL, 1, s, 2))
CMD(BindPolygonState, (const NvnPolygonState *s), put_states(c, OP_POLYGON, 1, s, 1))
CMD(BindMultisampleState, (const NvnMultisampleState *s),
    put_states(c, OP_MULTISAMPLE, 1, s, 2))

CMD(SetPrimitiveRestart, (uint32_t on, int index),
    put3(c, OP_PRIM_RESTART, on, (uint32_t)index, 0))
CMD(SetPatchSize, (int n), put3(c, OP_PATCH_SIZE, (uint32_t)n, 0, 0))
CMD(SetRasterizerDiscard, (uint32_t on), put3(c, OP_RAST_DISCARD, on, 0, 0))
CMD(SetPolygonOffsetClamp, (float factor, float units, float clamp),
    put3(c, OP_POLY_OFFSET, float_bits(factor), float_bits(units), float_bits(clamp)))
CMD(SetDepthBounds, (uint32_t on, float lo, float hi),
    put3(c, OP_DEPTH_BOUNDS, nvn_bool(on), float_bits(lo), float_bits(hi)))
/* OP_STENCIL: which value (0 write mask, 1 reference, 2 value mask), the faces
   and the value. */
CMD(SetStencilMask, (int face, int v), put3(c, OP_STENCIL, 0, (uint32_t)face, (uint32_t)v))
CMD(SetStencilRef, (int face, int v), put3(c, OP_STENCIL, 1, (uint32_t)face, (uint32_t)v))
CMD(SetStencilValueMask, (int face, int v), put3(c, OP_STENCIL, 2, (uint32_t)face, (uint32_t)v))

CMD(SetAlphaRef, (float ref), put_st1(c, ST_ALPHA_REF, float_bits(ref)))
CMD(SetLineWidth, (float w), put_st1(c, ST_LINE_WIDTH, float_bits(w)))
CMD(SetPointSize, (float s), put_st1(c, ST_POINT_SIZE, float_bits(s)))
CMD(SetSampleMask, (int m), put_st1(c, ST_SAMPLE_MASK, (uint32_t)m))
CMD(SetDepthClamp, (uint32_t on), put_st1(c, ST_DEPTH_CLAMP, nvn_bool(on)))
CMD(SetConservativeRasterEnable, (uint32_t on), put_st1(c, ST_CONSERVATIVE, nvn_bool(on)))
CMD(SetConservativeRasterDilate, (float d), put_st1(c, ST_DILATE, float_bits(d)))
CMD(SetSubpixelPrecisionBias, (int x, int y),
    put_st(c, ST_SUBPIXEL_BIAS, 2, ((const int[2]){x, y})))
/* Arrays, all or nothing. */
CMD(SetBlendColor, (const float *rgba), if (rgba) put_st(c, ST_BLEND_COLOR, 4, rgba))
CMD(SetOuterTessellationLevels, (const float *v), if (v) put_st(c, ST_TESS_OUTER, 4, v))
CMD(SetInnerTessellationLevels, (const float *v), if (v) put_st(c, ST_TESS_INNER, 2, v))
CMD(BindCoverageModulationTable, (const float *v), if (v) put_st(c, ST_COVERAGE_TABLE, 16, v))

/* NVN2: the vertex that gives a flat-shaded primitive its values, 0 the
   first, 1 the last. The console's driver has the same values in the 3D
   class's SET_PROVOKING_VERTEX (0x1684; nxnative) as deko3d in its
   rasterizer state (nvn_dk.c rast_bind). */
static void nvnCommandBufferSetProvokingVertexMode(O2nNvnCmd *c, int mode)
{
    NOTE_ONCE("NVN: SetProvokingVertexMode %d (the %s vertex) first set", mode,
              mode ? "last" : "first");
    put_st1(c, ST_PROVOKING, mode != 0);
}

/* An NVNviewportSwizzle is four ints, x to w, with deko3d's values: recorded
   as the bytes of a word. */
static void nvnCommandBufferSetViewportSwizzles(O2nNvnCmd *c, int first, int n, const int *sw)
{
    if (first < 0 || n <= 0 || first > 16 - n || !sw) {
        return;
    }
    uint32_t v[2 + 16] = {(uint32_t)first, (uint32_t)n};
    for (int i = 0; i < n * 4; i++) {
        v[2 + i / 4] |= (uint32_t)(sw[i] & 7) << i % 4 * 8;
    }
    put_st(c, ST_VIEWPORT_SWIZZLE, 2 + (uint32_t)n, v);
}

CMD(SetRenderEnable, (uint32_t on), put_st1(c, ST_RENDER_ENABLE, nvn_bool(on)))
/* NVN2, taken to be like SetRenderEnable. */
CMD(SetComputeEnable, (uint32_t on), put_st1(c, ST_COMPUTE_ENABLE, nvn_bool(on)))
CMD(SetCopyEnable, (uint32_t on), put_st1(c, ST_COPY_ENABLE, nvn_bool(on)))

/* Until the next SetRenderEnable, draws only while two counter reports, the
   64-bit values at a and a + 16, are equal (mode 0) or are not (1). This is
   the 3D engine's render condition, which the Switch 1 driver sets with the
   address and mode 3 or 4 at method 0x554, and for other modes not at all. */
static void nvnCommandBufferSetRenderEnableConditional(O2nNvnCmd *c, int mode, uint64_t a)
{
    enum { WHILE_EQUAL, WHILE_NOT, MODES };
    const uint64_t counters = BUF_ADDR(a, 32, "conditional render's counters");
    if (counters && (uint32_t)mode < MODES) {
        const uint32_t cond[] = {(uint32_t)mode, (uint32_t)counters, (uint32_t)(counters >> 32)};
        NOTE_ONCE("NVN: the game's first SetRenderEnableConditional: mode %d (draws run if the "
                  "two counters are %s), counters at 0x%lx, GPU 0x%lx",
                  mode, mode == WHILE_EQUAL ? "equal" : "not equal", (unsigned long)a,
                  (unsigned long)counters);
        put_st(c, ST_RENDER_COND, sizeof(cond) / sizeof(cond[0]), cond);
    } else {
        put3(c, OP_UNSUPPORTED, U_CONDITIONAL, 0, 0);
    }
}

/* --- binds ----------------------------------------------------------------------------------------- */

/* NVNbufferRange */
typedef struct {
    uint64_t addr, size;
} NvnBufferRange;

static void nvnCommandBufferBindProgram(O2nNvnCmd *c, const NvnProg *p, int stages)
{
    RECORD(c, OP_PROGRAM, RecProgram, p && p->magic == NVN_PROG_MAGIC ? p->slot : 0,
           (uint32_t)stages);
}

static void put_buffer(O2nNvnCmd *c, uint32_t op, int stage, int i, uint64_t a, uint64_t n)
{
    static const char *const what[3] = {"uniform buffer bind", "storage buffer bind",
                                        "vertex buffer bind"};
    static bool noted[3];
    const uint32_t k = op == OP_UBO ? 0 : op == OP_SSBO ? 1 : 2;
    RECORD(c, op, RecBuffer, (uint32_t)stage, (uint32_t)i,
           game_buf_addr(a, n, what[k], &noted[k]), n);
}

static void put_buffers(O2nNvnCmd *c, uint32_t op, int stage, int first, int n,
                        const NvnBufferRange *b)
{
    for (int i = 0; b && i < n; i++) {
        put_buffer(c, op, stage, first + i, b[i].addr, b[i].size);
    }
}

static void put_handle(O2nNvnCmd *c, uint32_t op, int stage, int i, uint64_t h)
{
    RECORD(c, op, RecHandle, (uint32_t)stage, (uint32_t)i, h);
}

static void put_handles(O2nNvnCmd *c, uint32_t op, int stage, int first, int n, const uint64_t *h)
{
    for (int i = 0; h && i < n; i++) {
        put_handle(c, op, stage, first + i, h[i]);
    }
}

CMD(BindUniformBuffer, (int st, int i, uint64_t a, size_t n), put_buffer(c, OP_UBO, st, i, a, n))
CMD(BindStorageBuffer, (int st, int i, uint64_t a, size_t n), put_buffer(c, OP_SSBO, st, i, a, n))
CMD(BindVertexBuffer, (int i, uint64_t a, size_t n), put_buffer(c, OP_VBUF, 0, i, a, n))
CMD(BindUniformBuffers, (int st, int first, int n, const NvnBufferRange *b),
    put_buffers(c, OP_UBO, st, first, n, b))
CMD(BindStorageBuffers, (int st, int first, int n, const NvnBufferRange *b),
    put_buffers(c, OP_SSBO, st, first, n, b))
CMD(BindVertexBuffers, (int first, int n, const NvnBufferRange *b),
    put_buffers(c, OP_VBUF, 0, first, n, b))

/* Separate textures and samplers: the shader puts the two together, so the
   replay keeps them in tables like the driver's (nvn_dk.c c2_word). */
CMD(BindTexture, (int st, int i, uint64_t h), put_handle(c, OP_TEXTURE, st, i, h))
CMD(BindImage, (int st, int i, uint64_t h), put_handle(c, OP_IMAGE, st, i, h))
CMD(BindSeparateTexture, (int st, int i, uint64_t h), put_handle(c, OP_SEP_TEXTURE, st, i, h))
CMD(BindSeparateSampler, (int st, int i, uint64_t h), put_handle(c, OP_SEP_SAMPLER, st, i, h))
CMD(BindTextures, (int st, int first, int n, const uint64_t *h),
    put_handles(c, OP_TEXTURE, st, first, n, h))
CMD(BindImages, (int st, int first, int n, const uint64_t *h),
    put_handles(c, OP_IMAGE, st, first, n, h))
CMD(BindSeparateTextures, (int st, int first, int n, const uint64_t *h),
    put_handles(c, OP_SEP_TEXTURE, st, first, n, h))
CMD(BindSeparateSamplers, (int st, int first, int n, const uint64_t *h),
    put_handles(c, OP_SEP_SAMPLER, st, first, n, h))

static void put_pool(O2nNvnCmd *c, uint32_t op, const NvnDescPool *p)
{
    if (!p || p->magic != NVN_DPOOL_MAGIC) {
        ONCE("NVN: a pool of textures or samplers was bound that nobody had initialized");
        return;
    }
    const uint64_t bytes = (uint64_t)at_least_one(p->n) * DESC_SIZE;
    const uint64_t gpu = pool_addr(p->pool, p->off, bytes, NVN_RANGE_DATA);
    RECORD(c, op, RecPool, .addr = gpu, .n = (uint32_t)p->n);
}
CMD(SetTexturePool, (const NvnDescPool *p), put_pool(c, OP_TEX_POOL, p))
CMD(SetSamplerPool, (const NvnDescPool *p), put_pool(c, OP_SAMP_POOL, p))

/* --- deferred binds and push constants -----------------------------------------------------------
 *
 * NVN2's deferred commands take a pointer, and what it points at is read at
 * the submit: the Switch 2 driver does it in nvnQueueSubmitCommands, and a
 * game may put new values there as soon as that returns. Such a command is an
 * OP_DEFER with the real record in it, which has a gap for the values, and
 * the pointer. The commands of one call begin a piece of the recording, so
 * defer_snapshot, which fills the gaps, need only look at piece starts. */

/* Records the command `what` stands for, with a payload of `bytes`: that, all
   zero, or NULL. */
static void *put_defer(O2nNvnCmd *c, RecDefer what, size_t bytes)
{
    /* From now on each submit looks for such records. */
    __atomic_store_n(&g_defer_used, true, __ATOMIC_RELAXED);
    RecDefer *const head = o2n_nvn_cmd_put(c, OP_DEFER, (uint32_t)(sizeof(what) + bytes));
    void *const payload = head ? head + 1 : NULL;
    if (payload) {
        *head = what;
        o2n_memset(payload, 0, bytes);
    }
    return payload;
}

/* n binds from slot `first` on, whose values are read from the game's array
   at the submit: handles, or buffer ranges. RecHandle and RecBuffer both have
   the stage, the slot and then just such a value of `each` bytes. */
enum { BIND_VALUE = offsetof(RecHandle, handle) };
_Static_assert(sizeof(RecHandle) == BIND_VALUE + sizeof(uint64_t), "RecHandle ends with a handle");
_Static_assert(offsetof(RecBuffer, addr) == BIND_VALUE &&
                   offsetof(RecBuffer, size) == BIND_VALUE + offsetof(NvnBufferRange, size) &&
                   sizeof(RecBuffer) == BIND_VALUE + sizeof(NvnBufferRange),
               "RecBuffer ends with an NvnBufferRange");

static void defer_binds(O2nNvnCmd *c, uint32_t op, int stage, int first, int n,
                        const void *values, size_t each)
{
    RecDefer bind = {.op = op, .at = BIND_VALUE, .n = (uint16_t)each,
                     .src = (uint64_t)(uintptr_t)values};
    o2n_nvn_cmd_split(c); /* the submit writes into the piece: it is this call's own */
    for (int i = 0; values && i < n; i++, bind.src += each) {
        uint32_t *const payload = put_defer(c, bind, BIND_VALUE + each);
        if (!payload) {
            return;
        }
        payload[0] = (uint32_t)stage;
        payload[1] = (uint32_t)first + (uint32_t)i;
    }
}

CMD(BindTexturesDeferred, (int st, int first, int n, const uint64_t *h),
    defer_binds(c, OP_TEXTURE, st, first, n, h, sizeof(*h)))
CMD(BindImagesDeferred, (int st, int first, int n, const uint64_t *h),
    defer_binds(c, OP_IMAGE, st, first, n, h, sizeof(*h)))
CMD(BindSeparateTexturesDeferred, (int st, int first, int n, const uint64_t *h),
    defer_binds(c, OP_SEP_TEXTURE, st, first, n, h, sizeof(*h)))
CMD(BindSeparateSamplersDeferred, (int st, int first, int n, const uint64_t *h),
    defer_binds(c, OP_SEP_SAMPLER, st, first, n, h, sizeof(*h)))
CMD(BindUniformBuffersDeferred, (int st, int first, int n, const NvnBufferRange *b),
    defer_binds(c, OP_UBO, st, first, n, b, sizeof(*b)))
CMD(BindStorageBuffersDeferred, (int st, int first, int n, const NvnBufferRange *b),
    defer_binds(c, OP_SSBO, st, first, n, b, sizeof(*b)))

/* The deferred record in the `room` bytes at p, NULL if there is none or not
   all of it. *size: up to the next record. */
static RecDefer *defer_at(uint8_t *p, size_t room, uint32_t *size)
{
    enum { HEAD = 2 * sizeof(uint32_t) }; /* a record's op and size, itself counted */
    const uint32_t *const head = (const uint32_t *)p;
    RecDefer *const d = (RecDefer *)(p + HEAD);
    if (room < HEAD + sizeof(*d) || head[0] != OP_DEFER || head[1] > room) {
        return NULL;
    }
    *size = head[1];
    return *size >= HEAD + sizeof(*d) + d->at + d->n ? d : NULL;
}

/* The same list was submitted before and the service thread has yet to run
   that submit, which needs the values that are in the record: returns when it
   has. NC_DEVICE has nothing to do once there is a device, and like every call
   it has its turn after all that is queued. */
static void defer_wait(const RecDefer *d)
{
    const uint32_t run = __atomic_load_n(&g_nvn_post.tail, __ATOMIC_ACQUIRE);
    if (d->queued && (int32_t)(d->queued - run) > 0) {
        NOTE_ONCE("NVN: the game submits a list with deferred binds again before its last submit "
                  "has run, and waits for that");
        rpc(&(NvnCall){.op = NC_DEVICE, .a = {g_nvn.origin, g_nvn.depth}});
    }
}

/* Reads the value of one deferred record. */
static void defer_fill(RecDefer *d)
{
    defer_wait(d);
    uint8_t *const record = (uint8_t *)(d + 1);
    RecBuffer *const bind = (RecBuffer *)record; /* if it is one of these two */
    o2n_memcpy(record + d->at, (const void *)(uintptr_t)d->src, d->n);
    if (d->op == OP_UBO) {
        bind->addr = BUF_ADDR(bind->addr, bind->size, "deferred uniform buffer bind");
    } else if (d->op == OP_SSBO) {
        bind->addr = BUF_ADDR(bind->addr, bind->size, "deferred storage buffer bind");
    }
}

/* The record is in a submit that is queued now, or has run. */
static void defer_mark(RecDefer *d)
{
    d->queued = __atomic_load_n(&g_nvn_post.head, __ATOMIC_ACQUIRE);
}

/* Does something to the deferred records at the start of a piece. */
static void defer_piece(uint8_t *p, const uint8_t *end, void (*each)(RecDefer *))
{
    uint32_t size;
    for (RecDefer *d; (d = defer_at(p, (size_t)(end - p), &size)); p += size) {
        each(d);
    }
}

/* The same for a whole command handle, on the thread that submits it. */
static void defer_each(uint64_t handle, void (*each)(RecDefer *))
{
    const uint64_t *next = (const uint64_t *)(uintptr_t)handle;
    uint32_t left = O2N_NVN_WALK_MAX_ENTRIES; /* a list may lead back into itself */
    while (next && (uintptr_t)next % 8 == 0 && left--) {
        const uint64_t entry = *next;
        uint8_t *const to = (uint8_t *)(uintptr_t)((entry & O2N_NVN_CTL_ADDR_MASK) << 3);
        switch (entry >> 62) {
        case O2N_NVN_CTL_LINK:
            next = (const uint64_t *)to;
            break;
        case O2N_NVN_CTL_PIECE:
            defer_piece(to, to + ((entry >> 44 & O2N_NVN_CTL_LEN_MASK) << 3), each);
            next++;
            break;
        default:
            return;
        }
    }
}

/* Before a submit of the list: reads its values. */
static void defer_snapshot(uint64_t handle)
{
    defer_each(handle, defer_fill);
}

/* After it. */
static void defer_queued(uint64_t handle)
{
    defer_each(handle, defer_mark);
}

/* Where in their group n bytes at off of push constant block `block` begin;
   O2N_PUSH_GROUP if they are not whole words of the group. */
static uint32_t push_place(uint64_t block, uint64_t off, uint64_t n)
{
    if (block < O2N_PUSH_GROUP / O2N_PUSH_BLOCK && off < O2N_PUSH_GROUP) {
        const uint32_t at = (uint32_t)(block * O2N_PUSH_BLOCK + off);
        if (at < O2N_PUSH_GROUP && n - 1 < O2N_PUSH_GROUP - at && ((at | n) & 3) == 0) {
            return at;
        }
    }
    return O2N_PUSH_GROUP;
}

/* NVN2 push constants, n bytes into a block at off. The graphics stages share
   a group of blocks, compute has one of its own. Deferred: data is read at
   the submit. */
static void push_const(O2nNvnCmd *c, bool compute, uint64_t block, uint64_t off, uint64_t n,
                       const void *data, bool deferred)
{
    const uint32_t at = data ? push_place(block, off, n) : O2N_PUSH_GROUP;
    if (at == O2N_PUSH_GROUP) {
        ONCE("NVN: push constants for block %lu at 0x%lx (0x%lx bytes) are ignored: there are 8 "
             "blocks of 0x100 bytes, filled word by word",
             (unsigned long)block, (unsigned long)off, (unsigned long)n);
        return;
    }
    RecPush *r;
    if (deferred) {
        o2n_nvn_cmd_split(c);
        r = put_defer(c,
                      (RecDefer){.op = OP_PUSH_CONST, .at = sizeof(*r), .n = (uint16_t)n,
                                 .src = (uint64_t)(uintptr_t)data},
                      sizeof(*r) + n);
    } else {
        r = o2n_nvn_cmd_put(c, OP_PUSH_CONST, (uint32_t)(sizeof(*r) + n));
    }
    if (!r) {
        return;
    }
    *r = (RecPush){.compute = compute, .offset = (uint16_t)at, .size = (uint32_t)n};
    if (!deferred) {
        o2n_memcpy(r->data, data, n);
    }
}
CMD(PushGraphicsConstants, (uint64_t block, uint64_t off, uint64_t n, const void *data),
    push_const(c, false, block, off, n, data, false))
CMD(PushGraphicsConstantsDeferred, (uint64_t block, uint64_t off, uint64_t n, const void *data),
    push_const(c, false, block, off, n, data, true))
CMD(PushComputeConstants, (uint64_t block, uint64_t off, uint64_t n, const void *data),
    push_const(c, true, block, off, n, data, false))
CMD(PushComputeConstantsDeferred, (uint64_t block, uint64_t off, uint64_t n, const void *data),
    push_const(c, true, block, off, n, data, true))

/* --- draws and dispatches ---------------------------------------------------------------------------- */

static void put_draw(O2nNvnCmd *c, int prim, int first, int n, int base_instance, int instances)
{
    RECORD(c, OP_DRAW, RecDraw, .prim = (uint32_t)prim, .first = (uint32_t)first,
           .count = (uint32_t)n, .base_instance = (uint32_t)base_instance,
           .instances = (uint32_t)instances);
}
CMD(DrawArrays, (int prim, int first, int n), put_draw(c, prim, first, n, 0, 1))
CMD(DrawArraysInstanced, (int prim, int first, int n, int base_instance, int instances),
    put_draw(c, prim, first, n, base_instance, instances))

/* NVNindexType: bytes, shorts, ints. */
static uint32_t index_size(int type)
{
    return type == 0 ? 1 : type == 1 ? 2 : 4;
}

static void put_draw_idx(O2nNvnCmd *c, int prim, int type, int n, uint64_t ib, int base_vertex,
                         int base_instance, int instances)
{
    /* The address is for all indices: a GPU block with only the first of
       them would not do. */
    RECORD(c, OP_DRAW_IDX, RecDrawIdx, .prim = (uint32_t)prim, .type = (uint32_t)type,
           .count = (uint32_t)n, .base_vertex = base_vertex,
           .base_instance = (uint32_t)base_instance, .instances = (uint32_t)instances,
           .ib = IDX_ADDR(ib, n > 0 ? (uint64_t)n * index_size(type) : 1,
                          "indexed draw's index buffer"));
}
CMD(DrawElements, (int prim, int type, int n, uint64_t ib),
    put_draw_idx(c, prim, type, n, ib, 0, 0, 1))
CMD(DrawElementsBaseVertex, (int prim, int type, int n, uint64_t ib, int base_vertex),
    put_draw_idx(c, prim, type, n, ib, base_vertex, 0, 1))
CMD(DrawElementsInstanced,
    (int prim, int type, int n, uint64_t ib, int base_vertex, int base_instance, int instances),
    put_draw_idx(c, prim, type, n, ib, base_vertex, base_instance, instances))

/* How many bytes from ib on n indexed indirect draws read, going by what the
   CPU sees now in their arguments (at args, stride apart: count, instances,
   first index, ...). The GPU can still change them, but usually only the
   instance counts (culling). Draws past the end of the arguments' pool, and
   those with indices past the end of theirs, do not count: with a list that a
   count cuts short, that is what was never written. 1: not known, or it makes
   no difference, as the indices' pool has one address for all of it. */
static uint64_t indirect_index_bytes(uint64_t ib, int type, uint64_t args, uint32_t n,
                                     uint64_t stride)
{
    if (!cpu_grain_hit(args) || gpu_given(args)) {
        return 1; /* a GPU address: the CPU has other things there, or nothing */
    }
    enum { READ = 12 }; /* of each draw */
    const CpuPlace list = cpu_place(args, READ), indices = cpu_place(ib, 1);
    if (!list.slot || !indices.slot || (pool_at(list.slot)->flags & NVN_POOL_CPU_NO_ACCESS)) {
        return 1;
    }
    const NvnPoolHost *const h = pool_at(indices.slot);
    if (pool_whole(h) && !(h->flags & NVN_POOL_SHADER_CODE)) {
        return 1;
    }
    const uint64_t fit = (pool_at(list.slot)->size - list.off - READ) / stride + 1;
    const uint64_t room = (h->size - indices.off) / index_size(type);
    uint64_t end = 0;
    for (uint64_t left = n < fit ? n : fit; left; left--, args += stride) {
        const volatile uint32_t *draw = (const volatile uint32_t *)(uintptr_t)args;
        const uint64_t last = (uint64_t)draw[2] + draw[0];
        end = last > end && last <= room ? last : end;
    }
    return end ? end * index_size(type) : 1;
}

/* Arguments of one draw or many; the two kinds of draw share a log line. */
static uint64_t indirect_args(uint64_t a, uint64_t n)
{
    return BUF_ADDR(a, n, "indirect draw's arguments");
}
CMD(DrawArraysIndirect, (int prim, uint64_t args),
    RECORD(c, OP_DRAW_INDIRECT, RecDrawIndirect, .prim = (uint32_t)prim,
           .indirect = indirect_args(args, 16)))

static void nvnCommandBufferDrawElementsIndirect(O2nNvnCmd *c, int prim, int type, uint64_t ib,
                                                 uint64_t args)
{
    RECORD(c, OP_DRAW_IDX_INDIRECT, RecDrawIndirect, .prim = (uint32_t)prim,
           .type = (uint32_t)type,
           .ib = IDX_ADDR(ib, indirect_index_bytes(ib, type, args, 1, 20),
                          "indirect draw's index buffer"),
           .indirect = indirect_args(args, 20));
}

/* The bytes of the index buffer at ib that `draws` draws read; 1 without
   indices. Going by the first 4096: the reads are slow, as pools are mostly
   uncached for the CPU. */
static uint64_t multi_index_bytes(uint64_t ib, uint32_t type, uint64_t args, uint32_t draws,
                                  uint64_t step)
{
    enum { LOOK = 4096 };
    return type == ~0u ? 1
                       : indirect_index_bytes(ib, (int)type, args, draws < LOOK ? draws : LOOK,
                                              step);
}

/* type ~0: draws without indices. */
static void multi_draw(O2nNvnCmd *c, int prim, uint32_t type, uint64_t ib, uint64_t args,
                       uint64_t count, int max, int64_t stride)
{
    const uint32_t most = max > 0 ? (uint32_t)max : 0;
    const uint64_t apart = stride > 0 ? (uint64_t)stride : 0;
    const uint32_t draws = most ? most : 1, size = type == ~0u ? 16 : 20;
    const uint64_t step = apart ? apart : size;
    /* Field by field: with RECORD all of them would wait on the stack. */
    RecMultiDraw *const r = o2n_nvn_cmd_put(c, OP_MULTI_DRAW_COUNT, sizeof(*r));
    if (r) {
        r->prim = (uint32_t)prim;
        r->type = type;
        r->max = most;
        r->stride = (uint32_t)apart;
        r->ib = IDX_ADDR(ib, multi_index_bytes(ib, type, args, draws, step),
                         "multi-draw's index buffer");
        /* All of them, as for indices: a GPU block may end after the first. */
        r->indirect = IDX_ADDR(args, (draws - 1) * step + size, "multi-draw's arguments");
        r->count = BUF_ADDR(count, 4, "multi-draw's count");
    }
}
CMD(MultiDrawArraysIndirectCount,
    (int prim, uint64_t args, uint64_t count, int max, int64_t stride),
    multi_draw(c, prim, ~0u, 0, args, count, max, stride))
CMD(MultiDrawElementsIndirectCount,
    (int prim, int type, uint64_t ib, uint64_t args, uint64_t count, int max, int64_t stride),
    multi_draw(c, prim, (uint32_t)type, ib, args, count, max, stride))

CMD(DispatchCompute, (int x, int y, int z),
    put3(c, OP_DISPATCH, (uint32_t)x, (uint32_t)y, (uint32_t)z))

static void nvnCommandBufferDispatchComputeIndirect(O2nNvnCmd *c, uint64_t args)
{
    RECORD(c, OP_DISPATCH_INDIRECT, RecBuffer, .stage = NVN_STAGE_COMPUTE,
           .addr = BUF_ADDR(args, 12, "indirect dispatch's arguments"), .size = 12);
}
