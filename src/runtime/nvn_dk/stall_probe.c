/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- the stall probe ---------------------------------------------------------
 *
 * With diagnostics: a queue made with the device that nothing uses, so that
 * the run watchdog can find out what a stalled GPU still does. Its report
 * reads each list's progress slot, which is in memory the GPU caches: until a
 * later flush on the GPU a finished list can read "not passed", so the report
 * cannot tell a GPU that stopped inside a list from one that never began it
 * or runs nothing at all. */
static struct {
    DkQueue q;   /* NULL without diagnostics, or if it could not be made */
    bool probed; /* on this device: once is enough */
} g_stall_probe;

static void probe_queue_make(void)
{
    if (g_stall_probe.q || !g_o2n_gfx.diagnostics) {
        return;
    }
    g_stall_probe.q = copy_queue_make("dkQueueCreate (stall probe queue)");
    if (!g_stall_probe.q) {
        O2N_ERR("NVN: there is no stall probe queue: a report of a GPU stall cannot say whether "
                "the GPU still runs other queues");
    }
}

/* The queues the runtime has on the device for itself: made with it as far as
   they have to be there before a stall, and gone before it goes. */
static void own_queues(bool device_up)
{
    if (device_up) {
        probe_queue_make();
        return;
    }
    const DkQueue probe = g_stall_probe.q;
    g_stall_probe.q = NULL; /* first: the watchdog's thread may look */
    g_stall_probe.probed = false;
    if (probe) {
        dkQueueDestroy(probe);
    }
    texel_drop();
}

/* What the GPU driver says of the queue's last submission. */
static void stall_driver_log(uint32_t qi)
{
    const DkQueue dq = g_nvn.queues[qi].q;
    if (!dq) {
        return;
    }
    const NvGpuChannel *ch = (NvGpuChannel *)((uint8_t *)dq + DK_QUEUE_CHANNEL_OFFSET);
    if (!ch->base.has_init || !ch->base.fd) {
        return;
    }
    NvFence f = ch->fence;
    const Result rc = nvFenceWait(&f, 0);
    const char *state = "not known";
    if (R_SUCCEEDED(rc)) {
        state = "done";
    } else if (rc == MAKERESULT(Module_LibnxNvidia, LibnxNvidiaError_Timeout)) {
        state = "not done";
    }
    O2N_ERR("NVN: stall probe: queue %u: the driver was asked about its newest work (syncpoint %u "
            "at %u): %s (0x%x)",
            qi + 1, f.id, f.value, state, rc);
}

/* A fence with a cache flush on the probe queue, which tells whether the GPU
   does any work. */
static void stall_flush(void)
{
    DkFence done;
    O2N_ERR("NVN: stall probe: a fence with a cache flush goes out on a queue of the runtime's own "
            "(without a line on how it ended, the driver or deko3d did not take it)");
    o2n_logfile_pump(); /* on the card before the flush, which may not return */
    const uint64_t sent = armGetSystemTick();
    dkQueueSignalFence(g_stall_probe.q, &done, true);
    dkQueueFlush(g_stall_probe.q);
    const DkResult answer = dkFenceWait(&done, 2000000000ll);
    const unsigned long us = (unsigned long)(armTicksToNs(armGetSystemTick() - sent) / 1000);
    if (answer == DkResult_Success) {
        O2N_ERR("NVN: stall probe: other queues still run, as the GPU did a fence with a cache "
                "flush on the runtime's own in %lu us: the stalled queue waits for something, or "
                "its work can be put aside",
                us);
        return;
    }
    O2N_ERR("NVN: stall probe: a fence on a queue the game does not use had no answer after "
            "%lu us (result %d), so the GPU does no work at all: that of the stalled queue "
            "occupies it",
            us, (int)answer);
}

/* How far a queue came, before the flush and now. */
static void stall_compare_log(uint32_t qi, int before)
{
    const QueueCome come = queue_come(qi);
    if (come.made) {
        O2N_ERR("NVN: stall probe: queue %u: of its lists the GPU had passed number %d when "
                "the flush began and %d when it was over; %u were made, and the last may never "
                "have been sent",
                qi + 1, before, come.passed, come.made);
    }
}

/* Logs what the driver knows about each queue, then flushes the cache with a
   fence on the probe queue and compares the progress slots from before with
   those from after. */
static void stall_probe(void)
{
    if (g_stall_probe.probed) {
        return;
    }
    g_stall_probe.probed = true;
    /* The error guard is the service thread's. A deko3d error here ends this
       thread, and by this address the log says so. */
    g_stall_tls = armGetTls();
    int passed[NVN_MAX_QUEUES];
    fp_stall_where();
    for (uint32_t qi = 0; qi < NVN_MAX_QUEUES; qi++) {
        const QueueCome come = queue_come(qi);
        passed[qi] = come.passed;
        if (come.made) {
            stall_driver_log(qi);
        }
    }
    if (!g_stall_probe.q) {
        O2N_ERR("NVN: stall probe: there is no queue to probe with, as diagnostics were off");
        return;
    }
    stall_flush();
    for (uint32_t qi = 0; qi < NVN_MAX_QUEUES; qi++) {
        stall_compare_log(qi, passed[qi]);
    }
    fp_stall_where(); /* the frame's timestamps, too, can show only after a flush */
}

/* The thread the run watchdog starts when a device is reported stalled. */
void o2n_nvn_stall_probe(void *arg)
{
    (void)arg;
    stall_probe();
    o2n_logfile_pump(); /* on the card, should nobody else write the log any more */
}

/* The totals the frame trace splits a replay's time by. */
typedef struct {
    uint64_t cpu;                  /* this thread's ticks on a core */
    uint64_t ring;                 /* waits for command memory */
    uint64_t handoff, handoffs;    /* hand-offs to the GPU */
    uint64_t block, blocks;        /* GPU blocks made */
    uint64_t load, loads, reading; /* shader loads, their shader pack reads */
} ReplaySplit;

static ReplaySplit replay_split(void)
{
    ReplaySplit s = {
        .ring = g_ring_use.waited,
        .handoff = g_handed_over.ticks,
        .handoffs = g_handed_over.n,
        .block = g_blk_ticks,
        .blocks = g_nvn_blocks_made,
        .load = g_loads.ticks,
        .loads = g_loads.n,
        .reading = g_loads.read_ticks,
    };
    (void)svcGetInfo(&s.cpu, InfoType_ThreadTickCount, CUR_THREAD_HANDLE, UINT64_MAX);
    return s;
}

static uint64_t gained(uint64_t from, uint64_t to)
{
    return to > from ? to - from : 0;
}

static uint32_t gained_us(uint64_t from, uint64_t to)
{
    return (uint32_t)(armTicksToNs(gained(from, to)) / 1000u);
}

/* The queue slot a call names in a[0], 0 for none. */
static uint32_t call_queue_slot(const NvnCall *c)
{
    const uint32_t slot = (uint32_t)c->a[0];
    return slot <= NVN_MAX_QUEUES ? slot : 0;
}

/* The same as a queue, NULL while it is not open. */
static NvnQueueHost *call_queue(const NvnCall *c)
{
    const uint32_t slot = call_queue_slot(c);
    return slot && g_nvn.queues[slot - 1].q ? &g_nvn.queues[slot - 1] : NULL;
}

/* A submit, and the time it took. */
static uint32_t submit_timed(const NvnCall *c, uint32_t slot, uint32_t *us)
{
    const uint64_t from = armGetSystemTick();
    const uint32_t r = slot ? submit(slot, (uint32_t)c->a[1], c->p[0], (uint32_t)c->a[2]) : k_fail;
    *us = gained_us(from, armGetSystemTick());
    return r;
}

/* NC_SUBMIT, with the replay's time for the frame trace and, while a round
   of it runs, what that time went to. */
static uint32_t call_submit(NvnCall *c)
{
    const bool trace = nvn_ft_active();
    ReplaySplit a = {0};
    if (trace) {
        a = replay_split();
    }
    uint32_t us;
    const uint32_t r = submit_timed(c, call_queue_slot(c), &us);
    nvn_ft_service(NVN_FT_SV_REPLAY, (uint32_t)c->a[1], us);
    if (trace) {
        const ReplaySplit b = replay_split();
        nvn_ft_service(NVN_FT_SV_CPU, gained_us(a.cpu, b.cpu), gained_us(a.ring, b.ring));
        nvn_ft_service(NVN_FT_SV_GPU,
                       NVN_FT_NUS(gained(a.handoffs, b.handoffs), gained_us(a.handoff, b.handoff)),
                       NVN_FT_NUS(gained(a.blocks, b.blocks), gained_us(a.block, b.block)));
        nvn_ft_service(NVN_FT_SV_LOAD,
                       NVN_FT_NUS(gained(a.loads, b.loads), gained_us(a.load, b.load)),
                       gained_us(a.reading, b.reading));
    }
    return r;
}

/* Signals a fence on the queue and sends it. dkQueueSignalFence only writes
   to the queue's own commands, and a CPU wait on a fence that was not sent
   never ends; nvnQueueFlush does nothing here, as every submit flushes. */
static void queue_fence(NvnQueueHost *q, DkFence *f)
{
    l2_wait_list(q);
    dkQueueSignalFence(q->q, f, true);
    queue_flush(q);
}

/* Fences sync i on queue q, and tells the game threads. */
static void sync_fence(NvnQueueHost *q, uint32_t i)
{
    NvnSyncHost *s = &g_nvn.syncs[i];
    queue_fence(q, &s->fence);
    sync_publish(s, fence_point(&s->fence, queue_index(q)));
    __atomic_store_n(&s->state, 1, __ATOMIC_RELEASE);
}

/* The sync of slot number `slot`, NULL for none. */
static NvnSyncHost *call_sync(uint64_t slot)
{
    const uint32_t i = (uint32_t)slot - 1;
    return i < NVN_MAX_SYNCS ? &g_nvn.syncs[i] : NULL;
}

/* NC_QUEUE_FENCE and NC_QUEUE_WAIT: queue a[0], sync a[1]. */
static uint32_t call_queue_fence(NvnCall *c)
{
    NvnQueueHost *const q = call_queue(c);
    NvnSyncHost *const s = call_sync(c->a[1]);
    if (q && s) {
        sync_fence(q, (uint32_t)(s - g_nvn.syncs));
    }
    return 0;
}

static uint32_t call_queue_wait(NvnCall *c)
{
    NvnQueueHost *const q = call_queue(c);
    NvnSyncHost *const s = call_sync(c->a[1]);
    if (q && s && s->state == 1) { /* there is a fence in it */
        dkQueueWaitFence(q->q, &s->fence);
        queue_got_work(q);
    }
    return 0;
}

/* NC_SYNC_SIGNAL: a sync for work the runtime did itself (a movie frame
   written with NC_TEXELS, which waited for the queue): a fence after that
   copy, on the same queue. */
static uint32_t call_sync_signal(NvnCall *c)
{
    NvnQueueHost *const q = first_queue();
    NvnSyncHost *const s = call_sync(c->a[0]);
    if (!q || !s) {
        return k_fail;
    }
    sync_fence(q, (uint32_t)(s - g_nvn.syncs));
    return 0;
}

/* NC_SYNC_FINI: nvnSyncFinalize, queued after the work that names the sync. */
static uint32_t call_sync_fini(NvnCall *c)
{
    const uint64_t slot = c->a[0];
    if (!slot || slot > NVN_MAX_SYNCS) {
        return k_fail;
    }
    __atomic_store_n(&g_nvn.syncs[slot - 1].used, 0, __ATOMIC_RELEASE);
    return 0;
}

/* NC_QUEUE_FINISH: a[1] 0 fences the queue; then, as with 1, one slice of the
   wait. 1: the GPU has not passed it yet, the caller asks again. */
static uint32_t call_finish(NvnCall *c)
{
    NvnQueueHost *const q = call_queue(c);
    if (!q) {
        return 0;
    }
    static DkFence finish[NVN_MAX_QUEUES]; /* the newest of each queue */
    DkFence *const f = &finish[queue_index(q)];
    if (!c->a[1]) {
        queue_fence(q, f);
    }
    return !reports_first(dkFenceWait(f, (int64_t)NVN_WAIT_SLICE_NS) == DkResult_Success);
}

/* NC_SYNC_POLL in its turn. */
static uint32_t call_sync_poll(NvnCall *c)
{
    const uint64_t given = c->a[1];
    /* One that let later work go first (sync_wait_defer) was waiting then,
       too. */
    const uint64_t ns = given && g_req.deferred ? request_time_left(given) : given;
    const uint32_t answer = sync_poll(c, ns);
    (void)reports_first(answer == NVN_SYNC_ALREADY_SIGNALED);
    return answer;
}

/* NC_POOL_BLOCK: a[1] says what is asked for pool slot a[0]. */
static uint32_t call_pool(NvnCall *c)
{
    const uint32_t slot = (uint32_t)c->a[0];
    const bool valid = slot && slot <= NVN_MAX_POOLS;
    switch (c->a[1]) {
    case 2: /* nvnMemoryPoolInitialize: memory never written goes back */
        if (valid) {
            gb_give_pool(slot, &g_nvn.pools[slot - 1]);
        }
        return 0;
    case 3: /* gpu_pool_premap: a block ahead of time, if the budget has room */
        if (valid) {
            pool_premap(slot);
        }
        return 0;
    default: /* 0: its block now; else the block goes away */
        return c->a[1] ? pool_close(slot) : pool_ready(slot);
    }
}

static uint32_t call_vmap(NvnCall *c)
{
    const uint32_t slot = (uint32_t)c->a[0];
    if (!slot || slot > NVN_MAX_POOLS) {
        return k_fail;
    }
    (void)pool_ready(slot); /* the range; none if page mapping failed its test */
    return o2n_nvn_vmap(slot, c->p[0], (uint32_t)c->a[1]);
}

static uint32_t call_range(NvnCall *c)
{
    const PoolPart part = {(uint32_t)c->a[0], c->a[1], c->a[2]};
    uint64_t gpu = pool_part_gpu(part, (c->a[4] & NVN_RANGE_DATA) != 0);
    if (!gpu && (c->a[4] & NVN_RANGE_STANDIN)) {
        gpu = standin_gpu(part);
    }
    c->a[3] = gpu;
    return gpu ? 0 : k_fail;
}

/* NC_PROG_BLOCK: a[0] is the block of program slots the game needs next. */
static uint32_t call_prog_block(NvnCall *c)
{
    const uint32_t i = (uint32_t)c->a[0];
    if (i >= NVN_PROG_BLOCKS || g_nvn.prog[i]) {
        return 0;
    }
    NvnProgHost *block = calloc(NVN_PROG_BLOCK, sizeof(*block));
    if (!block) {
        return k_fail;
    }
    __atomic_store_n(&g_nvn.prog[i], block, __ATOMIC_RELEASE);
    return 0;
}

/* NC_PROG_FREE. The code of its shaders stays in its block. A queue may still
   have the program bound, so its slot is free only once this ran. */
static void prog_free(NvnProgHost *p)
{
    prog_unload(p);
    p->tries = 0;
    g_prog_gen++; /* queues that remember it look it up again */
    __atomic_store_n(&p->used, 0, __ATOMIC_RELEASE);
}

/* NC_SHADER_POOL: the shaders found in a pool, a[0] of them at p[0]. The game
   has not set them (yet), so unlike for NC_SHADER_SEEN none is prefetched.
   a[2] gets how much memory of the pool in slot a[1] that gave back. */
static uint32_t call_shader_pool(NvnCall *c)
{
    static const NvnPoolHost none; /* of which nothing goes back */
    const uint64_t slot = c->a[1];
    const NvnPoolHost *const pool = slot && slot <= NVN_MAX_POOLS ? &g_nvn.pools[slot - 1] : &none;
    const uint64_t dropped = pool->back.dropped;
    const NvnPrekey *s = c->p[0];
    for (uint64_t left = s ? c->a[0] : 0; left; left--, s++) {
        if (c1_keep(s)) {
            shader_seen(s->cpu, s->ncode);
        }
    }
    c->a[2] = pool->back.dropped - dropped;
    return 0;
}

/* NC_GUARD_TEST: a block with storage off a page boundary. libnx's
   nvMapCreate refuses that before any system call and deko3d reports it with
   diagAbortWithResult, which a guard that works turns into NULL. */
static uint32_t call_guard_test(NvnCall *c)
{
    (void)c;
    static _Alignas(0x1000) uint8_t storage[0x2000];
    if (!g_nvn.dev) {
        return k_fail;
    }
    DkMemBlockMaker crooked = block_maker(0x1000, MEM_COMMON);
    crooked.storage = storage + 0x10;
    const uint32_t before = g_caught.wanted_hits;
    g_caught.wanted = true;
    DkMemBlock made = memblock_create(&crooked);
    g_caught.wanted = false;
    const bool caught = !made && g_caught.wanted_hits - before == 1;
    block_free(&made);
    return caught ? 0 : k_fail;
}

/* What call c may have to wait for before it runs. */
static void call_order(const NvnCall *c)
{
    sync_ahead_settle(c);
    /* A texture set-up goes ahead of the GPU unless it gives pages under the
       frame's draws another kind. */
    if (__atomic_load_n(&g_nvn_fa.pending, __ATOMIC_RELAXED) &&
        (c->op == NC_TEX_INIT ? tex_rekinds(c->p[0]) : frame_ahead_holds(c))) {
        frame_ahead_settle(c->op);
    }
    if (g_serial.mode == SERIAL_CALLS && g_serial.lists_sent) {
        /* gpu_serialize = calls: all but the calls that make up a frame. */
        const uint32_t frame = 1u << NC_SUBMIT | 1u << NC_QUEUE_FENCE | 1u << NC_QUEUE_WAIT |
                               1u << NC_QUEUE_FINISH | 1u << NC_SYNC_POLL | 1u << NC_PRESENT;
        if (c->op >= 32 || !(frame >> c->op & 1)) {
            serialize_wait();
        }
    }
    pp_before(c);
}

static uint32_t call_present(NvnCall *c)
{
    return present_run(c);
}

/* NC_TEX_FINI: nvnTextureFinalize, queued like it. Commands recorded before
   may still be submitted, so tex_fini keeps the image for them. */
static uint32_t call_tex_fini(NvnCall *c)
{
    return tex_fini((uint32_t)c->a[0]) ? 0 : k_fail;
}

static uint32_t call_prog_free(NvnCall *c)
{
    NvnProgHost *const p = nvn_prog_host((uint32_t)c->a[0]);
    if (p) {
        prog_free(p);
    }
    return 0;
}

/* The game has set shader a[3]: its code is at a[0], a[1] bytes with the
   constants from +a[2] on. With a[4] that memory can go back. */
static uint32_t call_shader_seen(NvnCall *c)
{
    const NvnPrekey s = {.cpu = c->a[0], .ncode = (uint32_t)c->a[1], .c1a = (uint32_t)c->a[2],
                         .key = c->a[3]};
    if (c1_keep(&s) && c->a[4]) {
        shader_seen(s.cpu, s.ncode);
    }
    shader_registered(s.key);
    return 0;
}

static uint32_t call_device(NvnCall *c)
{
    return g_nvn.device_up || device_make((uint32_t)c->a[0], (uint32_t)c->a[1]) ? 0 : k_fail;
}

static uint32_t call_device_reset(NvnCall *c)
{
    (void)c;
    return device_close() ? 0 : k_fail;
}

static uint32_t call_queue_init(NvnCall *c)
{
    const uint32_t slot = call_queue_slot(c);
    return slot ? queue_init(slot, (uint32_t)c->a[1]) : k_fail;
}

static uint32_t call_queue_fini(NvnCall *c)
{
    const uint32_t slot = call_queue_slot(c);
    return slot ? queue_fini(slot) : k_fail;
}

static bool call_names_window(const NvnCall *c)
{
    return c->a[0] && c->a[0] <= NVN_MAX_WINDOWS;
}

static uint32_t call_win_init(NvnCall *c)
{
    return call_names_window(c) ? win_init((uint32_t)c->a[0]) : k_fail;
}

static uint32_t call_win_fini(NvnCall *c)
{
    return call_names_window(c) ? win_fini((uint32_t)c->a[0]) : k_fail;
}

/* What runs each call of nvn.c's (NC_*), on the service thread. */
static uint32_t (*const k_calls[])(NvnCall *) = {
    [NC_DEVICE] = call_device,
    [NC_DEVICE_RESET] = call_device_reset,
    [NC_QUEUE_INIT] = call_queue_init,
    [NC_QUEUE_FINI] = call_queue_fini,
    [NC_WIN_INIT] = call_win_init,
    [NC_WIN_FINI] = call_win_fini,
    [NC_SUBMIT] = call_submit,
    [NC_PRESENT] = call_present,
    [NC_QUEUE_FENCE] = call_queue_fence,
    [NC_QUEUE_WAIT] = call_queue_wait,
    [NC_QUEUE_FINISH] = call_finish,
    [NC_SYNC_POLL] = call_sync_poll,
    [NC_SYNC_SIGNAL] = call_sync_signal,
    [NC_SYNC_FINI] = call_sync_fini,
    [NC_TEX_INIT] = tex_init,
    [NC_TEX_FINI] = call_tex_fini,
    [NC_TEXELS] = call_texels,
    [NC_SAMPLER_DESC] = sampler_desc,
    [NC_POOL_BLOCK] = call_pool,
    [NC_VMAP] = call_vmap,
    [NC_RANGE] = call_range,
    [NC_PROG_BLOCK] = call_prog_block,
    [NC_PROG_FREE] = call_prog_free,
    [NC_SHADER_SEEN] = call_shader_seen,
    [NC_SHADER_POOL] = call_shader_pool,
    [NC_GUARD_TEST] = call_guard_test,
};

/* One NVN service call. */
static void service_call(NvnCall *c)
{
    enum { KINDS = sizeof(k_calls) / sizeof(k_calls[0]) };
    call_order(c);
    if (c->op < KINDS && k_calls[c->op]) {
        c->result = k_calls[c->op](c);
    } else {
        O2N_ERR("NVN: the service thread has no call %u", c->op);
        c->result = k_fail;
    }
}
