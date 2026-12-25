/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- submissions the GPU driver does not take at once --------------------------------
 *
 * "Not now" is a valid answer to a submission: Busy as the result, or 2 or 3
 * in the flags word of the request, where 1 means that it failed. What the
 * Switch 1 SDK does about it: restore the flags, wait 100 us and send the
 * request again, as 0x1C instead of 0x1B, for as long as it takes. libnx
 * repeats only after Busy. With any other answer its caller gets an error,
 * and a release deko3d stops there (Queue::flush: "gpu channel kickoff
 * failed, but no error was reported"). A game would then lose the end of its
 * submit, the fence of the frame and the present, and never get out of its
 * wait for that fence. Hence the wrapper around libnx's submission ioctl
 * (app/Makefile), which repeats like the SDK. Unlike the SDK it repeats
 * after Timeout too: that is what the driver says to a long list when the
 * GPU has not finished the last one (2048 entries fit a channel's queue, and
 * each indirect draw uses two). And the SDK repeats for ever; this gives up
 * after two seconds, as nothing else would ever tell of a GPU that is dead:
 * guard_log then says so.
 *
 * Only the service thread submits, so this runs there. The one exception is
 * the stall probe, whose thread has its own queue; nothing is counted then. */
#define KICK_SUBMIT 0x1Bu
#define KICK_RETRY 0x1Cu
static uint32_t g_kick_again = KICK_RETRY; /* KICK_SUBMIT for a driver without that request */
static uint32_t g_kick_busy;       /* submissions the driver did not take at once, */
static uint64_t g_kick_busy_ticks; /* and the time spent on repeating them */
/* The last one the caller was told has failed, and how many those are. */
static struct {
    Result rc;
    uint32_t status, entries, flags; /* flags: as asked for */
    uint32_t n;
} g_refused;

/* gpu_kick_split: parts of KICK_ENTRIES, see __wrap_nvGpuChannelAppendEntry. */
#define KICK_ENTRIES 512u
static bool g_kick_split;
static uint32_t g_kick_parts; /* sent so far */

/* The request's argument, as the driver has it. */
typedef struct {
    u64 gpfifo;
    u32 num_entries, flags; /* flags: the driver's status after the call */
    nvioctl_fence fence;
} KickArg;

static bool kick_busy(Result rc, u32 status)
{
    if (status == 2 || status == 3) {
        return true;
    }
    return R_MODULE(rc) == Module_LibnxNvidia &&
           (R_DESCRIPTION(rc) == LibnxNvidiaError_Busy ||
            R_DESCRIPTION(rc) == LibnxNvidiaError_Timeout);
}

/* n: the caller's count, as the driver writes *a too. */
static Result kick_ask(u32 fd, uint32_t request, KickArg *a, const nvioctl_gpfifo_entry *entries,
                       u32 n)
{
    return nvIoctl2(fd, _NV_IOWR(0x48, request, *a), a, entries, n * sizeof(*entries));
}

/* The driver answered "not now" (rc, in *a) to the request `first`: asks
   until it takes it or has had its two seconds. The clock runs on while the
   console sleeps, so it has to have been asked this often, too. */
#define KICK_ASKED_LEAST 2000u
static Result kick_retry(u32 fd, KickArg *a, const KickArg *first,
                         const nvioctl_gpfifo_entry *entries, Result rc)
{
    const Result rc0 = rc;
    const uint32_t status0 = a->flags;
    const uint64_t start = armGetSystemTick(), patience = armNsToTicks(2000000000);
    uint64_t ticks;
    uint32_t asked = 0;
    do {
        svcSleepThread(100000); /* before each repeat, as the SDK has it */
        if (g_kick_again == KICK_RETRY) {
            a->flags = first->flags; /* the rest stays as the driver left it */
        } else {
            *a = *first;
        }
        rc = kick_ask(fd, g_kick_again, a, entries, first->num_entries);
        if (++asked == 1 && g_kick_again == KICK_RETRY && R_FAILED(rc) &&
            a->flags == first->flags && !kick_busy(rc, a->flags)) {
            /* An untouched argument: the driver does not know that request. */
            g_kick_again = KICK_SUBMIT;
            *a = *first;
            rc = kick_ask(fd, KICK_SUBMIT, a, entries, first->num_entries);
        }
        ticks = armGetSystemTick() - start;
    } while (kick_busy(rc, a->flags) && (ticks < patience || asked < KICK_ASKED_LEAST));
    g_kick_busy_ticks += ticks;
    const uint32_t n = ++g_kick_busy;
    const bool taken = R_SUCCEEDED(rc) && (a->flags < 1 || a->flags > 3);
    if (!taken || n <= 4 || !(n & (n - 1))) {
        O2N_INFO("NVN: the GPU driver was busy for a submission (0x%x, flags word %u; %u entries, "
                 "flags 0x%x): %s after %u more requests (0x%x), %lu us (0x%x, flags word %u); so "
                 "far %u such, %lu ms, %u parts of %u entries",
                 rc0, status0, first->num_entries, first->flags, taken ? "taken" : "not taken",
                 asked, g_kick_again, LU(armTicksToNs(ticks) / 1000ull), rc, a->flags,
                 n, LU(armTicksToNs(g_kick_busy_ticks) / 1000000ull), g_kick_parts, KICK_ENTRIES);
    }
    /* Still busy: Timeout, as for the result Busy libnx would ask on for
       ever. */
    return !taken && kick_busy(rc, a->flags)
               ? MAKERESULT(Module_LibnxNvidia, LibnxNvidiaError_Timeout)
               : rc;
}

Result __wrap_nvioctlChannel_KickoffPb(u32 fd, nvioctl_gpfifo_entry *entries, u32 num_entries,
                                       u32 flags, nvioctl_fence *fence_inout)
{
    const KickArg first = {(u64)(uintptr_t)entries, num_entries, flags, *fence_inout};
    KickArg a = first;
    Result rc = kick_ask(fd, KICK_SUBMIT, &a, entries, num_entries);
    if (kick_busy(rc, a.flags)) {
        rc = kick_retry(fd, &a, &first, entries, rc);
    }
    if (R_SUCCEEDED(rc) && a.flags != 1) {
        *fence_inout = a.fence;
        return rc;
    }
    if (R_SUCCEEDED(rc)) { /* taken, yet failed; deko3d only looks whether it did */
        rc = MAKERESULT(Module_LibnxNvidia, LibnxNvidiaError_InsufficientMemory);
    }
    g_refused.rc = rc;
    g_refused.status = a.flags;
    g_refused.entries = num_entries;
    g_refused.flags = flags;
    g_refused.n++;
    return rc;
}

/* libnx collects a channel's entries until deko3d flushes, or up to 2040.
   The driver takes them only when all fit into its own queue of 2048, so for
   a full 2041 it has to wait until the GPU has fetched nearly all before,
   and the GPU runs dry meanwhile. With gpu_kick_split they go in parts of
   KICK_ENTRIES, each while the GPU still has work. But never while a fence
   increment waits to go with them (fence_incr): it is counted before the
   entry with its command, and would be handed over without that. */
extern __typeof__(nvGpuChannelAppendEntry) __real_nvGpuChannelAppendEntry; /* libnx's */

Result __wrap_nvGpuChannelAppendEntry(NvGpuChannel *chan, iova_t cmds, size_t count, u32 flags,
                                      u32 threshold)
{
    const bool full = chan->num_entries >= KICK_ENTRIES;
    Result rc = 0;
    if (g_kick_split && full && !chan->fence_incr) {
        rc = nvGpuChannelKickoff(chan);
        g_kick_parts += R_SUCCEEDED(rc);
    }
    return R_FAILED(rc) ? rc : __real_nvGpuChannelAppendEntry(chan, cmds, count, flags, threshold);
}

/* The last submission the driver refused, if the log has not had it. */
static void refused_log(void)
{
    static uint32_t told; /* how many there were at the last line */
    const uint32_t n = g_refused.n;
    if (n == told || (told >= 4 && (n & (n - 1)))) {
        return;
    }
    told = n;
    const Result rc = g_refused.rc;
    O2N_ERR("NVN: a command submission was refused by the GPU driver: result 0x%x (module %u, "
            "description %u), flags word %u, %u entries, flags 0x%x; that makes %u so far",
            rc, R_MODULE(rc), R_DESCRIPTION(rc), g_refused.status, g_refused.entries,
            g_refused.flags, n);
}

/* A guard was hit; call: what it was around. */
static void guard_log(const char *call)
{
    const Result rc = g_caught.last;
    if (g_caught.wanted) {
        g_caught.wanted_hits++;
        O2N_INFO("deko3d: error 0x%x (deko3d result %u) in %s, which the self-test asked for: no "
                 "GPU error",
                 rc, R_DESCRIPTION(rc), call);
        return;
    }
    const uint32_t hits = ++g_caught.hits;
    if (hits <= 16 || !(hits & (hits - 1))) {
        O2N_ERR("deko3d: error 0x%x, by its own count result %u, during %s: that is given up and "
                "the service goes on (number %u)",
                rc, R_DESCRIPTION(rc), call, hits);
    }
    refused_log();
}

/* For the reports about a GPU error (gpu_error_report, gpu_channel_log). */
static uint64_t g_ring_rec_lo[NVN_MAX_QUEUES]; /* the open list's records come after this one */
static uint32_t g_fault_reporting; /* one is being written; atomic, for any thread */
static uint64_t g_fault_addr;      /* of the last page fault, */
static bool g_fault_addr_set;      /* if there was one */

/* Where deko3d 0.5.0's Queue has its libnx channel. */
#define DK_QUEUE_CHANNEL_OFFSET 0x18

/* Whether the channel of dq has an error. The event stays signalled, for
   deko3d, which looks at it only once a kickoff fails. */
static bool gpu_channel_signalled(DkQueue dq)
{
    const NvGpuChannel *ch = (const NvGpuChannel *)((uint8_t *)dq + DK_QUEUE_CHANNEL_OFFSET);
    const Handle event = ch->base.has_init ? ch->error_event.revent : 0;
    return event && svcWaitSynchronizationSingle(event, 0) == 0;
}

/* Waits until the GPU is past f, a fence of queue dq. With a channel that
   failed it never comes there, and an endless wait would keep the service
   thread from telling so: hence slices, with a look at the queue between
   them. A queue that is only slow gets all the time it needs, and a line in
   the log. */
static void fence_wait(DkQueue dq, DkFence *f)
{
    enum { SLICE_NS = 100000000, TOLD_AT = 50 }; /* 5 s */
    for (uint32_t slices = 1; dkFenceWait(f, SLICE_NS) == DkResult_Timeout; slices++) {
        if (dkQueueIsInErrorState(dq) || gpu_channel_signalled(dq)) {
            ONCE("NVN: a wait for the GPU ends without it, as that queue's channel has failed");
            gpu_error_report(); /* or gpu_error_poll at the queue's next submit */
            return;
        }
        if (slices == TOLD_AT) {
            ONCE("NVN: the GPU did not get to a fence in 5 s, though its channel has no error: it "
                 "is waited for further");
        }
    }
}

/* --- checks of the linked deko3d ------------------------------------------------------ */

/* dkCmdBufClear of deko3d 0.5.0 forgets all chunks of a command buffer's
   control memory but the newest; third_party/deko3d has the fix. Fills and
   clears one three times, with 256 fence waits (more than one 1 KiB chunk;
   nothing is submitted): only the first time may take memory. */
static void dk_clear_check(DkDevice dev)
{
    DkCmdBufMaker mk;
    dkCmdBufMakerDefaults(&mk, dev);
    DkCmdBuf cb = dkCmdBufCreate(&mk);
    if (!cb) {
        O2N_ERR("NVN: no command buffer, so clearing one was not checked");
        return;
    }
    DkFence fence;
    memset(&fence, 0, sizeof(fence));
    uint64_t after_first = 0;
    for (uint32_t i = 1; i <= 3 * 256; i++) {
        dkCmdBufWaitFence(cb, &fence);
        if (i % 256 == 0) {
            dkCmdBufClear(cb);
        }
        if (i == 256) {
            after_first = __atomic_load_n(&g_dk_allocs, __ATOMIC_RELAXED);
        }
    }
    const uint64_t more = __atomic_load_n(&g_dk_allocs, __ATOMIC_RELAXED) - after_first;
    dkCmdBufDestroy(cb);
    if (!more) {
        O2N_INFO("NVN: a cleared command buffer uses its control memory again, as it should");
    } else {
        O2N_ERR("NVN: a cleared command buffer does NOT use its control memory again: %lu chunks "
                "were allocated anew (this deko3d lacks the fix in third_party/deko3d, and the "
                "runtime heap will slowly fill)",
                LU(more));
    }
}

/* deko3d 0.5.0 gives the GPU a zcull layer size of 0x10000 for an 8192x8192
   depth target. That method has 16 bits, and the error stops the channel.
   third_party/deko3d puts that right (o2n_dk_extra.cpp). Asks deko3d's own
   function, a method of the device object: size (3 words), image size, layer
   size, zeta type, total. */
void _ZN2dk6detail6Device20calcZcullStorageInfoERNS0_16ZcullStorageInfoEjjj13DkImageFormat8DkMsMode(
    DkDevice dev, uint32_t *info, uint32_t width, uint32_t height, uint32_t depth,
    DkImageFormat format, DkMsMode ms);

static void dk_zcull_check(DkDevice dev)
{
    uint32_t info[7] = {0};
    _ZN2dk6detail6Device20calcZcullStorageInfoERNS0_16ZcullStorageInfoEjjj13DkImageFormat8DkMsMode(
        dev, info, 8192, 8192, 1, DkImageFormat_ZF32, DkMsMode_1x);
    const uint32_t image = info[3], layer = info[4];
    if (layer <= 0xFFFFu) {
        O2N_INFO("NVN: zcull sizes are right (for a depth target of 8192x8192: layer 0x%x, image "
                 "size word 0x%x)",
                 layer, image << 16);
    } else {
        O2N_ERR("NVN: zcull sizes are WRONG: layer 0x%x for a depth target of 8192x8192 (this "
                "deko3d lacks the fix in third_party/deko3d, and the GPU stops when such a target "
                "is bound)",
                layer);
    }
}

/* --- deko3d memory blocks --------------------------------------------------------------- */

/* Set once the GPU driver has no memory left for this process and the game is
   being stopped (o2n_nv_out_of_memory). */
static bool g_driver_full;

/* Whether that is so: the driver is asked for nothing more. Any thread. */
static bool driver_full(void)
{
    return __atomic_load_n(&g_driver_full, __ATOMIC_ACQUIRE);
}

/* gpu_pool_premap (below). */
static bool g_premap_on;
static bool g_premap_making; /* a block is made ahead: it may fail */

/* Asks deko3d for the block. NULL: it raised an error, which says why itself
   (no memory is one, too). */
static __attribute__((noinline)) DkMemBlock memblock_ask(const DkMemBlockMaker *mk)
{
    NvnGuard guard;
    if (GUARD_TRY(&guard)) {
        guard_log("dkMemBlockCreate");
        return NULL;
    }
    const DkMemBlock got = dkMemBlockCreate(mk);
    GUARD_END(&guard);
    return got;
}

/* dkMemBlockCreate, but NULL for a failure, as its prototype has it. For the
   address space list: the slot of the pool it is for (0: none), and who
   asked. */
static __attribute__((noinline)) DkMemBlock memblock_make(const DkMemBlockMaker *mk, uint32_t pool,
                                                          uint64_t ra)
{
    if (driver_full()) {
        return NULL;
    }
    if (mk->size & (DK_MEMBLOCK_ALIGNMENT - 1)) {
        /* A release build of deko3d would only say "failed". */
        char who[64];
        o2n_gate_describe(ra, who, sizeof(who));
        O2N_ERR("NVN: refused a memory block of 0x%x bytes, as blocks are made of whole pages; the "
                "caller is %s",
                mk->size, who);
        return NULL;
    }
    DkMemBlock mb = memblock_ask(mk);
    /* Giving up blocks made ahead that nobody has used yet may leave room. */
    if (!mb && !g_premap_making && early_trim(0, 0)) {
        mb = memblock_ask(mk);
    }
    if (mb) {
        o2n_nvn_space_note(O2N_SPACE_BLOCK, pool, dkMemBlockGetGpuAddr(mb), dkMemBlockGetSize(mb),
                           ra);
        return mb;
    }
    /* A block made ahead may fail; for any other the game is stopped when it
       is the driver's memory that ran out. */
    if (!g_premap_making && o2n_nv_out_of_memory("a deko3d memory block")) {
        __atomic_store_n(&g_driver_full, true, __ATOMIC_RELEASE);
    } else if (!g_premap_making && !g_caught.wanted &&
               !(mk->flags & (DkMemBlockFlags_Image | DkMemBlockFlags_Code))) {
        /* A pool asks again without Image, and code has a limit of its own. */
        o2n_budget_refused();
        o2n_nvn_space_explain(mk->storage, mk->size);
    }
    return NULL;
}

/* The three ways in are not inlined: the return address names the caller. */
static __attribute__((noinline)) DkMemBlock memblock_create(const DkMemBlockMaker *mk)
{
    return memblock_make(mk, 0, (uint64_t)(uintptr_t)__builtin_return_address(0));
}

__attribute__((noinline)) DkMemBlock o2n_nvn_memblock(const DkMemBlockMaker *mk)
{
    return memblock_make(mk, 0, (uint64_t)(uintptr_t)__builtin_return_address(0));
}

/* Over memory of the pool in this slot. */
static __attribute__((noinline)) DkMemBlock memblock_for_pool(const DkMemBlockMaker *mk,
                                                              uint32_t slot)
{
    return memblock_make(mk, slot, (uint64_t)(uintptr_t)__builtin_return_address(0));
}

/* For a memory block of at least this many bytes. */
static DkMemBlockMaker block_maker(uint32_t bytes, uint32_t flags)
{
    const uint32_t rest = DK_MEMBLOCK_ALIGNMENT - 1;
    DkMemBlockMaker maker;
    dkMemBlockMakerDefaults(&maker, g_nvn.dev, (bytes + rest) & ~rest);
    maker.flags = flags;
    return maker;
}

/* Frees a block, if there is one, and forgets it. */
static void block_free(DkMemBlock *mb)
{
    if (*mb) {
        dkMemBlockDestroy(*mb);
        *mb = NULL;
    }
}

/* dkQueueCreate for a queue of the runtime's own, but NULL for a failure:
   deko3d tells of one through diagAbortWithResult. what names the guard. */
static __attribute__((noinline)) DkQueue queue_try(const DkQueueMaker *maker, const char *what)
{
    NvnGuard guard;
    if (GUARD_TRY(&guard)) {
        guard_log(what);
        return NULL;
    }
    const DkQueue made = dkQueueCreate(maker);
    GUARD_END(&guard);
    return made;
}

/* The end of such a queue, if there is one, and of its command buffer. */
static void queue_drop(DkQueue *q, DkCmdBuf *cb)
{
    if (*q) {
        dkQueueDestroy(*q);
        *q = NULL;
    }
    if (*cb) {
        dkCmdBufDestroy(*cb);
        *cb = NULL;
    }
}
