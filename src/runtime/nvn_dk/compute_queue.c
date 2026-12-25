/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- the big-scratch queue ---------------------------------------------------------------
 *
 * The game's queues have limited scratch: g_first_queue has the first's,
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
#define BIG_SLICE (16u << 10) /* a dispatch's commands, all its bindings too */
#define BIG_SLICES 16u        /* dispatches on their way to the GPU at a time */
#define BIG_IDLE_PRESENTS 600u /* presents without a dispatch until a queue goes */
#define BIG_AGAIN_PRESENTS 300u /* from a queue that could not be made to the next try */
#define BIG_TRIES 20u           /* in a row, as a failed one may cost some memory */

typedef struct {
    /* What goes with the deko3d queue; all 0: there is none. */
    struct {
        DkQueue q;
        DkCmdBuf cb;
        DkMemBlock mem; /* BIG_SLICES slices for its commands */
        /* They go round, each free again after its dispatch: the service
           thread waits only with all of them in flight, and never for the
           one it just sent. */
        uint32_t next;
        struct {
            DkFence done;
            bool in_flight;
        } slice[BIG_SLICES];
    } dk;
    bool failed; /* given up: its dispatches are skipped */
    /* The two fences around a dispatch, of each game queue. They outlast the
       deko3d queue: a list that was not sent yet can wait for `done`. */
    struct {
        DkFence before, done;
    } around[NVN_MAX_QUEUES];
    uint64_t dispatches, last_present; /* so far; the present of the last */
    uint32_t released;                 /* how often it was given back */
    uint32_t tries;                    /* to make it that failed since the last that did not */
    uint64_t again;                    /* no other before this present */
} BigQueue;

/* One for each tier, and the most scratch per warp each is for. */
static BigQueue g_big[2];
static const uint32_t k_big_limit[2] = {BIG_SCRATCH_MID, BIG_SCRATCH_MAX};

static uint32_t big_limit(const BigQueue *b)
{
    return k_big_limit[b - g_big];
}

/* A guard caught deko3d in the middle of something: nothing of the queue can
   be trusted, or waited for, any more. It is leaked. */
static void big_abandon(BigQueue *b)
{
    memset(&b->dk, 0, sizeof(b->dk));
    b->failed = true;
}

/* Frees what there is of the queue: without one, what was made for it. */
static void big_close(BigQueue *b)
{
    if (b->dk.q) {
        dkQueueWaitIdle(b->dk.q); /* deko3d still has its last submit */
    }
    queue_drop(&b->dk.q, &b->dk.cb);
    block_free(&b->dk.mem); /* the commands were in it */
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
    big_close(b);
    GUARD_END(&guard);
    memset(&b->dk, 0, sizeof(b->dk)); /* the next queue starts with free slices */
    b->released++;
    O2N_INFO("NVN: no dispatch in %u presents: the big-scratch queue (up to 0x%x per warp) is "
             "given back after %lu dispatches (%u times so far)",
             BIG_IDLE_PRESENTS, big_limit(b), LU(b->dispatches), b->released);
    return true;
}

/* At a present: gives the queues back that had nothing to do for long. One
   that was given up stays until big_fini. */
static void big_idle(uint64_t present)
{
    bool freed = false;
    for (BigQueue *b = g_big; b < g_big + 2; b++) {
        /* Another window's count may be behind last_present. */
        if (b->dk.q && !b->failed && present >= b->last_present + BIG_IDLE_PRESENTS) {
            freed |= big_release(b);
        }
    }
    if (freed) {
        o2n_gpu_arena_trim();
    }
}

/* The device closes: all goes, and what was given up may be tried again. */
static void big_fini(void)
{
    for (BigQueue *b = g_big; b < g_big + 2; b++) {
        big_close(b);
    }
    memset(g_big, 0, sizeof(g_big));
}

/* Whether the GPU faulted on b: its done fences may then never come, and a
   game queue that waits for one stands still. A fault shows some time after
   the submit that caused it, so this is asked before and after each
   dispatch; from the first one on, dispatches are skipped. */
static bool big_faulted(BigQueue *b, const NvnShader *cs, const char *when)
{
    const DkQueue dq = b->dk.q;
    if (!dq || !(dkQueueIsInErrorState(dq) || gpu_channel_signalled(dq))) {
        return false;
    }
    O2N_ERR("NVN: a GPU fault: the big-scratch queue (up to 0x%x) is in its error state, seen "
            "with compute shader %016lx %s, after %lu dispatches there. It gets no more of them",
            big_limit(b), LU(cs->key), when, LU(b->dispatches));
    gpu_channel_log("the big-scratch queue", dq);
    b->failed = true;
    return true;
}

/* The scratch for each warp a queue of tier b is made with. deko3d takes it x
   warps per SM x SMs, so it is an SM's share of the limit (gpu_size_note has
   the GPU's numbers; 2 x 128 are the Switch 1's). *mib: all of it. */
static uint32_t big_scratch(const BigQueue *b, uint32_t *mib)
{
    const uint32_t sms = g_gpu_sms ? g_gpu_sms : 2, warps = g_gpu_warps ? g_gpu_warps : 128;
    const uint32_t unit = DK_PER_WARP_SCRATCH_MEM_ALIGNMENT;
    const uint32_t share = (big_limit(b) + sms - 1) / sms;
    const uint32_t each = (share + unit - 1) / unit * unit;
    *mib = (uint32_t)((uint64_t)each * warps * sms >> 20);
    return each;
}

/* Makes sure b has its queue, for compute shader cs. False: it has none, and
   its dispatches are skipped. */
static bool big_open(BigQueue *b, const NvnShader *cs)
{
    if (b->dk.q || b->failed) {
        return !b->failed;
    }
    if (b->tries && g_pres.seen < b->again) {
        return false;
    }
    /* Without a queue it has no memory either (big_release, big_abandon). */
    DkCmdBufMaker recorder;
    DkQueueMaker want;
    uint32_t mib;
    dkCmdBufMakerDefaults(&recorder, g_nvn.dev);
    dkQueueMakerDefaults(&want, g_nvn.dev);
    want.perWarpScratchMemorySize = big_scratch(b, &mib);
    want.flags = DkQueueFlags_Compute | DkQueueFlags_MediumPrio;
    b->dk.mem = queue_mem(BIG_SLICES * BIG_SLICE, MEM_COMMON);
    b->dk.cb = b->dk.mem ? dkCmdBufCreate(&recorder) : NULL;
    const int32_t tier = (int32_t)(b - g_big);
    if (b->dk.cb) {
        g_side.making = tier; /* where side_alloc puts its scratch */
        b->dk.q = queue_try(&want, "dkQueueCreate (big-scratch queue)");
        g_side.making = -1;
    }
    if (!b->dk.q) {
        /* Mostly for want of memory, which may be there again later. */
        big_close(b);
        b->failed = ++b->tries == BIG_TRIES;
        b->again = g_pres.seen + BIG_AGAIN_PRESENTS;
        O2N_ERR("NVN: no big-scratch queue for up to 0x%x per warp (about %u MiB) could be made: "
                "compute shader %016lx and all others of its tier are not dispatched; %s (failed "
                "%u times)",
                big_limit(b), mib, LU(cs->key),
                b->failed ? "it is given up" : "it is tried again later", b->tries);
        return false;
    }
    b->tries = 0;
    const char *const place = g_side.mapped[tier]
                                  ? "in the side range (goes back with the release)"
                                  : "in the GPU arena";
    O2N_INFO("NVN: compute shader %016lx needs 0x%x of scratch per warp: made the big-scratch queue "
             "for up to 0x%x per warp (about %u MiB, %s). Its dispatches run on one SM. The GPU "
             "arena has %lu MiB",
             LU(cs->key), cs->scratch, big_limit(b), mib, place, LU(arena_size() >> 20));
    return true;
}

/* Records a dispatch of cs for game queue qi, with its bindings, and sends
   it. In a guard of the caller's. */
static void big_send(BigQueue *b, uint32_t s, NvnReplayState *rs, uint32_t qi,
                     const NvnShader *cs, const uint32_t groups[3])
{
    const DkCmdBuf cb = b->dk.cb;
    dkCmdBufClear(cb);
    dkCmdBufAddMemory(cb, b->dk.mem, s * BIG_SLICE, BIG_SLICE);
    dkCmdBufWaitFence(cb, &b->around[qi].before);
    const uint64_t *const tex = rs->bound.tex_pool; /* address, count */
    const uint64_t *const samp = rs->bound.samp_pool;
    if (tex[0]) {
        dkCmdBufBindImageDescriptorSet(cb, tex[0], (uint32_t)tex[1]);
    }
    if (samp[0]) {
        dkCmdBufBindSamplerDescriptorSet(cb, samp[0], (uint32_t)samp[1]);
    }
    const DkShader *shader = &cs->shader;
    dkCmdBufBindShaders(cb, DkStageFlag_Compute, &shader, 1);
    g_ring.owner = qi; /* its next list waits for this one */
    emit_compute(cb, rs, NULL);
    cs_binds(CS_NO_QUEUE); /* no game queue has these bindings */
    dkCmdBufDispatchCompute(cb, groups[0], groups[1], groups[2]);
    dkCmdBufBarrier(cb, DkBarrier_Primitives, 0); /* the fences are for work that is done */
    dkCmdBufSignalFence(cb, &b->around[qi].done, true);
    dkCmdBufSignalFence(cb, &b->dk.slice[s].done, false);
    dkQueueSubmitCommands(b->dk.q, dkCmdBufFinishList(cb));
    dkQueueFlush(b->dk.q);
}

/* The next command slice of b, once the GPU is past its last use. */
static uint32_t big_slice(BigQueue *b)
{
    const uint32_t s = b->dk.next;
    if (b->dk.slice[s].in_flight) {
        fence_wait(b->dk.q, &b->dk.slice[s].done);
        b->dk.slice[s].in_flight = false;
    }
    b->dk.next = (s + 1) % BIG_SLICES;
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
        if (b->dk.q && dkQueueIsInErrorState(b->dk.q)) {
            gpu_channel_log("the big-scratch queue", b->dk.q);
        }
        big_abandon(b);
        return false;
    }
    big_send(b, s, &q->rs, queue_index(q), cs, groups);
    GUARD_END(&guard);
    b->dk.slice[s].in_flight = true;
    return !big_faulted(b, cs, "just submitted");
}

/* Dispatches cs, which q has too little scratch for, on a big-scratch queue
   with q's bindings. False: skipped. */
static bool big_dispatch(NvnQueueHost *q, const NvnShader *cs, const uint32_t groups[3])
{
    BigQueue *const b = &g_big[cs->scratch > BIG_SCRATCH_MID];
    if (!big_open(b, cs)) {
        return false;
    }
    const uint32_t qi = queue_index(q), s = big_slice(b);
    if (big_faulted(b, cs, "about to be sent")) { /* also when that ended the wait for a slice */
        return false;
    }
    /* What q recorded so far goes first. */
    dkCmdBufSignalFence(q->cb, &b->around[qi].before, true);
    ring_submit(q);
    const bool sent = big_sent(b, s, q, cs, groups);
    ring_begin(q); /* q goes on, whatever became of the dispatch */
    if (!sent) {
        return false;
    }
    /* What follows on q comes after the dispatch, and reads what it wrote from
       memory. */
    dkCmdBufWaitFence(q->cb, &b->around[qi].done);
    l2_barrier(q->cb, DkInvalidateFlags_Shader | DkInvalidateFlags_Image);
    b->last_present = g_pres.seen;
    if (++b->dispatches <= 4) {
        O2N_INFO("NVN: queue %u: %ux%ux%u groups of compute shader %016lx went to the big-scratch "
                 "queue",
                 qi + 1, groups[0], groups[1], groups[2], LU(cs->key));
    }
    return true;
}
