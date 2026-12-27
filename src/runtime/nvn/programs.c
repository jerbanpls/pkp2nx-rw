/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn.c, which includes it. */

/* --- programs ---------------------------------------------------------------------------------- */

/* The code of a shader the game sets, as its control section tells. */
typedef struct {
    const uint8_t *code; /* where the CPU sees it */
    uint32_t bytes;
    uint32_t consts; /* where its own constants begin, `bytes` if it has none */
} ShaderCode;

/* False: this is no shader the runtime can use. */
static bool shader_code(const NvnShaderData *sd, ShaderCode *s)
{
    const uint8_t *const section = sd->control;
    if (!section) {
        return false;
    }
    const uint32_t magic = o2n_rd32(section), version = o2n_rd32(section + 4);
    if (magic != CTL_MAGIC || version != CTL_VERSION) {
        ONCE("NVN: this is no shader control section of NVN2 (magic 0x%x, version 0x%x)", magic,
             version);
        return false;
    }
    s->bytes = o2n_rd32(section + 0x44);
    s->consts = o2n_rd32(section + 0x40);
    s->consts = s->consts < s->bytes ? s->consts : s->bytes;
    const bool sane = s->bytes && s->bytes < 1u << 24;
    s->code = sane ? o2n_nvn_gpu_to_cpu(sd->data, s->bytes) : NULL;
    return s->code != NULL;
}

/* A shader whose code the runtime gave back, set at an address it has no key
   for: it may be a variant of one keyed before. */
static bool shader_key_gone(const NvnShaderData *sd, const ShaderCode *s, const CtlHash *h,
                            uint64_t *key)
{
    const uint64_t cpu = (uint64_t)(uintptr_t)s->code;
    if (key_by_memory(cpu, s->bytes, h->id.family, key)) {
        key_put(sd->data, s->bytes, &h->id, *key, cpu, KEY_SET);
        return true;
    }
    uint32_t given;
    uint64_t stale;
    o2n_nvn_code_told(cpu, &given, &stale);
    LOG_SOME(8, O2N_ERR,
             "NVN: a shader is set whose code (0x%lx, 0x%x bytes) has no memory now, "
             "and its key is lost: what it draws is missing (given back there %u times; %lu "
             "marks of the pool were out of date)",
             (unsigned long)cpu, s->bytes, given, (unsigned long)stale);
    return false;
}

/* The service thread gets to know a shader that is set for the first time. With
   its code: it copies the constants, and may then give the code's memory back
   (may_go). NULL: it has them, and the code is gone already; what is left is to
   fetch its translation. */
static void shader_seen_call(const ShaderCode *s, uint64_t key, bool may_go)
{
    NvnCall c = {.op = NC_SHADER_SEEN, .a = {[3] = key, [4] = may_go}};
    if (s) {
        c.a[0] = (uint64_t)(uintptr_t)s->code;
        c.a[1] = s->bytes;
        c.a[2] = s->consts;
    }
    rpc(&c);
}

/* The key of a shader the game sets. *c1, *c1n: where the CPU finds its own
   constants, the end of the code area; 0 if it has none. False: it has no
   key, and what it would draw is left out. */
static bool shader_key(const NvnShaderData *sd, uint64_t *key, uint64_t *c1, uint32_t *c1n)
{
    ShaderCode s;
    const bool usable = shader_code(sd, &s);
    const uint64_t cpu = usable ? (uint64_t)(uintptr_t)s.code : 0;
    *c1n = usable ? s.bytes - s.consts : 0;
    *c1 = *c1n ? cpu + s.consts : 0;
    if (!usable) {
        return false;
    }

    CtlHash h;
    bool first = false;
    ctl_hash(&h, sd->control);
    if (key_get(sd->data, s.bytes, h.id.all, key, &first)) {
        if (first) {
            shader_seen_call(NULL, *key, false);
        }
        return true;
    }
    if (o2n_nvn_code_gone(cpu, s.bytes)) {
        return shader_key_gone(sd, &s, &h, key);
    }
    *key = shader_sha(&h, s.code, s.bytes);
    const bool may_go = o2n_nvn_may_drop(cpu);
    if (!key_put(sd->data, s.bytes, &h.id, *key, may_go ? cpu : 0, KEY_SET)) {
        return true;
    }
    shader_seen_call(&s, *key, may_go);
    if (may_go) {
        code_pool_prekey(cpu, sd->control);
    }
    return true;
}

static bool nvnProgramInitialize(NvnProg *p, void *d)
{
    (void)d;
    FIRST_CALL();
    *p = (NvnProg){.magic = NVN_PROG_MAGIC};
    return true;
}

/* Block b of the program table, NULL if there can be none. The service thread
   has a heap and makes a block that is missing; g_nvn.lock is held, but open
   during that call, so two threads may ask for the same one. */
static NvnProgHost *prog_block(uint32_t b)
{
    if (!g_nvn.prog[b]) {
        o2n_spin_unlock(&g_nvn.lock);
        NvnCall make = {.op = NC_PROG_BLOCK, .a = {b}};
        rpc(&make);
        o2n_spin_lock(&g_nvn.lock);
    }
    return g_nvn.prog[b];
}

/* Claims a cleared record of the program table; 0: all taken. */
static uint32_t take_prog_slot(void)
{
    uint32_t slot = 0;
    o2n_spin_lock(&g_nvn.lock);
    for (uint32_t first = 1; first <= NVN_PROG_BLOCKS * NVN_PROG_BLOCK; first += NVN_PROG_BLOCK) {
        NvnProgHost *const block = prog_block(first / NVN_PROG_BLOCK);
        uint32_t i = 0;
        while (block && i < NVN_PROG_BLOCK && block[i].used) {
            i++;
        }
        if (!block) {
            break;
        }
        if (i < NVN_PROG_BLOCK) {
            o2n_memset(&block[i], 0, sizeof(block[i]));
            block[i].used = 1;
            slot = first + i;
            break;
        }
    }
    o2n_spin_unlock(&g_nvn.lock);
    return slot;
}

/* The program's shaders are of no use from now on. The service thread frees
   the slot once the draws queued before are through. */
static void prog_drop_shaders(NvnProg *p)
{
    const uint32_t slot = p->slot;
    p->slot = 0;
    if (slot != 0) {
        rpc(&(NvnCall){.op = NC_PROG_FREE, .a = {slot}});
    }
}

/* Stage `stage` of a program got no key. The code address tells the pool it
   is in, if it is a made-up one. */
static void unkeyed_log(uint32_t slot, int stage, const NvnShaderData *sd)
{
    static uint32_t count;
    const uint32_t n = __atomic_add_fetch(&count, 1, __ATOMIC_RELAXED);
    if (!log_due(n, 8)) {
        return;
    }
    const uint64_t code = sd->data;
    const char *where = "not made up; pools in use";
    uint32_t pools; /* the number that `where` ends with */
    if (code - NVN_SHADER_POOL_LO < NVN_SHADER_POOL_HI - NVN_SHADER_POOL_LO) {
        where = "made up, shader code pool";
        pools = (uint32_t)((code - (1ull << 40)) >> 32);
    } else {
        pools = nvn_pools_top();
    }
    O2N_ERR("NVN: no key for shader %d of program %u (this is number %u): code address 0x%lx (%s "
            "%u), control %s; nothing is drawn with it",
            stage, slot, n, (unsigned long)code, where, pools, sd->control ? "given" : "missing");
}

/* A record of the program table with these shaders: each gets the key its
   translation is found by. The service thread reads them at the draw. */
static void prog_fill(uint32_t slot, uint32_t count, const NvnShaderData *stages)
{
    NvnProgHost *const host = nvn_prog_host(slot);
    host->n = count;
    for (uint32_t s = 0; s < count; s++) {
        const bool found = shader_key(&stages[s], &host->key[s], &host->c1[s], &host->c1n[s]);
        host->keyed[s] = found;
        if (!found) {
            unkeyed_log(slot, (int)s, &stages[s]);
        }
    }
    if (COUNT(g_nvn.programs, 1) <= 4) {
        const uint64_t key = count && host->keyed[0] ? host->key[0] : 0;
        O2N_INFO("NVN: program %u has %u stage(s), the first with key %016lx", slot, count,
                 (unsigned long)key);
    }
}

/* Each time anew: a game may set other shaders in the same program. */
static bool nvnProgramSetShaders(NvnProg *p, int n, const NvnShaderData *stages)
{
    FIRST_CALL();
    const uint32_t count = (uint32_t)n;
    if (count > NVN_STAGES) {
        O2N_ERR("NVN: a program of %d stages; there are %u", n, NVN_STAGES);
        return false;
    }
    /* The old ones first: a game that does this all the time would need a slot
       more for it than it has programs. */
    prog_drop_shaders(p);
    const uint32_t slot = take_prog_slot();
    if (slot == 0) {
        ONCE("NVN: no free slot for another program; what it draws is missing");
        return false;
    }
    prog_fill(slot, count, stages);
    p->magic = NVN_PROG_MAGIC;
    p->slot = slot;
    p->nstage = count;
    return true;
}

static void nvnProgramFinalize(NvnProg *program)
{
    prog_drop_shaders(program);
    unmark(&program->magic);
}

/* --- windows ------------------------------------------------------------------------------------- */

/* All zero, but a picture stays for one refresh of the display. */
static void nvnWindowBuilderSetDefaults(NvnWinBuilder *b)
{
    FIRST_CALL();
    *b = (NvnWinBuilder){.dev = b->dev, .interval = 1};
}
SETTER(nvnWindowBuilderSetDevice, NvnWinBuilder, void *, dev)
SETTER(nvnWindowBuilderSetNativeWindow, NvnWinBuilder, void *, native)
SETTER(nvnWindowBuilderSetPresentInterval, NvnWinBuilder, int, interval)

static void nvnWindowBuilderSetTextures(NvnWinBuilder *b, int n, const NvnTex *const *list)
{
    const int most = NVN_WINDOW_TEXTURES;
    if (n > most) {
        O2N_ERR("NVN: the game gives a window %d textures; it gets the first %d", n, most);
    }
    b->ntex = n > most ? most : n;
    for (int i = b->ntex - 1; i >= 0; i--) {
        b->tex[i] = list[i];
    }
}

/* The record of a new window. It has the number of each texture, 0 for one the
   game never initialized. */
static void win_host_start(NvnWinHost *h, const NvnWinBuilder *b)
{
    h->interval = b->interval;
    h->ntex = b->ntex;
    h->next = 0; /* the texture the first acquire takes */
    /* The slot may have had another window before. */
    o2n_memset(h->crop, 0, sizeof(h->crop));
    for (uint32_t t = 0; t < NVN_WINDOW_TEXTURES; t++) {
        __atomic_store_n(&h->present_seq[t], 0, __ATOMIC_RELEASE);
    }
    for (int i = 0; i < b->ntex && i < NVN_WINDOW_TEXTURES; i++) {
        const NvnTex *t = b->tex[i];
        h->tex[i] = t && t->magic == NVN_TEX_MAGIC ? t->slot : 0;
    }
}

static bool nvnWindowInitialize(NvnWin *w, const NvnWinBuilder *b)
{
    FIRST_CALL();
    *w = (NvnWin){0}; /* what the game finds after a failure */
    ensure_device();
    NvnWinHost *const hosts = g_nvn.wins;
    const uint32_t slot = take_slot(&hosts->used, sizeof(*hosts), NVN_MAX_WINDOWS);
    if (!slot) {
        O2N_ERR("NVN: the game makes more than %u windows", NVN_MAX_WINDOWS);
        return false;
    }
    win_host_start(&hosts[slot - 1], b);
    if (rpc(&(NvnCall){.op = NC_WIN_INIT, .a = {slot}, .p = {b->native}})) {
        hosts[slot - 1].used = 0;
        return false;
    }
    const bool fewer = b->nactive > 0 && b->nactive < b->ntex;
    *w = (NvnWin){.magic = NVN_WIN_MAGIC, .slot = slot, .native = b->native,
                  .interval = b->interval, .ntex = b->ntex,
                  .nactive = fewer ? b->nactive : b->ntex};
    return true;
}

/* The runtime's record of a window, NULL if w is not one. */
static NvnWinHost *win_host(const NvnWin *w)
{
    return w->magic == NVN_WIN_MAGIC ? &g_nvn.wins[w->slot - 1] : NULL;
}

static void nvnWindowFinalize(NvnWin *w)
{
    FIRST_CALL();
    if (win_host(w)) {
        rpc(&(NvnCall){.op = NC_WIN_FINI, .a = {w->slot}});
        unmark(&w->magic);
    }
}

/* gpu_present_wait = game: the present that has to run before texture i of
   the window is the game's again, 0: it is already. The console's window
   gives a texture back when the display shows the next one, which is when
   the present after the texture's own runs: a present waits for a free
   swapchain image, so this holds a game that is ahead of the display, not
   one that the GPU holds up. But never later than present_room would let the
   game go on, or it would wait there instead, in the middle of its frame.
   And never for a present that is not queued yet: that could be forever. */
static uint32_t acquire_wait_at(const NvnWinHost *h, uint32_t turn)
{
    const NvnPost *q = &g_nvn_post;
    const bool by_game = g_nvn_present_game && turn < NVN_WINDOW_TEXTURES;
    if (!by_game || !__atomic_load_n(&q->on, __ATOMIC_ACQUIRE)) {
        return 0;
    }
    const uint32_t newest = __atomic_load_n(&q->presents_posted, __ATOMIC_ACQUIRE);
    const uint32_t own = __atomic_load_n(&h->present_seq[turn], __ATOMIC_ACQUIRE);
    /* How many presents ago the one after the texture's own was; the numbers
       wrap. present_room lets the game be `most` ahead. */
    const int32_t most = NVN_POST_PRESENTS_AHEAD - 1;
    const int32_t next = (int32_t)(newest - (own + 1u));
    const int32_t ago = own == 0 || next > most ? most : next < 0 ? 0 : next;
    const uint32_t need = newest - (uint32_t)ago;
    const bool to_come = (int32_t)(__atomic_load_n(&q->presents_run, __ATOMIC_ACQUIRE) - need) < 0;
    return to_come ? need : 0;
}

/* The window's textures take turns: all, or the first nactive of them
   (nvnWindowSetNumActiveTextures). Which one it is now. */
static int window_turn(const NvnWin *w, NvnWinHost *h)
{
    const bool fewer = w->nactive > 0 && w->nactive < h->ntex;
    const int turns = fewer ? w->nactive : h->ntex;
    const int now = h->next >= turns ? 0 : h->next;
    h->next = now + 1 >= turns ? 0 : now + 1;
    return now;
}

/* The sync that comes with a window texture. Signalled if the texture is free
   (present 0), else it will be once that present has run. */
static void window_sync(NvnSyncHost *sync, uint32_t present)
{
    if (!present) {
        __atomic_store_n(&sync->state, 2, __ATOMIC_RELEASE);
        return;
    }
    __atomic_store_n(&sync->present_at, present, __ATOMIC_RELAXED);
    __atomic_store_n(&sync->state, 3, __ATOMIC_RELEASE);
    /* What this thread posts from now on waits for that present too (post). */
    taken_note(present);
}

/* The game gets a window texture without a wait: the replay copies it to a
   swapchain image in queue order, before anything later can draw into it. Only
   with gpu_present_wait = game may its sync wait for a present
   (acquire_wait_at): the game then waits for the display where it would on
   the console, and may choose its frame rate by how long that takes. Later
   work can run before such a present (nvn_dk.c, pending presents). So whoever
   waits for the sync, NC_QUEUE_WAIT or an OP_WAIT in a command buffer,
   waits for that present as well. */
static int nvnWindowAcquireTexture(NvnWin *w, const NvnSync *ready, int *texture)
{
    NvnWinHost *const h = win_host(w);
    if (h && texture) {
        *texture = window_turn(w, h);
        const uint32_t sync = sync_slot(ready);
        ft_ev(FT_ACQUIRE, sync, 0);
        if (sync) {
            window_sync(&g_nvn.syncs[sync - 1], acquire_wait_at(h, (uint32_t)*texture));
        }
        return NVN_WINDOW_ACQUIRE_SUCCESS;
    }
    return NVN_WINDOW_ACQUIRE_ERROR;
}

GETTER(nvnWindowGetPresentInterval, NvnWin, int, o->interval)

/* The game changes its frame rate: writes what it had seen in its last
   frames (NvnFeedStat.pair_bins), newest first. */
static void interval_log(int now, int was)
{
    static uint32_t lines;
    if (__atomic_fetch_add(&lines, 1, __ATOMIC_RELAXED) >= 48) {
        return;
    }
    char text[200] = "none";
    size_t len = 0;
    uint32_t last = g_window_wait.pairs, n = last < 8 ? last : 8;
    for (uint32_t i = 1; i <= n && len < sizeof(text); i++) {
        __auto_type pair = &g_window_wait.last[(last - i) % 8];
        uint64_t work = armTicksToNs(pair->between) / 100000u; /* 0.1 ms */
        uint64_t wait = armTicksToNs(pair->took) / 100000u;
        len += (size_t)o2n_snprintf(text + len, sizeof(text) - len, "%s%lu.%lu/%lu.%lu",
                                    i > 1 ? " " : "", (unsigned long)(work / 10),
                                    (unsigned long)(work % 10), (unsigned long)(wait / 10),
                                    (unsigned long)(wait % 10));
    }
    O2N_INFO("NVN: present interval %d instead of %d, set by the game; the frames before, newest "
             "first (ms of its own work after the window texture wait, up to the end of the GPU "
             "wait / ms of that window texture wait): %s",
             now, was, text);
}

static void nvnWindowSetPresentInterval(NvnWin *w, int refreshes)
{
    const int was = w->interval;
    if (was > 0 && was != refreshes) { /* not the first setting */
        interval_log(refreshes, was);
    }
    NvnWinHost *const h = win_host(w);
    if (h) { /* the presenter reads it there */
        h->interval = refreshes;
    }
    w->interval = refreshes;
}

static void nvnWindowSetCrop(NvnWin *w, int x, int y, int width, int height)
{
    /* With the caller: a patch of the render size begins there. */
    LOG_SOME(4, O2N_INFO, "NVN: nvnWindowSetCrop(%d, %d, %dx%d) called from 0x%lx", x, y, width,
             height, (unsigned long)(uintptr_t)__builtin_return_address(0));
    NvnWinHost *h = win_host(w);
    const int32_t crop[4] = {x, y, width, height};
    o2n_memcpy(w->crop, crop, sizeof(crop));
    if (h) {
        o2n_memcpy(h->crop, crop, sizeof(crop));
    }
}
