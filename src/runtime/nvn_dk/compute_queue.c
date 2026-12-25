/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- the big-scratch queue ---------------------------------------------------------------
 *
 * The game's queues have limited scratch: g_queue_scratch on the first,
 * SMALL_SCRATCH_PER_WARP on the rest. Compute shaders above that go to extra
 * compute queues, which are created on demand. There is one for each tier:
 * up to BIG_SCRATCH_MID per warp (it takes 8 MiB), and up to BIG_SCRATCH_MAX
 * (128 MiB).
 *
 * These sizes are enough for one SM. When a shader asks for more per warp
 * than the queue was made for, deko3d uses fewer SMs (gpu_compute.cpp
 * bindShader calls it "throttled"), as long as scratch x warps of one SM fits
 * the queue. With the two SMs of this GPU that halves the memory, and the
 * dispatch runs on one of them. Scratch also exists on queues without
 * graphics (queue_workbuf.cpp: hasGraphics || hasCompute). The queue is sized
 * by its tier's limit and not by the shader at hand, since growing it later
 * would need a second one while fences of the first are still waited for. It
 * is destroyed once nothing uses it (big_idle).
 *
 * To stay in order, a dispatch has two fences around it: it waits for what
 * the game queue sent so far, and what the game queue sends next waits for
 * it. The pair belongs to the game queue. deko3d reads a fence only when the
 * waiting submit is processed, so a pair used by all queues could by then
 * stand for a newer dispatch of another queue, and if that one waits for
 * something after this wait, neither would ever run. */
#define BIG_SLICES 16u
#define BIG_SLICE (16u << 10) /* a dispatch's commands, all its bindings too */
#define BIG_CMDMEM (BIG_SLICES * BIG_SLICE)
#define BIG_IDLE_PRESENTS 600u /* presents without a dispatch until a queue goes */

typedef struct {
    uint32_t limit; /* the most scratch per warp it is for */
    bool failed;    /* given up: its dispatches are skipped */
    DkQueue q;
    DkCmdBuf cb;
    DkMemBlock mem;
    DkFence before[NVN_MAX_QUEUES], done[NVN_MAX_QUEUES];
    /* The command memory goes round in slices, each free again after its
       dispatch: the service thread waits only with BIG_SLICES of them in
       flight, and never for the one it just sent. */
    uint32_t next_slice;
    bool slice_armed[BIG_SLICES];
    DkFence slice_done[BIG_SLICES];
    uint64_t dispatches, last_present; /* so far; g_presents_seen at the last */
    uint32_t released;
} BigQueue;

static BigQueue g_big[2] = {{.limit = BIG_SCRATCH_MID}, {.limit = BIG_SCRATCH_MAX}};

/* A guard caught deko3d in the middle of something: nothing of the queue can
   be trusted, or waited for, any more. It is leaked. */
static void big_abandon(BigQueue *b)
{
    b->failed = true;
    b->q = NULL;
    b->cb = NULL;
    b->mem = NULL;
}

/* Gives back an idle queue with its memory; the next dispatch makes a new
   one. No game queue can still wait for its fences: such waits were sent,
   and passed, hundreds of presents ago. False: it went wrong. */
static bool big_release(BigQueue *b)
{
    NvnGuard guard;
    if (GUARD_TRY(&guard)) {
        guard_log("the end of a queue for big scratch");
        big_abandon(b);
        return false;
    }
    dkQueueWaitIdle(b->q); /* deko3d still has its last submit */
    queue_drop(&b->q, &b->cb);
    block_free(&b->mem); /* the commands were in it */
    GUARD_END(&guard);
    /* The next queue starts with free slices. */
    b->next_slice = 0;
    memset(b->slice_armed, 0, sizeof(b->slice_armed));
    b->released++;
    O2N_INFO("NVN: no dispatch in %u presents: the big-scratch queue (up to 0x%x per warp) is "
             "given back after %lu dispatches (%u times so far)",
             BIG_IDLE_PRESENTS, b->limit, LU(b->dispatches), b->released);
    return true;
}

/* At a present: gives the queues back that had nothing to do for long. */
static void big_idle(uint64_t presents)
{
    uint32_t freed = 0;
    for (uint32_t i = 0; i < 2; i++) {
        BigQueue *const b = &g_big[i];
        if (b->q && !b->failed && presents >= b->last_present + BIG_IDLE_PRESENTS) {
            freed += big_release(b);
        }
    }
    if (freed) {
        o2n_gpu_arena_trim();
    }
}

static void big_fini(void)
{
    for (BigQueue *b = g_big; b < g_big + 2; b++) {
        if (b->q) {
            dkQueueWaitIdle(b->q);
        }
        queue_drop(&b->q, &b->cb);
        block_free(&b->mem);
        *b = (BigQueue){.limit = b->limit};
    }
}

/* Whether the GPU faulted on b: its done fences may then never come, and a
   game queue that waits for one stands still. A fault shows some time after
   the submit that caused it, so this is asked before and after each
   dispatch; from the first one on, dispatches are skipped. */
static bool big_faulted(BigQueue *b, const NvnShader *cs, const char *when)
{
    const bool fault = b->q && (dkQueueIsInErrorState(b->q) || gpu_channel_signalled(b->q));
    if (fault) {
        O2N_ERR("NVN: a GPU fault: the big-scratch queue (up to 0x%x) is in its error state, seen "
                "with compute shader %016lx %s, after %lu dispatches there. It gets no more of them",
                b->limit, LU(cs->key), when, LU(b->dispatches));
        gpu_channel_log("the big-scratch queue", b->q);
        b->failed = true;
    }
    return fault;
}

/* The scratch for each warp a queue of tier b is made with. deko3d takes it x
   warps per SM x SMs, so it is an SM's share of the limit (make_device has
   the GPU's numbers; 2 x 128 are the Switch 1's). *mib: all of it. */
static uint32_t big_scratch(const BigQueue *b, uint32_t *mib)
{
    const uint32_t sms = g_gpu_sms ? g_gpu_sms : 2, warps = g_gpu_warps ? g_gpu_warps : 128;
    const uint32_t unit = DK_PER_WARP_SCRATCH_MEM_ALIGNMENT;
    const uint32_t share = (b->limit + sms - 1) / sms;
    const uint32_t each = (share + unit - 1) / unit * unit;
    *mib = (uint32_t)((uint64_t)each * warps * sms >> 20);
    return each;
}

/* Makes sure b has its queue, for compute shader cs. False: it has none, and
   its dispatches are skipped. */
static bool big_ready(BigQueue *b, const NvnShader *cs)
{
    if (b->q || b->failed) {
        return !b->failed;
    }
    /* Without a queue it has no memory either (big_release, big_abandon). */
    DkCmdBufMaker recorder;
    DkQueueMaker want;
    uint32_t mib;
    dkCmdBufMakerDefaults(&recorder, g_nvn.dev);
    dkQueueMakerDefaults(&want, g_nvn.dev);
    want.perWarpScratchMemorySize = big_scratch(b, &mib);
    want.flags = DkQueueFlags_Compute | DkQueueFlags_MediumPrio;
    b->mem = queue_mem(BIG_CMDMEM, 0);
    b->cb = b->mem ? dkCmdBufCreate(&recorder) : NULL;
    const int32_t tier = (int32_t)(b - g_big);
    if (b->cb) {
        g_side_tier = tier; /* where side_alloc puts its scratch */
        b->q = queue_try(&want, "dkQueueCreate (big-scratch queue)");
        g_side_tier = -1;
    }
    if (!b->q) {
        b->failed = true;
        O2N_ERR("NVN: no big-scratch queue for up to 0x%x per warp (about %u MiB) could be made: "
                "compute shader %016lx and all others of its tier are not dispatched",
                b->limit, mib, LU(cs->key));
        return false;
    }
    O2N_INFO("NVN: compute shader %016lx needs 0x%x of scratch per warp: made the big-scratch queue "
             "for up to 0x%x per warp (about %u MiB, %s). Its dispatches run on one SM. The GPU "
             "arena has %lu MiB",
             LU(cs->key), cs->scratch, b->limit, mib,
             g_side[tier].size ? "in the side range (goes back with the release)"
                               : "in the GPU arena",
             LU(g_arena_size >> 20));
    return true;
}

/* The commands of a dispatch of cs for game queue qi in slice s, sent. In a
   guard of the caller's. */
static void big_send(BigQueue *b, uint32_t s, NvnReplayState *rs, uint32_t qi,
                     const NvnShader *cs, const uint32_t groups[3])
{
    DkCmdBuf cb = b->cb;
    dkCmdBufClear(cb);
    dkCmdBufAddMemory(cb, b->mem, s * BIG_SLICE, BIG_SLICE);
    const uint64_t *const tex = rs->bound.tex_pool; /* address, count */
    const uint64_t *const samp = rs->bound.samp_pool;
    dkCmdBufWaitFence(cb, &b->before[qi]);
    if (tex[0]) {
        dkCmdBufBindImageDescriptorSet(cb, tex[0], (uint32_t)tex[1]);
    }
    if (samp[0]) {
        dkCmdBufBindSamplerDescriptorSet(cb, samp[0], (uint32_t)samp[1]);
    }
    const DkShader *shader = &cs->shader;
    dkCmdBufBindShaders(cb, DkStageFlag_Compute, &shader, 1);
    g_cs_owner = qi;
    emit_compute(cb, rs, NVN_MAX_QUEUES);
    g_cs_last_q = ~0u; /* no game queue has these bindings */
    dkCmdBufDispatchCompute(cb, groups[0], groups[1], groups[2]);
    dkCmdBufBarrier(cb, DkBarrier_Primitives, 0); /* the fences need it: compute_wait */
    dkCmdBufSignalFence(cb, &b->done[qi], true);
    dkCmdBufSignalFence(cb, &b->slice_done[s], false);
    dkQueueSubmitCommands(b->q, dkCmdBufFinishList(cb));
    dkQueueFlush(b->q);
}

/* The next command slice of b, once the GPU is past its last use. */
static uint32_t big_slice(BigQueue *b)
{
    const uint32_t s = b->next_slice;
    if (b->slice_armed[s]) {
        dkFenceWait(&b->slice_done[s], -1);
        b->slice_armed[s] = false;
    }
    b->next_slice = s + 1 < BIG_SLICES ? s + 1 : 0;
    return s;
}

/* Records and sends the dispatch. deko3d can refuse the recording (this
   command buffer has no cbAddMem for a slice that is full) or the submit,
   where it checks the scratch of the shader bound (gpu_compute.cpp
   bindShader). False: the GPU does not get it, or failed with it. */
static bool big_sent(BigQueue *b, uint32_t s, NvnQueueHost *q, const NvnShader *cs,
                     const uint32_t groups[3])
{
    NvnGuard guard;
    if (GUARD_TRY(&guard)) {
        guard_log("compute work with big scratch");
        if (b->q && dkQueueIsInErrorState(b->q)) {
            gpu_channel_log("the big-scratch queue", b->q);
        }
        big_abandon(b);
        return false;
    }
    big_send(b, s, &q->rs, queue_index(q), cs, groups);
    GUARD_END(&guard);
    b->slice_armed[s] = true;
    return !big_faulted(b, cs, "just submitted");
}

/* Dispatches cs, which q has too little scratch for, on a big-scratch queue
   with q's bindings. False: skipped. */
static bool big_dispatch(NvnQueueHost *q, const NvnShader *cs, const uint32_t groups[3])
{
    BigQueue *const b = &g_big[cs->scratch > BIG_SCRATCH_MID];
    if (!big_ready(b, cs) || big_faulted(b, cs, "before its dispatch")) {
        return false;
    }
    const uint32_t qi = queue_index(q), s = big_slice(b);
    /* What q recorded so far goes first. */
    dkCmdBufSignalFence(q->cb, &b->before[qi], true);
    ring_submit(q);
    const bool sent = big_sent(b, s, q, cs, groups);
    ring_begin(q);
    if (!sent) {
        return false;
    }
    /* What follows on q comes after the dispatch, and reads what it wrote from
       memory. */
    dkCmdBufWaitFence(q->cb, &b->done[qi]);
    dkCmdBufBarrier(q->cb, (g_l2_wait & 1) ? DkBarrier_Full : DkBarrier_None,
                    DkInvalidateFlags_L2Cache | DkInvalidateFlags_Shader | DkInvalidateFlags_Image);
    b->last_present = g_presents_seen;
    if (b->dispatches++ < 4) {
        O2N_INFO("NVN: queue %u: %ux%ux%u groups of compute shader %016lx went to the big-scratch "
                 "queue",
                 qi + 1, groups[0], groups[1], groups[2], LU(cs->key));
    }
    return true;
}

/* The present gate (o2n/pgate.h): the control of its k, fed with the shown
   frames' timing (pgate_note); submits of frames it did not show, and the
   records their replay left out; shown frames by group size since the last
   summary. */
static O2nPgateCtl g_pg_ctl;
static bool g_pg_ctl_up;
static uint64_t g_pg_unshown, g_pg_dropped;
static uint64_t g_pg_groups[O2N_PGATE_KMAX + 1];

/* The scene GPU time given to the game (nvn.c g_sgt_*), since the last frame
   pacing summary: shown frames timed for it, their GPU time in total and at
   most, hitches left out. reads0: the game's reads at that summary. */
static struct {
    uint64_t n, sum_us, max_us, hitches, late, rest_us, full, reads0;
    bool logged;
} g_sgt;

/* The frame rate the resolution controller works towards: the limit, unless
   the present gate shows fewer. At a limit of 60 with 1 frame in 2 shown it
   is 30: no point in a smaller scene for frames nobody sees. */
static uint32_t sgt_fps_now(void)
{
    const uint32_t limit = g_nvn_gpu_time.fps, k = __atomic_load_n(&g_nvn_gate.k, __ATOMIC_RELAXED);
    const uint32_t shown = k > 1 ? 60u / k : limit;
    return limit > shown ? shown : limit;
}

/* The timers and counters of the frame pacing summary, which come later in
   the file: a queue's draws, dispatches, binds, barriers and copies, */
static void fp_bind(NvnQueueHost *q, uint32_t n, uint32_t colour_slot, uint32_t depth_slot);
static void fp_barrier(const NvnQueueHost *q, uint32_t bits);
static void fp_clear(NvnQueueHost *q);
static void fp_copy(NvnQueueHost *q);
static void fp_dispatch(NvnQueueHost *q, uint64_t key, const uint32_t groups[3]);
static void fp_draw(NvnQueueHost *q);
/* and the compute work of queues that do not present. */
static void oq_big(void);
static void oq_end(NvnQueueHost *q, DkGpuAddr end);
static DkGpuAddr oq_start(NvnQueueHost *q, uint64_t key);
