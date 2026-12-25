/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- the run watchdog's questions (boot.c). It asks from its own thread and
   reads the rings without a lock: in a hang the service thread stands at a
   fence and sends nothing, so no submit would see the error. */

/* For the watchdog, which calls it twice a second. Counts, for the worst
   queue, how many calls in a row found the newest list sent but not finished
   and no other list finished either. It counts calls because the clock also
   runs while the console sleeps or shows the HOME menu, and that is no
   stall. */
uint32_t o2n_nvn_gpu_stall_ticks(void)
{
    static struct {
        uint32_t passed, ticks;
    } seen[NVN_MAX_QUEUES];
    uint32_t most = 0;
    for (uint32_t qi = 0; qi < NVN_MAX_QUEUES; qi++) {
        const QueueRing *const r = &g_rings[qi];
        const uint32_t seq = __atomic_load_n(&r->seq, __ATOMIC_ACQUIRE);
        const uint32_t passed = newest_passed(r, seq);
        /* A newest list without a report slot is not known to be waited for. */
        const bool waits = seq && list_passed(r, seq - 1) == 0;
        if (waits && passed == seen[qi].passed) {
            seen[qi].ticks++;
        } else {
            seen[qi].passed = passed;
            seen[qi].ticks = 0;
        }
        most = seen[qi].ticks > most ? seen[qi].ticks : most;
    }
    return most;
}

/* For the heartbeat line: with gpu_marks the last mark the GPU passed and the
   work after it, then each queue's newest passed list and its lists sent. */
void o2n_nvn_gpu_brief(char *out, size_t n)
{
    Text t = text_in(out, n);
    uint32_t s;
    if (mk_passed(&s)) {
        const struct MkSlot *m = &g_mk.w[s % MK_N];
        text_add(&t, "mark %u of %u passed (", s, g_mk.next);
        if (m->at) {
            text_add(&t, "present step %u); ", m->at);
        } else {
            text_add(&t, "queue %u: %s %016lx %016lx", m->q + 1u, m->a ? "draw" : "dispatch",
                     UL(m->a), UL(m->b));
            if (m->g) {
                text_add(&t, ", geometry %016lx", UL(m->g));
            }
            text_add(&t, ", %u x %u", m->count, m->inst);
            const uint32_t *w = m->ind ? (const uint32_t *)gpu_cpu_any(m->ind, 16) : NULL;
            if (w) {
                text_add(&t, ", indirect %08x %08x %08x %08x", w[0], w[1], w[2], w[3]);
            } else if (m->ind) {
                text_add(&t, ", indirect not readable");
            }
            text_add(&t, "); ");
        }
    }
    for (uint32_t qi = 0; qi < NVN_MAX_QUEUES; qi++) {
        const uint32_t seq = __atomic_load_n(&g_rings[qi].seq, __ATOMIC_ACQUIRE);
        if (seq) {
            text_add(&t, "q%u %d/%u ", qi + 1, (int)newest_passed(&g_rings[qi], seq), seq);
        }
    }
}

/* channel_error of a queue that has sent work; -1 for any other. */
static int sent_error(uint32_t qi)
{
    return g_rings[qi].seq ? channel_error(qi) : -1;
}

/* For the heartbeat too: each queue's channel error ("q1 none q2 error 1": a
   page fault on queue 2's channel). */
void o2n_nvn_channel_brief(char *out, size_t n)
{
    Text t = text_in(out, n);
    for (uint32_t qi = 0; qi < NVN_MAX_QUEUES; qi++) {
        const int e = sent_error(qi);
        if (e > 0) {
            text_add(&t, "q%u error %d ", qi + 1, e);
        } else if (e == 0) {
            text_add(&t, "q%u none ", qi + 1);
        }
    }
}

static void event_seen_log(uint32_t qi, bool signal)
{
    const EventNote *const v = signal ? &g_events[qi].signal : &g_events[qi].wait;
    if (!v->gpu) {
        return;
    }
    const uint8_t *word = gpu_cpu_any(v->gpu, 4);
    uint32_t now = 0;
    if (word) {
        armDCacheFlush((void *)(uintptr_t)word, 4);
        memcpy(&now, word, 4);
    }
    const char *how = signal ? (v->mode ? "add" : "write") : (v->mode ? "at least" : "exactly");
    O2N_ERR("NVN: watchdog: queue %u: the newest %s in what it ran (record %lu): %s %u at GPU "
            "0x%lx; found there: %u%s",
            qi + 1, signal ? "signal" : "wait", UL(v->record), how, v->value, UL(v->gpu), now,
            word ? "" : " (no CPU address)");
}

/* The newest record of that kind on queue qi, from record `from` back, that
   the flight recorder still has; 0: none. */
static uint64_t fr_find_back(uint32_t qi, uint64_t from, uint32_t kind)
{
    const uint64_t oldest = from >= FR_N - 1 ? from - (FR_N - 2) : 1;
    for (uint64_t rec = from; rec >= oldest; rec--) {
        uint8_t start[16];
        uint32_t op = 0, size, kept;
        if (fr_get(qi, rec, &op, &size, start, sizeof(start), &kept) && op == kind) {
            return rec;
        }
    }
    return 0;
}

/* The records around the work the GPU stopped at by its marks, and the last
   render-target bind before it. */
static void mark_records_dump(const struct MkSlot *m)
{
    const uint64_t rec = m->rec, around = 24;
    fr_dump_range(m->q, rec > around ? rec - around : 1, rec + around,
                  "near what follows the last mark that the GPU came by", 2 * around + 1, false);
    const uint64_t bind = m->q < FR_QUEUES ? fr_find_back(m->q, rec, OP_RENDER_TARGETS) : 0;
    if (bind) {
        fr_dump_range(m->q, bind, bind, "the last render-target bind before it", 1, false);
    }
}

/* What the driver says of queue qi's channel. */
static void hang_channel(uint32_t qi)
{
    char name[24];
    const int e = sent_error(qi);
    if (e > 0) {
        o2n_snprintf(name, sizeof(name), "watchdog: queue %u", qi + 1);
        gpu_channel_log(name, g_nvn.queues[qi].q);
    } else if (e == 0) {
        O2N_ERR("NVN: watchdog: queue %u: no error on its GPU channel, so the GPU still works "
                "on it or waits",
                qi + 1);
    }
}

static void hang_lists(uint32_t qi)
{
    const QueueRing *const r = &g_rings[qi];
    if (r->seq) {
        O2N_ERR("NVN: watchdog: queue %u has sent %u lists; the newest 16:", qi + 1, r->seq);
        list_table_log(qi, r, false);
    }
}

/* A queue's oldest list not passed is where it stopped, known without
   gpu_marks too. All its records (not only FR_DUMP_MAX): room is made in the
   log ring first. */
static void hang_records(uint32_t qi)
{
    const QueueRing *const r = &g_rings[qi];
    const uint32_t passed = newest_passed(r, r->seq);
    if (qi >= FR_QUEUES || passed == ~0u || passed + 1 >= r->seq || list_passed(r, passed + 1)) {
        return;
    }
    const uint64_t done = r->list_rec[passed % PROG_N];
    o2n_logfile_pump();
    fr_dump_range(qi, done + 1, r->list_rec[(passed + 1) % PROG_N],
                  "the first list that the GPU did not finish", 4096u, false);
}

static void hang_events(uint32_t qi)
{
    event_seen_log(qi, false);
    event_seen_log(qi, true);
}

/* The GPU hangs: all that is known of where, each part for all queues. */
void o2n_nvn_hang_report(void)
{
    static void (*const k_parts[])(uint32_t qi) = {hang_channel, hang_lists, hang_records,
                                                   hang_events};
    for (uint32_t i = 0; i < sizeof(k_parts) / sizeof(k_parts[0]); i++) {
        for (uint32_t qi = 0; qi < NVN_MAX_QUEUES; qi++) {
            k_parts[i](qi);
        }
    }
    mk_report();
    uint32_t s;
    const struct MkSlot *const m = mk_passed(&s) ? &g_mk.w[s % MK_N] : NULL;
    if (m && !m->at) {
        mark_records_dump(m);
    }
}

/* --- the service thread's reports */

/* o2n_nvn_fault_report_wait waits while one is written. */
static void fault_reporting(bool on)
{
    __atomic_store_n(&g_fault_reporting, on, __ATOMIC_RELEASE);
}

static void fault_report_end(void)
{
    mk_report();
    if (g_fault_addr_set) {
        tic_scan_log(g_fault_addr);
    }
    fault_reporting(false);
}

static void queue_channel_log(uint32_t qi)
{
    char who[16];
    snprintf(who, sizeof(who), "queue %u", qi + 1);
    gpu_channel_log(who, g_nvn.queues[qi].q);
}

/* The one report of queue qi, which deko3d holds for failed. */
static void queue_fault_log(uint32_t qi, const struct QueueFault *f)
{
    const uint64_t last = g_nvn.queues[qi].records;
    fault_reporting(true);
    queue_channel_log(qi);
    O2N_ERR("NVN: queue %u: replay came as far as record %lu (op %u); at submit %lu its "
            "channel was found dead (records %lu-%lu had gone out just before)",
            qi + 1, UL(g_rec_index), g_rec_op, UL(f->submit), UL(f->recs[0]), UL(f->recs[1]));
    if (g_cap_on) {
        cap_stop("the GPU channel failed");
    }
    if (!f->submit) { /* fault_seen has not dumped them */
        fr_dump(qi, last > 400 ? last - 400 : 1, last,
                "what was replayed last when the GPU channel was found dead");
    }
    fault_report_end();
}

/* After a deko3d call failed: each queue deko3d holds for failed, once. */
static void gpu_error_report(void)
{
    for (uint32_t qi = 0; qi < NVN_MAX_QUEUES; qi++) {
        const DkQueue dq = g_nvn.queues[qi].q;
        if (dq && !g_fault[qi].logged && dkQueueIsInErrorState(dq)) {
            g_fault[qi].logged = true;
            queue_fault_log(qi, &g_fault[qi]);
        }
    }
}

/* The error event is set at a submit for the first time. Only what was sent
   can have failed, so the records of the submits before this one, and of
   those the ones after the newest list the GPU reported done. */
static void fault_seen(uint32_t qi, const NvnQueueHost *q, struct QueueFault *f)
{
    fault_reporting(true);
    f->submit = q->submits + 1;
    f->recs[0] = f->last[0];
    f->recs[1] = f->last[1];
    O2N_ERR("NVN: queue %u: an error of its GPU channel came to light as submit %lu was to be made "
            "(records %lu-%lu went with the submit before)",
            qi + 1, UL(f->submit), UL(f->recs[0]), UL(f->recs[1]));
    if (g_cap_on) {
        cap_stop("there is an error on the GPU channel");
    }
    queue_channel_log(qi);
    const QueueRing *r = &g_rings[qi];
    const uint64_t sent = f->last[1];
    /* From 2 back: the newest list is this submit's own, not sent yet. */
    const uint32_t back = back_to_passed(r, r->seq, 2, PROG_N), list = r->seq - back;
    const uint64_t done = back ? r->list_rec[list % PROG_N] : 0;
    if (back && done < sent) {
        const uint64_t end = sent - done > FR_FAULT_MAX ? done + FR_FAULT_MAX : sent;
        O2N_ERR("NVN: queue %u: list %u, up to record %lu, is the last the GPU reported as done, "
                "%u lists back; so records %lu-%lu contain what failed%s",
                qi + 1, list, UL(done), back - 1, UL(done + 1), UL(sent),
                end < sent ? " (the first part dumped)" : "");
        O2N_ERR("NVN: queue %u: up to the fault, no submit found the GPU further back than %u "
                "lists (that was submit %lu)",
                qi + 1, f->behind, UL(f->behind_at));
        list_table_log(qi, r, true);
        wlog_dump(qi, done + 1, g_fault_addr);
        fr_dump_range(qi, done + 1, end, "records of the lists the GPU did not report as done; "
                                         "what failed is one of these", FR_FAULT_MAX, true);
    } else {
        if (back) {
            O2N_ERR("NVN: queue %u: all lists sent were reported as done, up to list %u and its "
                    "last record %lu; what failed came later",
                    qi + 1, list, UL(done));
            fr_dump_writes(qi, sent, "what had been submitted last when the GPU channel reported "
                                     "its error");
        } else {
            fr_dump_writes(qi, sent, "the last records submitted before the GPU channel signalled "
                           "its error (no progress report tells which): the GPU is behind, so the "
                           "one that failed is one of them");
        }
        list_table_log(qi, r, true);
        wlog_dump(qi, sent > 4000 ? sent - 4000 : 1, g_fault_addr);
    }
    fault_report_end();
}

/* Before each submit: looks at the channel's error event and leaves it set
   (deko3d reads it only when a kickoff fails), as the first submit that finds
   it says best which work failed. Until then, how far the GPU runs behind. */
static void gpu_error_poll(NvnQueueHost *q, uint64_t rec_lo)
{
    enum { LAG_MOST = 32 };
    const uint32_t qi = (uint32_t)(q - g_nvn.queues);
    struct QueueFault *f = &g_fault[qi];
    if (!f->submit) {
        if (gpu_channel_signalled(q->q)) {
            fault_seen(qi, q, f);
        } else {
            const QueueRing *r = &g_rings[qi];
            const uint32_t back = back_to_passed(r, r->seq, 2, LAG_MOST + 1);
            const uint32_t sent = r->seq ? r->seq - 1 : 0;
            const uint32_t behind = back ? back - 2 : sent < LAG_MOST ? sent : LAG_MOST;
            if (behind > f->behind) {
                f->behind = behind;
                f->behind_at = q->submits;
            }
        }
    }
    f->last[0] = rec_lo;
    f->last[1] = q->records;
}

/* Any thread, before the process ends: gives a report being written up to ms
   to finish. */
void o2n_nvn_fault_report_wait(uint32_t ms)
{
    while (ms && __atomic_load_n(&g_fault_reporting, __ATOMIC_ACQUIRE)) {
        svcSleepThread(10000000ull);
        ms -= ms < 10 ? ms : 10;
    }
}

/* A CPU fault in a service call, back at the guard: the call is over. */
static void service_guard_hit(NvnCall *c)
{
    guard_log(c->op < NC_OPS && k_nc_names[c->op] ? k_nc_names[c->op] : "service call");
    if (c->op == NC_SUBMIT) {
        /* The jump went past list_walk's end: without this every later list
           would be refused as one replayed inside another. */
        g_replaying = false;
        const uint32_t slot = (uint32_t)c->a[0];
        DkQueue dq = slot && slot <= NVN_MAX_QUEUES ? g_nvn.queues[slot - 1].q : NULL;
        const char *const chan = !dq                         ? "is gone"
                                 : dkQueueIsInErrorState(dq) ? "has failed"
                                                             : "is fine";
        O2N_ERR("NVN: ... in queue %u at record %lu (record op %u): the submit ends there, and "
                "what follows is dropped; the GPU channel %s",
                slot, UL(g_rec_index), g_rec_op, chan);
    }
    c->result = k_fail;
    gpu_error_report();
}

/* Every service call comes through here, on the service thread. */
uint32_t o2n_nvn_service(void *arg)
{
    NvnCall *c = arg;
    const uint32_t op = c->op;
    if (op < NC_OPS) {
        g_nc_calls[op]++;
    }
    NvnGuard g;
    if (GUARD_TRY(&g)) {
        service_guard_hit(c);
        return 0;
    }
    const uint64_t start = armGetSystemTick();
    service_call(c);
    if (op < NC_OPS) {
        g_nc_ns[op] += armTicksToNs(armGetSystemTick() - start);
    }
    GUARD_END(&g);
    return 0;
}

/* --- queued queue work (nvn_priv.h NvnPost) --------------------------------------------
 *
 * The queue's head and the entries up to it belong to the game threads that
 * queue; the service thread reads them after an acquire of the head, runs
 * them in order and gives them back with a release of the tail. A request
 * (o2n_gfx_run, o2n_gfx_peek) is a call a game thread stands waiting for: it
 * comes after the work queued before it, unless that work cannot matter to
 * it. All of this runs on the service thread. */

/* The request seen last: its number, the queue's head at that moment (its
   turn comes when the tail gets there) and the time. */
static struct {
    uint32_t seq, head;
    uint64_t tick;
    bool valid;
    bool counted;  /* in g_post_waited */
    bool deferred; /* a sync wait that let later work go first (sync_wait_defer) */
} g_req;

static void req_note(uint32_t seq)
{
    if (g_req.valid && g_req.seq == seq) {
        return;
    }
    g_req.valid = true;
    g_req.seq = seq;
    g_req.counted = g_req.deferred = false;
    g_req.head = __atomic_load_n(&g_nvn_post.head, __ATOMIC_ACQUIRE);
    g_req.tick = armGetSystemTick();
}

/* How long the request has been known here. */
static uint64_t req_age_ns(void)
{
    return armTicksToNs(armGetSystemTick() - g_req.tick);
}

/* The call a peeked request carries, NULL when it is for other code. */
static NvnCall *req_call(uint32_t op, const uint64_t a[2])
{
    const bool ours =
        op == O2N_GFX_OP_RUN && a[0] == (uint64_t)(uintptr_t)o2n_nvn_service;
    return ours ? (NvnCall *)(uintptr_t)a[1] : NULL;
}

/* For a sync wait that could be answered early: its sync, provided the newest
   fence for it was run, or NULL. `posted` counts queued fences only; one that
   sits in a command buffer comes with a submit and is not in it. */
static NvnSyncHost *sync_answerable(const NvnCall *c)
{
    const uint32_t i = (uint32_t)c->a[0] - 1;
    if (c->op != NC_SYNC_POLL || i >= NVN_MAX_SYNCS) {
        return NULL;
    }
    NvnSyncHost *s = &g_nvn.syncs[i];
    return sync_fence_queued(s) || __atomic_load_n(&s->cmd_fenced, __ATOMIC_ACQUIRE) ? NULL : s;
}

/* A timed sync wait whose turn has come while the GPU has not passed the
   fence, with more work queued: that work runs now. Standing in the wait (up
   to NVN_WAIT_SLICE_NS) would keep it from the GPU. The wait gets its answer
   between records (o2n_nvn_serve_early) once the fence has passed or its time
   is up, or in its turn when the queue is empty. gpu_serialize wants every
   call in its turn. */
static bool sync_wait_defer(const NvnCall *c)
{
    if (!c->a[1] || g_serialize ||
        g_nvn_post.tail == __atomic_load_n(&g_nvn_post.head, __ATOMIC_ACQUIRE)) {
        return false;
    }
    NvnSyncHost *s = sync_answerable(c);
    return s && __atomic_load_n(&s->state, __ATOMIC_ACQUIRE) == 1 &&
           dkFenceWait(&s->fence, 0) != DkResult_Success && req_age_ns() < c->a[1];
}

/* Whether the waiting request is to be served now: once the work queued
   before it is done, if it is no sync wait that lets later work go first. */
bool o2n_nvn_request_ready(void)
{
    uint32_t seq;
    uint64_t a[2];
    const uint32_t op = o2n_gfx_peek(a, &seq);
    if (op == O2N_GFX_OP_NONE) {
        return false;
    }
    req_note(seq);
    const bool in_turn = (int32_t)(g_nvn_post.tail - g_req.head) >= 0;
    const NvnCall *const c = in_turn ? req_call(op, a) : NULL;
    const bool defer = c && sync_wait_defer(c);
    if (defer && !g_req.deferred) {
        g_post_deferred++;
        g_req.deferred = true;
        g_req.counted = true; /* the GPU keeps it waiting, not queued work */
    }
    return in_turn && !defer;
}

/* Counts a request that has to wait for queued work, once. */
static void post_note_waiting(void)
{
    uint64_t a[2];
    uint32_t seq;
    const uint32_t op = o2n_gfx_peek(a, &seq);
    if (op == O2N_GFX_OP_NONE) {
        return;
    }
    req_note(seq);
    if (!g_req.counted) {
        const NvnCall *c = req_call(op, a);
        g_req.counted = true;
        g_post_waited[c && c->op < NC_OPS ? c->op : 0]++;
    }
}

/* Runs queued call c; false: it is a present that was set aside instead. With
   gpu_present_wait = game that is so with no image free, or others set aside
   before it. */
static bool post_run(NvnCall *c)
{
    if (c->op == NC_PRESENT && g_nvn_present_game && (pp_any() || !o2n_gfx_image_wait(0)) &&
        pp_add(c)) {
        return false;
    }
    o2n_nvn_service(c);
    return true;
}

/* A fence of sync number `sync` was run: a game thread may wait for that
   (nvn.c sync_wait_here). */
static void sync_fence_done(uint32_t sync)
{
    if (sync - 1 < NVN_MAX_SYNCS) {
        uint32_t *const done = &g_nvn.syncs[sync - 1].done;
        __atomic_add_fetch(done, 1, __ATOMIC_RELEASE);
        svcSignalToAddress(done, SignalType_Signal, 0, -1);
    }
}

/* Runs one piece of queued work: a present that was set aside and has its
   image, or the oldest call. False: there is none. */
bool o2n_nvn_post_step(void)
{
    if (pp_ready()) {
        pp_run();
        return true;
    }
    NvnPost *const post = &g_nvn_post;
    const uint32_t n = post->tail;
    if (__atomic_load_n(&post->head, __ATOMIC_ACQUIRE) == n) {
        return false;
    }
    post_note_waiting();
    NvnPostEntry *const e = &post->e[n % NVN_POST_SLOTS];
    NvnCall c = e->c;
    if (e->need && pp_any()) {
        /* Queued by a thread that has a window texture again before the
           present that frees it ran: that present comes first. */
        pp_flush(e->need);
    }
    if (c.op == NC_SUBMIT) {
        c.p[0] = e->handles; /* in post->ctl, the game's until ctl_tail passes them */
    }
    const bool ran = post_run(&c);
    if (c.op == NC_QUEUE_FENCE) {
        sync_fence_done((uint32_t)c.a[1]);
    }
    /* The entry and its part of ctl have been read. */
    __atomic_store_n(&post->ctl_tail, e->ctl_end, __ATOMIC_RELEASE);
    __atomic_store_n(&post->tail, n + 1, __ATOMIC_RELEASE);
    if (ran && c.op == NC_PRESENT) {
        presents_run_add();
    }
    return true;
}

/* Could the texture that call c sets up change page kinds under draws that
   are still to come? It could if it is a depth or stencil texture, since
   those set the kind of whole pages (rekind in nvn_vpool.c for virtual pools,
   the mapping deko3d makes for others), and the game had another kind of
   depth target there, now finalized, with draws not sent so far. It does not
   if the pages of a virtual pool are of that kind anyway
   (o2n_nvn_vtex_kind_kept), as with a game that recreates its depth targets
   in the same place each frame. The layout is worked out as in tex_init. */
static bool tex_init_rekinds(const NvnCall *c)
{
    const NvnTex *const t = c->p[0];
    const O2nNvnFormat *const f = t ? o2n_nvn_format(t->format) : NULL;
    if (!f) {
        return true; /* not known: careful */
    }
    if (!(f->flags & O2N_FMT_DEPTH)) {
        return false;
    }
    const uint32_t pool = t->pool && t->pool->magic == NVN_POOL_MAGIC ? t->pool->slot : 0;
    DkImageLayout l;
    if (pool - 1 >= NVN_MAX_POOLS || !g_nvn.pools[pool - 1].virt.pool || t->off < 0 ||
        !o2n_nvn_layout(t, &l)) {
        return true;
    }
    uint64_t off = (uint64_t)t->off;
    if (t->cut) {
        /* Without its largest levels: the image starts further in. */
        const uint64_t whole = dkImageLayoutGetSize(&l);
        if (!o2n_nvn_layout_cut(t, &l) || dkImageLayoutGetSize(&l) >= whole) {
            return true;
        }
        off += whole - dkImageLayoutGetSize(&l);
    }
    return !o2n_nvn_vtex_kind_kept(&l, pool, off);
}

/* The same for request seq, looked at every 32 records of a replay: a yes is
   remembered. It stays one while the request waits, since only set-ups and
   MapVirtual change page kinds and no such call is answered before it. */
static bool tex_init_waits(const NvnCall *c, uint32_t seq)
{
    static struct {
        uint32_t seq;
        bool valid;
    } waits;
    if (!waits.valid || waits.seq != seq) {
        if (!tex_init_rekinds(c)) {
            return false;
        }
        waits.valid = true;
        waits.seq = seq;
    }
    return true;
}

/* The early answer to a sync wait; false: not yet. */
static bool sync_early(NvnCall *c, uint32_t seq)
{
    const uint32_t r = sync_poll((uint32_t)c->a[0], 0, c->a[2] != 0);
    if (r == NVN_SYNC_TIMEOUT_EXPIRED && c->a[1]) {
        /* A timed wait goes on, unless it is the one that let later work run
           (sync_wait_defer) and its time is up. */
        const bool let_pass = g_req.valid && g_req.deferred && g_req.seq == seq;
        if (!let_pass || req_age_ns() < c->a[1]) {
            return false;
        }
    }
    if (r == NVN_SYNC_ALREADY_SIGNALED) {
        ts_poll(); /* the reports before it are done, as for NC_SYNC_POLL */
    }
    g_nc_calls[NC_SYNC_POLL]++;
    g_post_early++;
    c->result = r;
    o2n_gfx_serve_done(0);
    return true;
}

/* Lets a waiting request pass the queued work in front of it, where that work
   has no say in the answer. This is tried between records only: after each
   queued call, every 32 records of a long replay, at early lists (list_split)
   and during a present's wait for an image.
   - NC_RANGE and NC_TEX_INIT ask for the address of a pool range or for a
     texture. The block, slot or image made for them cannot appear in commands
     recorded earlier, and as a finalize that is still queued has not freed
     its slot, no slot is reused under a queued draw. Without this a game
     that sends many submits a frame waits long for such calls. Exceptions:
     gpu_serialize, and depth set-ups that change page kinds.
   - NC_SYNC_POLL can be answered as soon as the fences of its sync were run,
     if the answer takes no waiting: the sync has passed, or the caller gave
     no time to wait. */
bool o2n_nvn_serve_early(void)
{
    uint64_t a[2];
    uint32_t seq;
    o2n_nvn_ts_serve();
    NvnCall *const c = req_call(o2n_gfx_peek(a, &seq), a);
    const uint32_t op = c ? c->op : 0;
    switch (op) {
    case NC_SYNC_POLL:
        return sync_answerable(c) && sync_early(c, seq);
    case NC_TEX_INIT:
    case NC_RANGE:
        if (g_serialize || (op == NC_TEX_INIT && tex_init_waits(c, seq))) {
            return false; /* in its turn */
        }
        (void)o2n_nvn_service(c);
        g_post_early_made++;
        o2n_gfx_serve_done(0);
        return true;
    default:
        return false;
    }
}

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

/* nvnTextureWriteTexels and ReadTexels on block-linear textures the CPU does
   not do itself (nvn.c bl_cpu_read). The texels, packed rows as the calls
   have them, pass through a staging block and a GPU copy that is waited for,
   since the calls are synchronous. A write is ordered after the earlier
   submits of the first live queue. A read has a queue of its own: in NVN it
   is a CPU read of memory the game has waited for, ordered after nothing it
   queued since, and behind the first live queue's work it could take a frame
   and more on a GPU-bound game. */
#define TEXEL_STAGING_MAX (32u << 20)
#define TEXEL_STAGING_STEP (1u << 20)
#define TEXEL_CMDMEM 0x4000u /* the commands of one copy */
static struct {
    DkMemBlock staging;
    uint64_t staging_size;
    DkQueue q;
    DkCmdBuf cb;
    DkMemBlock cmd;
    bool tried, bad; /* the read queue: one try, one fault */
} g_texel;

/* Whether reads can use their own queue, made for the first one. */
static bool texel_queue(void)
{
    if (g_texel.tried) {
        return g_texel.q && !g_texel.bad;
    }
    g_texel.tried = true;
    DkMemBlockMaker mm;
    dkMemBlockMakerDefaults(&mm, g_nvn.dev, TEXEL_CMDMEM);
    g_texel.cmd = memblock_create(&mm);
    if (g_texel.cmd) {
        DkCmdBufMaker cm;
        dkCmdBufMakerDefaults(&cm, g_nvn.dev);
        g_texel.cb = dkCmdBufCreate(&cm);
    }
    if (g_texel.cb) {
        dkCmdBufAddMemory(g_texel.cb, g_texel.cmd, 0, TEXEL_CMDMEM);
        g_texel.q = copy_queue_make("dkQueueCreate (texel read queue)");
    }
    if (g_texel.q) {
        O2N_INFO("NVN: texel reads from block-linear textures have a queue of their own, for "
                 "copies, with high priority: they no longer wait for the game's work");
    } else {
        O2N_ERR("NVN: no queue of its own for texel reads: those of block-linear textures come "
                "after all work on the game's first queue");
    }
    return g_texel.q != NULL;
}

/* Device reset: the next device may try for a read queue again. */
static void texel_fini(void)
{
    queue_drop(&g_texel.q, &g_texel.cb);
    block_free(&g_texel.cmd);
    block_free(&g_texel.staging);
    g_texel.staging_size = 0;
    g_texel.tried = g_texel.bad = false;
}
