/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn.c, which includes it. */

/* --- command buffers: memory and recordings ----------------------------------------------------
 *
 * What the game records goes into its own command memory as records of ours
 * (Rec* in nvn_priv.h; the recorder is src/common/nvn_cmd.c) and is replayed
 * by the service thread. From here to the events is the code a game runs most
 * often, thousands of times a frame. */

/* Its memory and the callbacks that bring more. */
static void nvnCommandBufferSetMemoryCallbackData(O2nNvnCmd *cmd, void *data)
{
    o2n_nvn_cmd_set_callback_data(cmd, data);
}

static void nvnCommandBufferSetMemoryCallback(O2nNvnCmd *cmd, O2nNvnMemCb more)
{
    o2n_nvn_cmd_set_callback(cmd, more);
}

static void nvnCommandBufferAddControlMemory(O2nNvnCmd *cmd, void *mem, size_t bytes)
{
    o2n_nvn_cmd_add(cmd, O2N_NVN_OUT_OF_CONTROL_MEMORY, mem, bytes);
}

/* The pool's memory now holds records the CPU reads (NvnPoolHost.cmdmem).
   Read first: no writes to a line other threads use. */
static void cmdmem_note(const NvnPool *p)
{
    NvnPoolHost *host = pool_host(p);
    if (host && !__atomic_load_n(&host->cmdmem, __ATOMIC_RELAXED)) {
        __atomic_store_n(&host->cmdmem, true, __ATOMIC_RELAXED);
    }
}

static void cmdmem_refused(const NvnPool *p, int64_t off, size_t n, const void *caller)
{
    const NvnPool none = {0}, *const pool = p ? p : &none;
    LOG_SOME(4, O2N_ERR,
             "NVN: the game adds command memory that is not in its pool (pool %u, 0x%lx "
             "bytes, %s; the chunk at 0x%lx, 0x%lx bytes; called from 0x%lx): left out",
             pool->slot, (unsigned long)pool->size,
             !p                                ? "null"
             : pool->magic == NVN_POOL_MAGIC ? "initialized"
                                             : "not initialized",
             (unsigned long)off, (unsigned long)n, (unsigned long)(uintptr_t)caller);
}

/* A chunk may end after its pool, but not begin there. The Switch 2 driver
   does not check, and a game can get there by rounding all its chunks up to
   0x200 bytes: the last 0x1c0 of a pool of 0x2000 are then added as 0x200.
   Without what is inside, records would be dropped. */
static void nvnCommandBufferAddCommandMemory(O2nNvnCmd *c, const NvnPool *p, int64_t off,
                                             size_t n)
{
    const bool begins = p && off >= 0 && (uint64_t)off <= p->size;
    const size_t room = begins ? (size_t)(p->size - (uint64_t)off) : 0;
    if (!begins || (n && !room)) {
        cmdmem_refused(p, off, n, __builtin_return_address(0));
        return;
    }
    if (n > room) {
        LOG_SOME(4, O2N_INFO,
                 "NVN: a chunk of command memory ends after its pool (pool %u, 0x%lx bytes; "
                 "the chunk at 0x%lx, 0x%lx bytes): only its 0x%lx bytes in the pool are used",
                 p->slot, (unsigned long)p->size, (unsigned long)off, (unsigned long)n,
                 (unsigned long)room);
        n = room;
    }
    cmdmem_note(p);
    o2n_nvn_cmd_add(c, O2N_NVN_OUT_OF_COMMAND_MEMORY, p->mem + off, n);
}

static bool nvnCommandBufferInitialize(O2nNvnCmd *cmd, void *dev)
{
    FIRST_CALL();
    o2n_nvn_cmd_init(cmd, dev);
    return true;
}

static void nvnCommandBufferFinalize(O2nNvnCmd *cmd)
{
    if (cmd->drops != 0) {
        O2N_ERR("NVN: %u record(s) of a command buffer are missing: its memory was used up",
                cmd->drops);
    }
    o2n_nvn_cmd_fini(cmd);
}

static void nvnCommandBufferBeginRecording(O2nNvnCmd *cmd)
{
    ft_count(FT_REC_BEGIN);
    o2n_nvn_cmd_begin(cmd);
}

/* The handle the game submits. */
static uint64_t nvnCommandBufferEndRecording(O2nNvnCmd *c)
{
    ft_count(FT_REC_END);
    uint64_t handle = o2n_nvn_cmd_end(c);
    if (!handle) {
        ONCE("NVN: no control memory was left to end a recording; the game gets handle 0");
    }
    return handle;
}

/* Puts finished recordings into this one, in order: a call refers to the
   pieces of the list, a copy records its commands again. One that fails does
   not stop the rest. */
static void add_lists(O2nNvnCmd *c, int n, const uint64_t *lists, bool copy)
{
    if (!lists) {
        return;
    }
    for (; n > 0; n--, lists++) {
        if (copy) {
            if (!o2n_nvn_cmd_copy(c, *lists, OP_DEFER)) {
                ONCE("NVN: CopyCommands: could not copy 0x%lx (command memory is out, or the "
                     "handle is no good list)",
                     (unsigned long)*lists);
            }
        } else if (!o2n_nvn_cmd_call(c, *lists)) {
            ONCE("NVN: CallCommands: could not call 0x%lx (control memory is out, or the handle "
                 "is no good list)",
                 (unsigned long)*lists);
        }
    }
}

static void nvnCommandBufferCallCommands(O2nNvnCmd *c, int n, const uint64_t *lists)
{
    add_lists(c, n, lists, false);
}

static void nvnCommandBufferCopyCommands(O2nNvnCmd *c, int n, const uint64_t *lists)
{
    add_lists(c, n, lists, true);
}

GETTER(nvnCommandBufferGetCommandMemorySize, O2nNvnCmd, size_t, (size_t)o->cmd_size)
GETTER(nvnCommandBufferGetControlMemorySize, O2nNvnCmd, size_t, (size_t)o->ctl_size)
GETTER(nvnCommandBufferGetCommandMemoryUsed, O2nNvnCmd, size_t, (size_t)o->cmd_used)
GETTER(nvnCommandBufferGetControlMemoryUsed, O2nNvnCmd, size_t, (size_t)o->ctl_used)
GETTER(nvnCommandBufferGetCommandMemoryFree, O2nNvnCmd, size_t, o2n_nvn_cmd_command_free(o))
GETTER(nvnCommandBufferGetControlMemoryFree, O2nNvnCmd, size_t, o2n_nvn_cmd_control_free(o))
GETTER(nvnCommandBufferGetMemoryCallback, O2nNvnCmd, O2nNvnMemCb, o->cb)
GETTER(nvnCommandBufferGetMemoryCallbackData, O2nNvnCmd, void *, o->cb_data)
GETTER(nvnCommandBufferIsRecording, O2nNvnCmd, bool, o->recording != 0)
GETTER(nvnCommandBufferGetCopyRowStride, O2nNvnCmd, int64_t, o->copy_row)
GETTER(nvnCommandBufferGetCopyImageStride, O2nNvnCmd, int64_t, o->copy_image)
SETTER(nvnCommandBufferSetCopyRowStride, O2nNvnCmd, int64_t, copy_row)
SETTER(nvnCommandBufferSetCopyImageStride, O2nNvnCmd, int64_t, copy_image)

/* An NVNboolean the game passes: one byte, the rest of the register is junk. */
static bool nvn_bool(uint32_t v)
{
    return (v & 0xFFu) != 0;
}

/* --- command buffers: modes of the recorder ------------------------------------------------- */

/* There is one kind of record here, and what the modes change on the Switch 2
   is not known. */
static void nvnCommandBufferSetRecordingMode(O2nNvnCmd *c, int mode)
{
    NOTE_ONCE("NVN: the game wants command buffer recording mode %d; there is one mode only, so "
              "this changes nothing",
              mode);
}

/* NVN2, prototypes guessed. When memory runs out, the recorder always asks
   the game's callback. */
static void nvnCommandBufferSetCommandMemoryCallbackEnabled(O2nNvnCmd *c, uint32_t e)
{
    if (!nvn_bool(e)) {
        NOTE_ONCE("NVN: the game turned its command memory callback off, but recording still needs "
                  "it and calls it");
    }
}

static void nvnCommandBufferSetControlMemoryCallbackEnabled(O2nNvnCmd *c, uint32_t e)
{
    if (!nvn_bool(e)) {
        NOTE_ONCE("NVN: the game turned its control memory callback off, but recording still needs "
                  "it and calls it");
    }
}

/* NVN2: the pipeline of the next draws, set after each program bind: 0
   vertex, 1 task and mesh, 2 mesh. The Switch 2 driver writes it to method
   0xe26 of the 3D class (and 0 to 0xe3e). The Switch 1 GPU has only the
   first, and DrawMeshTasks draws nothing. */
static void nvnCommandBufferSetGeometryProcessingMode(O2nNvnCmd *c, int mode)
{
    if (mode) {
        ONCE("NVN: geometry processing mode %d wants mesh shaders, which this GPU does not have; "
             "vertex shaders go on",
             mode);
    }
}

/* --- records ----------------------------------------------------------------------------------- */

/* Appends a record of type T; the rest are its fields, only worked out if
   there is room for it. */
#define RECORD(c, op, T, ...)                                                                      \
    do {                                                                                           \
        T *rec_ = o2n_nvn_cmd_put((c), (op), sizeof(T));                                           \
        if (rec_) {                                                                                \
            *rec_ = (T){__VA_ARGS__};                                                              \
        }                                                                                          \
    } while (0)

/* The GPU address of n bytes at a, which the game gives for `what`
   (game_buf_addr, game_idx_addr). Each place that says this has a flag of its
   own for the one line about an address that is none. */
#define NOTED(translate, a, n, what)                                                               \
    ({                                                                                             \
        static bool noted_;                                                                        \
        translate((a), (n), what, &noted_);                                                        \
    })
#define BUF_ADDR(a, n, what) NOTED(game_buf_addr, a, n, what)
#define IDX_ADDR(a, n, what) NOTED(game_idx_addr, a, n, what)

/* An NVN command that needs one call: its parameters after the command
   buffer, in parentheses, and the call. */
#define CMD_ARGS(...) , __VA_ARGS__
#define CMD(name, args, call)                                                                      \
    static void nvnCommandBuffer##name(O2nNvnCmd *c CMD_ARGS args)                                 \
    {                                                                                              \
        call;                                                                                      \
    }

/* The bits of a float, as the word records have it. */
static uint32_t float_bits(float f)
{
    union {
        float f;
        uint32_t u;
    } v = {f};
    return v.u;
}

/* A record of `bytes` that begins with two words, a count and where that
   counts from or 0; the rest is for the caller to fill in. NULL if there is no
   room. */
static void *put_counted(O2nNvnCmd *c, uint32_t op, size_t bytes, uint32_t w0, uint32_t w1)
{
    uint32_t *const r = o2n_nvn_cmd_put(c, op, (uint32_t)bytes);
    if (r) {
        r[0] = w0;
        r[1] = w1;
    }
    return r;
}

/* A record of n words. */
static uint32_t *put_words(O2nNvnCmd *c, uint32_t op, uint32_t n)
{
    RecWords *const r = put_counted(c, op, sizeof(*r) + n * 4, n, 0);
    return r ? r->words : NULL;
}

static bool put1(O2nNvnCmd *c, uint32_t op, uint32_t a)
{
    uint32_t *w = put_words(c, op, 1);
    if (w) {
        *w = a;
    }
    return w != NULL;
}

static void put3(O2nNvnCmd *c, uint32_t op, uint32_t a, uint32_t b, uint32_t d)
{
    uint32_t *w = put_words(c, op, 3);
    if (w) {
        w[0] = a;
        w[1] = b;
        w[2] = d;
    }
}

/* n state objects of the game of `each` words. */
static void put_states(O2nNvnCmd *c, uint32_t op, int n, const void *states, uint32_t each)
{
    if ((uint32_t)n > 32) {
        return;
    }
    const uint32_t bytes = (uint32_t)n * each * 4;
    RecWords *const r = put_counted(c, op, sizeof(*r) + bytes, (uint32_t)n, 0);
    if (r && bytes) {
        o2n_memcpy(r->words, states, bytes);
    }
}

/* One of the small states (ST_*): its tag and n words. */
static void put_st(O2nNvnCmd *c, uint32_t tag, uint32_t n, const void *words)
{
    uint32_t *w = put_words(c, OP_STATE, 1 + n);
    if (w) {
        *w++ = tag;
        if (n) {
            o2n_memcpy(w, words, n * 4u);
        }
    }
}

static void put_st1(O2nNvnCmd *c, uint32_t tag, uint32_t word)
{
    put_st(c, tag, 1, &word);
}

/* A call the replay can only count (U_*). The game's other arguments do not
   matter, so they are left out here. */
#define CANNOT(name, what)                                                                         \
    static void nvnCommandBuffer##name(O2nNvnCmd *c)                                               \
    {                                                                                              \
        put3(c, OP_UNSUPPORTED, what, 0, 0);                                                       \
    }
CANNOT(BeginTransformFeedback, U_XFB_BEGIN)
CANNOT(EndTransformFeedback, U_XFB_END)
CANNOT(PauseTransformFeedback, U_XFB_PAUSE)
CANNOT(ResumeTransformFeedback, U_XFB_RESUME)
CANNOT(BindTransformFeedbackBuffer, U_XFB_BIND) /* BindTransformFeedbackBuffers too */
CANNOT(DrawTransformFeedback, U_XFB_DRAW)
CANNOT(DrawTexture, U_DRAW_TEXTURE)
CANNOT(SetProgramSubroutines, U_SUBROUTINES)
CANNOT(SetComputeEnableConditional, U_CONDITIONAL) /* SetCopyEnableConditional too */

/* --- render targets, viewports, clears ---------------------------------------------------------- */

/* A texture and its view as a record has them, both possibly NULL. */
static RecTarget target(const NvnTex *t, const NvnView *v)
{
    RecTarget r = {0};
    if (t) {
        r.tex = tex_slot(t);
    }
    if (v) {
        r.view = *v;
    }
    return r;
}

static void nvnCommandBufferSetRenderTargets(O2nNvnCmd *c, int n, const NvnTex *const *color,
                                             const NvnView *const *color_view,
                                             const NvnTex *depth, const NvnView *depth_view)
{
    n = n < 0 ? 0 : n > 8 ? 8 : n;
    RecRenderTargets *const r =
        put_counted(c, OP_RENDER_TARGETS, sizeof(*r), (uint32_t)n, 0);
    if (!r) {
        return;
    }
    /* What is drawn makes data the CPU tiled into them old. */
    tex_gpu_tiled(depth);
    r->depth = target(depth, depth_view);
    for (int i = 0; i < 8; i++) {
        const NvnTex *t = i < n && color ? color[i] : NULL;
        tex_gpu_tiled(t);
        r->color[i] = target(t, i < n && color_view ? color_view[i] : NULL);
    }
}

/* n of the 16 viewports, scissors or depth ranges from `first` on: `each`
   words of each, floats or integers. */
static void put_array(O2nNvnCmd *c, uint32_t op, int first, int n, const void *words,
                      uint32_t each)
{
    if (first < 0 || n <= 0 || first > 16 - n || !words) {
        return;
    }
    const uint32_t bytes = (uint32_t)n * each * 4;
    RecFloats *const r =
        put_counted(c, op, sizeof(*r) + bytes, (uint32_t)first, (uint32_t)n);
    if (r) {
        o2n_memcpy(r->v, words, bytes);
    }
}

/* 320 wide or more, and about 16:9. */
static bool screen_like(float width, float height)
{
    const float off = width * 9.0f - height * 16.0f;
    return !(width < 320.0f || off * off > width * width * 2.0f);
}

/* Adds a size to the list. False if it is in there, or the list is full. */
static bool viewport_size_new(uint32_t size)
{
    static uint32_t sizes[16], count;
    const uint32_t most = sizeof(sizes) / sizeof(sizes[0]), have = COUNTED(count);
    uint32_t at = 0;
    while (at < have && at < most && sizes[at] != size) {
        at++;
    }
    if (at < have || at == most) {
        return false;
    }
    at = __atomic_fetch_add(&count, 1, __ATOMIC_RELAXED); /* another thread may add too */
    if (at >= most) {
        return false;
    }
    sizes[at] = size;
    return true;
}

/* Diagnostics: who sets the viewport of a scene. That helps to find the code
   in a game that picks its scene size. The first 16 sizes that look like a
   screen (no shadow map or cube face). The addresses are raw, as a game
   thread cannot name modules: take off what the log gives for "mapped main
   at". */
static void viewport_seen(const float *v, uint64_t lr, const void *fp)
{
    if (!g_o2n_gfx.diagnostics || !screen_like(v[2], v[3])) {
        return;
    }
    const uint32_t w = (uint32_t)v[2], h = (uint32_t)v[3];
    if (viewport_size_new(w << 16 | (h & 0xFFFFu))) {
        uint64_t from[NVN_TEX_CALLERS] = {0};
        game_callers(fp, from, NVN_TEX_CALLERS);
        O2N_INFO("NVN: a viewport of a new size, %ux%u at %u,%u, is set from 0x%lx; that was "
                 "called from 0x%lx, 0x%lx, 0x%lx, 0x%lx (nearest first, 0: not found)",
                 (unsigned)w, (unsigned)h, (unsigned)v[0], (unsigned)v[1], (unsigned long)lr,
                 (unsigned long)from[0], (unsigned long)from[1], (unsigned long)from[2],
                 (unsigned long)from[3]);
    }
}
/* The caller and frame of the NVN function this is used in. */
#define VIEWPORT_SEEN(v)                                                                           \
    viewport_seen((v), (uint64_t)(uintptr_t)__builtin_return_address(0),                           \
                  __builtin_frame_address(0))

static void nvnCommandBufferSetViewports(O2nNvnCmd *c, int first, int n, const float *v)
{
    if (first == 0 && n > 0) {
        VIEWPORT_SEEN(v);
    }
    put_array(c, OP_VIEWPORTS, first, n, v, 4);
}

static void nvnCommandBufferSetViewport(O2nNvnCmd *c, int x, int y, int w, int h)
{
    const float v[4] = {(float)x, (float)y, (float)w, (float)h};
    VIEWPORT_SEEN(v);
    put_array(c, OP_VIEWPORTS, 0, 1, v, 4);
}

CMD(SetScissors, (int first, int n, const int *r), put_array(c, OP_SCISSORS, first, n, r, 4))
CMD(SetScissor, (int x, int y, int w, int h),
    put_array(c, OP_SCISSORS, 0, 1, ((const int[4]){x, y, w, h}), 4))
CMD(SetDepthRanges, (int first, int n, const float *r),
    put_array(c, OP_DEPTH_RANGES, first, n, r, 2))
CMD(SetDepthRange, (float near, float far),
    put_array(c, OP_DEPTH_RANGES, 0, 1, ((const float[2]){near, far}), 2))

/* ClearColori and ClearColorui too: the value goes to the GPU as it is, and
   the target's format says what it means. */
static void nvnCommandBufferClearColor(O2nNvnCmd *c, int index, const void *rgba, int mask)
{
    RecClearColor *r = rgba ? o2n_nvn_cmd_put(c, OP_CLEAR_COLOR, sizeof(*r)) : NULL;
    if (r) {
        r->index = (uint32_t)index;
        r->mask = (uint32_t)mask;
        o2n_memcpy(r->rgba, rgba, sizeof(r->rgba));
    }
}

CMD(ClearDepthStencil, (float depth, uint32_t depth_mask, int stencil, int stencil_mask),
    RECORD(c, OP_CLEAR_DS, RecClearDs, depth, depth_mask, (uint32_t)stencil,
           (uint32_t)stencil_mask))

/* ClearTexturei and ClearTextureui too, as above. */
static void nvnCommandBufferClearTexture(O2nNvnCmd *c, const NvnTex *t, const NvnView *v,
                                         const NvnCopyRegion *region, const void *rgba, int mask)
{
    if (!region || !rgba) {
        return;
    }
    tex_gpu_written(t, "a texture clear");
    uint32_t word[4]; /* four floats or integers, as the format has them */
    o2n_memcpy(word, rgba, sizeof(word));
    RECORD(c, OP_CLEAR_TEX, RecClearTex, .dst = target(t, v), .r = *region,
           .mask = (uint32_t)mask, .rgba = {word[0], word[1], word[2], word[3]});
}

CMD(DiscardColor, (int i), put_st1(c, ST_DISCARD_COLOR, (uint32_t)i))

static void nvnCommandBufferDiscardDepthStencil(O2nNvnCmd *c)
{
    put_st(c, ST_DISCARD_DS, 0, NULL);
}

static void nvnCommandBufferResolveDepthBuffer(O2nNvnCmd *c)
{
    put_st(c, ST_RESOLVE_DEPTH, 0, NULL);
}
