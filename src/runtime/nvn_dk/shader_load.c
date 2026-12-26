/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- loading shaders ---------------------------------------------------------------- */

/* For the frame pacing report, since the start. */
static struct {
    uint64_t n, reused;         /* loads, and those of a shader that was kept */
    uint64_t ticks, read_ticks; /* the service thread's in loads; of them in pack reads */
} g_loads;

static uint32_t g_shaders_loaded;
static uint32_t g_shaders_fix;     /* of them from the fix pack */
static uint32_t g_shaders_missing; /* in no pack */
static uint32_t g_shaders_scratch; /* refused for their scratch */

/* What the graphics shaders loaded so far need at most: does a run ever use
   the scratch the first queue has for the pack's largest? */
static uint32_t g_gfx_scratch_max;
#define GFX_SCRATCH_NOTE 0x4000u /* a new most is logged from here on */

/* Loaded shaders stay for the run, by key: games free programs and make them
   again, and a load reads the SD card and takes code memory, which is never
   given back. All in the record comes from the key and the pack, so the
   programs with a key share it. A quarter of the table stays free, so that a
   search ends soon; once the rest is taken, a new one belongs to its
   program. Service thread. */
#define KEPT_PLACES 16384u
static struct {
    uint32_t n;
    NvnShader *shader[KEPT_PLACES];
} g_kept;

/* The place of key's shader, or the free one for it. */
static NvnShader **sh_place(uint64_t key)
{
    uint32_t i = key_home(key, KEPT_PLACES);
    while (g_kept.shader[i] && g_kept.shader[i]->key != key) {
        i = (i + 1) % KEPT_PLACES;
    }
    return &g_kept.shader[i];
}

static NvnShader *sh_kept(uint64_t key)
{
    return *sh_place(key);
}

/* Keeps a new shader, if there is room. */
static bool sh_keep(NvnShader *s)
{
    const bool room = g_kept.n < KEPT_PLACES / 4 * 3;
    if (room) {
        *sh_place(s->key) = s;
        g_kept.n++;
    } else {
        ONCE("NVN: %u loaded shaders fill their table; each further one is read again whenever "
             "a program loads it",
             g_kept.n);
    }
    return room;
}

/* NvnProgHost.state */
enum { PROG_NOT_TRIED = 0, PROG_LOADED = 1, PROG_FAILED = 2 };

/* A program lets go of its shaders. Those in the table of loaded shaders stay
   there; the others were its alone. */
static void prog_unload(NvnProgHost *p)
{
    for (NvnShader **s = p->sh; s < p->sh + NVN_STAGES; s++) {
        if (*s && !(*s)->kept) {
            free(*s);
        }
        *s = NULL;
    }
    p->state = PROG_NOT_TRIED;
}

/* A device reset takes the code memory away: all shaders go, and programs
   load theirs again. */
static void sh_table_reset(void)
{
    for (uint32_t b = 0; b < NVN_PROG_BLOCKS; b++) {
        NvnProgHost *const block = __atomic_load_n(&g_nvn.prog[b], __ATOMIC_ACQUIRE);
        for (uint32_t i = 0; block && i < NVN_PROG_BLOCK; i++) {
            prog_unload(&block[i]);
        }
    }
    /* After the programs: they still ask a shader whether it is in here. */
    for (NvnShader **s = g_kept.shader; s < g_kept.shader + KEPT_PLACES; s++) {
        free(*s);
        *s = NULL;
    }
    g_kept.n = 0;
    g_prog_gen++;
}

static inline bool nibble_set(const uint8_t *map, uint32_t i)
{
    return map[i / 2] & (i % 2 ? 0xF0 : 0x0F);
}

/* A bit for each of the 32 generic attributes that has a value in the map at
   p, of a byte for each or of 4 bits. */
static uint32_t attr_map(const uint8_t *p, bool bytes)
{
    uint32_t set = 0;
    for (uint32_t i = 0; i < 32; i++) {
        const bool there = bytes ? p[i] != 0 : nibble_set(p, i);
        set |= there ? 1u << i : 0;
    }
    return set;
}

/* Which generic attributes the module reads and writes, from the hardware's
   program header, which uam puts at the entry point of graphics shaders:
   +0x18 the inputs (a byte for each in pixel shaders, else 4 bits), +0x36
   the outputs (4 bits). */
static void sh_attrs(NvnShader *s, const uint8_t *mod, const O2nDkshHeader *dh)
{
    enum { HDR_SIZE = 0x50, HDR_IN = 0x18, HDR_OUT = 0x36 };
    uint32_t entry = UINT32_MAX;
    if (s->dk_stage < DkStage_MaxGraphics && dh->programs_offset + 8ull <= dh->control_size) {
        memcpy(&entry, mod + dh->programs_offset + 4, sizeof(entry));
    }
    if (entry + (uint64_t)HDR_SIZE > dh->code_size) {
        return; /* none, or not all there */
    }
    const uint8_t *const hdr = mod + dh->control_size + entry;
    const bool pixel = s->dk_stage == DkStage_Fragment;
    s->attr_in |= attr_map(hdr + HDR_IN, pixel);
    if (s->dk_stage == DkStage_Geometry && (hdr[3] & 1)) {
        /* A pass-through geometry shader (bit 24, uam's "#pragma
           o2n_gs_passthrough") writes only values of a primitive. The GPU
           hands on all generic attributes it gets, as its skip mask is 0. */
        s->attr_out = UINT32_MAX;
    } else if (!pixel) {
        s->attr_out |= attr_map(hdr + HDR_OUT, false);
    }
}

/* Where the pack has the game's shader key, *src being the key it has there
   (a shader swap). NULL: nowhere, which is noted. */
static const O2nPackIndex *load_find(uint64_t key, uint64_t *src, PackPart **part)
{
    *src = pack_key(key);
    const O2nPackIndex *ix = pack_find(*src, part);
    if (*src != key) {
        if (ix) {
            O2N_INFO("NVN: shader_swap: in place of shader %016lx comes %016lx, out of %s", LU(key),
                     LU(*src), from_fix(*part) ? O2N_PACK_FIX_NAME : O2N_PACK_NAME);
            return ix;
        }
        /* no fault: a pack made before that edit existed stays good */
        O2N_INFO("NVN: shader_swap: for shader %016lx the pack has no %016lx to put in its place; "
                 "it stays as the game made it",
                 LU(key), LU(*src));
        *src = key;
        ix = pack_find(key, part);
    }
    if (!ix) {
        shader_missing(key);
        if (++g_shaders_missing <= 16) {
            O2N_ERR("NVN: the shader pack lacks shader %016lx%s", LU(key),
                    g_shaders_missing == 16 ? " (from now on they are only counted)" : "");
        }
    }
    return ix;
}

/* Set when a load fails for a reason that may pass: the card did not give the
   bytes, or there was no memory. */
static bool g_load_passing;

/* The bytes of a pack entry, read ahead or now. */
static uint8_t *load_read(uint64_t src, const O2nPackIndex *ix, FILE *f)
{
    const uint64_t start = armGetSystemTick();
    uint8_t *buf = pf_take(src, ix->size);
    if (!buf) {
        buf = malloc(ix->size);
        if (buf && (fseek(f, (long)ix->off, SEEK_SET) != 0 ||
                    fread(buf, 1, ix->size, f) != ix->size)) {
            free(buf);
            buf = NULL;
        }
    }
    g_loads.read_ticks += armGetSystemTick() - start;
    g_load_passing |= !buf;
    return buf;
}

/* The deko3d module in a pack entry of size bytes: behind the entry's lists,
   on 8 bytes. NULL: the entry is not a good one. */
static uint8_t *entry_module(uint8_t *buf, uint32_t size)
{
    const O2nPackEntry *e = (const O2nPackEntry *)buf;
    if (size < sizeof(*e) || e->ncbuf > 16 || e->ntex > NVN_SH_MAX_BIND || e->nimg > 8 ||
        e->nsbuf > 16 || e->nc2tex > NVN_SH_MAX_BIND) {
        return NULL;
    }
    const uint32_t binds = (uint32_t)e->ncbuf + e->ntex + e->nimg + e->nsbuf;
    const size_t lists = binds * sizeof(NvnBind) + e->nc2tex * sizeof(O2nPackC2Tex);
    const size_t at = (sizeof(*e) + lists + 7) & ~(size_t)7;
    if (size < at + sizeof(O2nDkshHeader)) {
        return NULL;
    }
    const O2nDkshHeader *dh = (const O2nDkshHeader *)(buf + at);
    const bool ok = dh->magic == O2N_DKSH_MAGIC && dh->program_count == 1 &&
                    (uint64_t)dh->control_size + dh->code_size <= size - at;
    return ok ? buf + at : NULL;
}

/* Whether a queue has the scratch per warp the shader needs. */
static bool load_scratch_ok(uint64_t key, bool compute, uint32_t scratch)
{
    if (scratch <= g_first_queue.scratch) {
        return true;
    }
    if (compute && scratch <= BIG_SCRATCH_MAX) {
        O2N_INFO("NVN: compute shader %016lx wants 0x%x bytes of scratch in each warp, more than "
                 "usual: the queue for big scratch runs it",
                 LU(key), scratch);
        return true;
    }
    g_shaders_scratch++;
    if (g_shaders_scratch <= 8) {
        O2N_ERR("NVN: shader %016lx is not loaded: it needs 0x%x bytes of scratch per warp, and "
                "the queues have 0x%x (0x%x for compute shaders)%s",
                LU(key), scratch, g_first_queue.scratch, BIG_SCRATCH_MAX,
                g_shaders_scratch == 8 ? " (later ones are only counted)" : "");
    }
    return false;
}

/* shader_depth_off: takes the depth output out of the module. */
static void load_depth_off(uint64_t key, uint8_t *mod, const O2nDkshHeader *dh)
{
    static uint32_t done;
    const uint32_t listed = g_profile->depth_offs;
    if (key_index(g_profile->depth_off, listed, key) == listed) {
        return;
    }
    if (!o2n_dksh_drop_depth(mod, dh->control_size, mod + dh->control_size, dh->code_size)) {
        O2N_ERR("NVN: shader_depth_off cannot change shader %016lx: what the pack has is not a "
                "pixel shader ending in a depth write of the kind uam makes",
                LU(key));
    } else if (++done <= 8) {
        O2N_INFO("NVN: shader_depth_off: shader %016lx no longer writes depth%s",
                 LU(key), done == 8 ? "; later ones are not logged" : "");
    }
}

/* Takes the entry's lists of bindings over. */
static void load_binds(NvnShader *s, const O2nPackEntry *e)
{
    _Static_assert(sizeof(NvnBind) == 2 && offsetof(NvnBind, slot) == 1, "a pack binding");
    _Static_assert(sizeof(NvnC2Tex) == sizeof(O2nPackC2Tex) &&
                       offsetof(NvnC2Tex, kind) == offsetof(O2nPackC2Tex, kind) &&
                       offsetof(NvnC2Tex, tex) == offsetof(O2nPackC2Tex, tex) &&
                       offsetof(NvnC2Tex, samp) == offsetof(O2nPackC2Tex, samp),
                   "a pack bank 2 texture");
    const uint8_t *b = e->bind;
    memcpy(s->cbuf, b, e->ncbuf * sizeof(NvnBind));
    b += e->ncbuf * sizeof(NvnBind);
    memcpy(s->tex, b, e->ntex * sizeof(NvnBind));
    b += e->ntex * sizeof(NvnBind);
    memcpy(s->img, b, e->nimg * sizeof(NvnBind));
    b += e->nimg * sizeof(NvnBind);
    memcpy(s->sbuf, b, e->nsbuf * sizeof(NvnBind));
    b += e->nsbuf * sizeof(NvnBind);
    memcpy(s->c2tex, b, e->nc2tex * sizeof(NvnC2Tex));
    s->ncbuf = e->ncbuf;
    s->ntex = e->ntex;
    s->nimg = e->nimg;
    s->nsbuf = e->nsbuf;
    s->nc2tex = e->nc2tex;
}

/* The scratch per warp of a module, from its program header (deko3d's
   dksh.h): type, entry point, registers, constbuf1's offset and size, then
   that. */
static uint32_t module_scratch(const uint8_t *mod, const O2nDkshHeader *dh)
{
    uint32_t scratch = 0;
    if (dh->programs_offset + 24ull <= dh->control_size) {
        memcpy(&scratch, mod + dh->programs_offset + 20, sizeof(scratch));
    }
    return scratch;
}

/* deko3d's shader from module mod, whose code goes into code memory. */
static bool load_code(NvnShader *s, uint64_t key, const uint8_t *mod, const O2nDkshHeader *dh)
{
    const CodePlace at = code_place(dh->code_size);
    if (!at.mb) {
        g_load_passing = true;
        return false;
    }
    memcpy((uint8_t *)dkMemBlockGetCpuAddr(at.mb) + at.off, mod + dh->control_size, dh->code_size);
    const uint32_t errors_before = g_dk_errors;
    DkShaderMaker maker;
    dkShaderMakerDefaults(&maker, at.mb, at.off);
    maker.control = mod;
    dkShaderInitialize(&s->shader, &maker);
    if (errors_before == g_dk_errors && dkShaderIsValid(&s->shader)) {
        return true;
    }
    O2N_ERR("NVN: shader %016lx: deko3d refused it", LU(key));
    return false;
}

/* The most scratch a graphics shader needed so far, for the setting of the
   first queue's. */
static void gfx_scratch_note(const NvnShader *s)
{
    if (s->dk_stage == DkStage_Compute || s->scratch <= g_gfx_scratch_max) {
        return;
    }
    g_gfx_scratch_max = s->scratch;
    if (s->scratch >= GFX_SCRATCH_NOTE) {
        O2N_INFO("NVN: no graphics shader so far needs as much scratch as %016lx (stage %u): "
                 "0x%x bytes per warp; the first queue has 0x%x",
                 LU(s->key), s->dk_stage, s->scratch, g_first_queue.scratch);
    }
}

/* Makes the shader from the bytes of its pack entry. */
static NvnShader *load_make(uint64_t key, uint8_t *buf, uint32_t size)
{
    uint8_t *const mod = entry_module(buf, size);
    if (!mod) {
        O2N_ERR("NVN: shader %016lx: bad pack entry", LU(key));
        return NULL;
    }
    const O2nPackEntry *const e = (const O2nPackEntry *)buf;
    const O2nDkshHeader *const dh = (const O2nDkshHeader *)mod;
    if (e->dk_stage > DkStage_Compute) {
        O2N_ERR("NVN: shader %016lx: stage %u in the pack", LU(key), e->dk_stage);
        return NULL;
    }
    const uint32_t scratch = module_scratch(mod, dh);
    if (!load_scratch_ok(key, e->dk_stage == DkStage_Compute, scratch)) {
        return NULL;
    }
    if (e->dk_stage == DkStage_Fragment) {
        load_depth_off(key, mod, dh);
    }
    NvnShader *const s = calloc(1, sizeof(*s) + e->nc2tex * sizeof(s->c2tex[0]));
    g_load_passing |= !s;
    if (!s || !load_code(s, key, mod, dh)) {
        free(s);
        return NULL;
    }
    s->key = key;
    s->scratch = scratch;
    s->dk_stage = e->dk_stage;
    s->gs_pt = e->dk_stage == DkStage_Geometry && (e->flags & O2N_PACK_GS_PASSTHROUGH);
    sh_attrs(s, mod, dh);
    load_binds(s, e);
    sbuf_fix_apply(s);
    gfx_scratch_note(s);
    return s;
}

/* The game's shader key, kept from an earlier load or from the pack. NULL:
   not possible, which is logged. */
static NvnShader *load_shader(uint64_t key)
{
    NvnShader *s = sh_kept(key);
    if (s) {
        g_loads.reused++;
        return s;
    }
    pack_open();
    uint64_t src;
    PackPart *part;
    const O2nPackIndex *ix = load_find(key, &src, &part);
    if (!ix) {
        return NULL;
    }
    uint8_t *buf = load_read(src, ix, part->f);
    if (!buf) {
        O2N_ERR("NVN: shader %016lx: pack read failed", LU(key));
        return NULL;
    }
    s = load_make(key, buf, ix->size);
    free(buf);
    if (!s) {
        return NULL;
    }
    g_shaders_loaded++;
    g_shaders_fix += from_fix(part);
    shader_loaded(key, part);
    s->kept = sh_keep(s);
    if (g_shaders_loaded <= 4 || !(g_shaders_loaded & (g_shaders_loaded - 1))) {
        O2N_INFO("NVN: %u shader(s) loaded from the pack so far (%u of them from %s), %u were "
                 "missing and %u over the scratch limit; at most 0x%x bytes of graphics scratch "
                 "per warp",
                 g_shaders_loaded, g_shaders_fix, O2N_PACK_FIX_NAME, g_shaders_missing,
                 g_shaders_scratch, g_gfx_scratch_max);
    }
    return s;
}

/* --- the shaders' own constants ------------------------------------------------------
 *
 * Constant bank 1 is a part of the game's shader code (its c1 segment), and
 * translated code reads it where it indexes it. The game's code has no GPU
 * block and its pages are given back (shader_seen), so the segment is copied
 * to GPU memory at NC_SHADER_SEEN, before that, and found by the shader's key
 * when a program loads. Copies stay until the device goes: a segment has a
 * few KiB at most, all of them about 1% of the code. */
#define C1_BLOCKS 32u
#define C1_BLOCK (1u << 20)
/* Where the copy of a key's segment is: an open table of C1_PLACES entries. */
#define C1_PLACES (1u << 15)
typedef struct {
    uint64_t key;
    uint64_t gpu;  /* the copy */
    uint32_t size; /* the segment's */
    uint32_t used; /* 1: there is a key here */
} C1Ent;
static struct {
    DkMemBlock block[C1_BLOCKS];
    uint32_t n, used; /* blocks, and bytes used in the last */
    C1Ent *table;     /* made with the first copy */
} g_c1;

/* The entry of key, or the free one for it (used is 0). NULL: the table is
   full, or there is no memory for it. */
static C1Ent *c1_entry(uint64_t key)
{
    if (!g_c1.table) {
        g_c1.table = calloc(C1_PLACES, sizeof(C1Ent));
    }
    const uint32_t home = key_home(key, C1_PLACES);
    for (uint32_t n = 0; g_c1.table && n < C1_PLACES; n++) {
        C1Ent *const at = &g_c1.table[(home + n) % C1_PLACES];
        if (!at->used || at->key == key) {
            return at;
        }
    }
    return NULL;
}

/* Room for size bytes in the blocks: at g_c1.used of the last one. */
static bool c1_room(uint32_t size)
{
    if (g_c1.n && size <= C1_BLOCK - g_c1.used) {
        return true;
    }
    DkMemBlock mb = NULL;
    if (g_c1.n < C1_BLOCKS) {
        DkMemBlockMaker mk;
        dkMemBlockMakerDefaults(&mk, g_nvn.dev, C1_BLOCK);
        mb = memblock_create(&mk);
        if (!mb) {
            ONCE("NVN: no memory for more shader constants: a shader whose own do not fit goes "
                 "without");
        }
    } else {
        ONCE("NVN: %u MiB of shader constants are in use, which is all there is for them; "
             "shaders from here on have none of their own",
             C1_BLOCKS * C1_BLOCK >> 20);
    }
    if (mb) {
        g_c1.block[g_c1.n++] = mb;
        g_c1.used = 0;
    }
    return mb != NULL;
}

/* The device goes: the copies do, and where they were. */
static void c1_drop(void)
{
    while (g_c1.n) {
        dkMemBlockDestroy(g_c1.block[--g_c1.n]);
    }
    g_c1.used = 0;
    free(g_c1.table);
    g_c1.table = NULL;
}

static bool all_zero(const uint8_t *p, uint32_t n)
{
    uint32_t i = 0;
    while (i < n && !p[i]) {
        i++;
    }
    return i == n;
}

/* gpu_ordered_dither flat: makes the dither tables in a copy even. The game's
   own memory stays as it is. */
static void c1_flatten(uint8_t *copy, uint32_t n)
{
    static uint32_t told;
    uint32_t first = 0;
    const bool flat = g_profile->game->dither == O2N_DITHER_FLAT;
    const uint32_t tables = flat ? o2n_dither_flatten(copy, n, &first) : 0;
    if (tables && told++ < 4) {
        O2N_INFO("NVN: gpu_ordered_dither flat: %u dither matrix(es) in a shader's constants made "
                 "even, beginning at +0x%x",
                 tables, first);
    }
}

/* Copies the n bytes at cpu for the free entry e, which is key's then. */
static bool c1_fill(C1Ent *e, uint64_t key, uint64_t cpu, uint32_t n)
{
    static uint32_t count, zero;
    static uint64_t bytes;
    const uint32_t size = (n + DK_UNIFORM_BUF_ALIGNMENT - 1) & ~(DK_UNIFORM_BUF_ALIGNMENT - 1);
    if (!cpu || !n || n > 0x10000 || !c1_room(size)) {
        return false;
    }
    const DkMemBlock mb = g_c1.block[g_c1.n - 1];
    uint8_t *const copy = (uint8_t *)dkMemBlockGetCpuAddr(mb) + g_c1.used;
    memcpy(copy, (const void *)(uintptr_t)cpu, n);
    memset(copy + n, 0, size - n);
    c1_flatten(copy, n);
    *e = (C1Ent){key, dkMemBlockGetGpuAddr(mb) + g_c1.used, size, 1};
    g_c1.used += size;
    bytes += size;
    zero += all_zero((const void *)(uintptr_t)cpu, n);
    count++;
    if (!(count & (count - 1))) {
        O2N_INFO("NVN: %u shader constant segment(s) kept (%u all zero), %lu KiB", count, zero,
                 LU(bytes >> 10));
    }
    return true;
}

/* The CPU address of a copy's GPU address; NULL for any other. */
static const void *c1_cpu(uint64_t gpu)
{
    for (const DkMemBlock *mb = g_c1.block; mb < g_c1.block + g_c1.n; mb++) {
        const uint64_t off = gpu - dkMemBlockGetGpuAddr(*mb);
        if (off < C1_BLOCK) {
            return (const uint8_t *)dkMemBlockGetCpuAddr(*mb) + off;
        }
    }
    return NULL;
}

/* The game registered the shader, whose constants are at the end of its code.
   False: they have no copy, so the code has to stay. */
static bool c1_keep(const NvnPrekey *s)
{
    if (s->ncode <= s->c1a) {
        return true;
    }
    C1Ent *e = g_nvn.dev ? c1_entry(s->key) : NULL;
    if (!e) {
        ONCE("NVN: no copy of the shader constants was made (%s), so the memory of that code stays "
             "taken",
             g_nvn.dev ? "no room is left in the table" : "no device yet");
        return false;
    }
    return e->used || c1_fill(e, s->key, s->cpu + s->c1a, s->ncode - s->c1a);
}

/* At a program load: the copy of key's constants, NULL if there is none.
   Without one yet (the code was seen before there was a device, or has its key
   from no cache) the code is still there: nvnProgramSetShaders found n bytes
   of constants at cpu. */
static const C1Ent *c1_find(uint64_t key, uint64_t cpu, uint32_t n)
{
    C1Ent *const e = c1_entry(key);
    return e && (e->used || c1_fill(e, key, cpu, n)) ? e : NULL;
}

/* A few, to compare with what the offline tools see. */
static void c1_log(const C1Ent *e)
{
    static uint32_t told;
    const uint32_t *w = told < 6 && e->size >= 32 ? c1_cpu(e->gpu) : NULL;
    if (w) {
        told++;
        O2N_INFO("NVN: shader %016lx has %u bytes of constants, the first words: %08x %08x %08x "
                 "%08x %08x %08x %08x %08x",
                 LU(e->key), e->size, w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7]);
    }
}

/* --- programs ------------------------------------------------------------------------ */

/* deko3d's stage for each of NVN's. */
static const uint8_t k_dk_stage[NVN_STAGES] = {
    DkStage_Vertex, DkStage_Fragment, DkStage_Geometry,
    DkStage_TessCtrl, DkStage_TessEval, DkStage_Compute,
};

/* The bit of NVN stage ns in NvnReplayState.prog.dirty; 0 for compute. */
static inline uint8_t gstage_bit(uint32_t ns)
{
    const uint32_t st = ns < NVN_STAGES ? k_dk_stage[ns] : DkStage_Compute;
    return st < DkStage_MaxGraphics ? (uint8_t)(1u << st) : 0;
}

static bool reads_bank(const NvnShader *s, uint32_t bank)
{
    const NvnBind *b = s->cbuf, *end = b + s->ncbuf;
    while (b < end && b->slot != bank) {
        b++;
    }
    return b < end;
}

/* Gives a loaded shader its own constants: what is at cpu, or an earlier copy. */
static void prog_own_bank(NvnShader *s, uint64_t cpu, uint32_t n)
{
    static uint32_t missing;
    const C1Ent *const own = c1_find(s->key, cpu, n);
    if (own) {
        s->c1_gpu = own->gpu;
        s->c1_size = own->size;
        c1_log(own);
    } else if (missing++ < 8) {
        O2N_ERR("NVN: shader %016lx uses constants of its own, but they are nowhere to be found "
                "(%u bytes at 0x%lx)",
                LU(s->key), n, LU(cpu));
    }
}

/* Finds the constant banks a loaded shader of p needs besides the game's. */
static void prog_banks(const NvnProgHost *p, uint32_t i)
{
    static uint32_t drivers;
    NvnShader *s = p->sh[i];
    if (reads_bank(s, O2N_PACK_CBUF_OWN)) {
        prog_own_bank(s, p->c1[i], p->c1n[i]);
    }
    if (reads_bank(s, 0) && drivers++ < 8) {
        O2N_INFO("NVN: shader %016lx uses constant bank 0, the driver's; it gets the base instance "
                 "and the storage buffer tables there, and zero for anything else",
                 LU(s->key));
    }
}

/* Loads the shader of the program's i-th stage. */
static bool prog_load_stage(NvnProgHost *p, uint32_t i)
{
    const uint64_t start = armGetSystemTick();
    p->sh[i] = load_shader(p->key[i]);
    g_loads.ticks += armGetSystemTick() - start;
    g_loads.n++;
    if (p->sh[i]) {
        prog_banks(p, i);
    }
    return p->sh[i] != NULL;
}

/* A load failed for a reason that may pass: the program is tried again at a
   bind later on, each time after a longer wait, but not for ever. */
#define PROG_TRIES 8u
static void prog_later(NvnProgHost *p)
{
    static uint32_t told;
    const uint32_t n = ++p->tries, ms = n * 500;
    if (told < 32) {
        told++;
        O2N_ERR("NVN: a program's shaders could not be loaded now (the first is %016lx); %s "
                "(failed %u times)",
                LU(p->key[0]), n < PROG_TRIES ? "it is tried again" : "it is given up", n);
    }
    if (n < PROG_TRIES) {
        prog_unload(p);
        p->again = armGetSystemTick() + armNsToTicks(ms * 1000000ull);
    }
}

/* Loads the program's shaders, in the game's order of stages. The first that
   fails ends it, and the ones before it stay. */
static __attribute__((noinline)) void prog_try(NvnProgHost *p)
{
    /* As after a failure from here on, also if an error of deko3d's jumps out
       of a load. Draws look at their programs again, now and once it is
       there: a shader can come to lie where another was. */
    p->state = PROG_FAILED;
    g_prog_gen++;
    uint32_t good = 0;
    while (good < p->n && p->keyed[good]) {
        good++;
    }
    if (good < p->n) {
        return;
    }
    uint32_t mask = 0;
    g_load_passing = false;
    for (good = 0; good < p->n && prog_load_stage(p, good); good++) {
        mask |= 1u << p->sh[good]->dk_stage; /* the pack knows the stage */
    }
    if (good == p->n) {
        p->dk_mask = mask;
        p->pg_keep = 0; /* asked again */
        p->state = PROG_LOADED;
        g_prog_gen++;
    } else if (g_load_passing) {
        prog_later(p);
    }
}

/* Whether the program has all its shaders; they are loaded if that was not
   tried before, or may work now. At each bind of a program. */
static inline bool prog_load(NvnProgHost *p)
{
    if (p->state == PROG_NOT_TRIED && (!p->tries || armGetSystemTick() >= p->again)) {
        prog_try(p);
    }
    return p->state == PROG_LOADED;
}

/* --- state deko3d needs help with ------------------------------------------------------ */

/* A blend factor as deko3d hands it to the 3D engine. */
static uint32_t blend_factor_hw(uint32_t f)
{
    return (f & 31) | (f > 31 ? 0xc000u : 0);
}

/* The 7 words with which this deko3d sets the blend state of target id: the
   method's head, then the state, where the alpha destination factor is the
   colour one's by mistake (FuncAlphaDst = dstColorBlendFactor). */
enum { BLEND_WORDS = 7, BLEND_ALPHA_DST = BLEND_WORDS - 1 };
static void blend_words(uint32_t w[BLEND_WORDS], uint32_t id, const DkBlendState *b)
{
    w[0] = 0x20060000u | ((0x781u + 8 * id) & 0x1fff);
    w[1] = b->colorBlendOp;
    w[2] = blend_factor_hw(b->srcColorBlendFactor);
    w[3] = blend_factor_hw(b->dstColorBlendFactor);
    w[4] = b->alphaBlendOp;
    w[5] = blend_factor_hw(b->srcAlphaBlendFactor);
    w[BLEND_ALPHA_DST] = w[3];
}

/* deko3d wrote b for target id just now, and b has an alpha destination
   factor of its own: puts that in. Without it the alpha that is written is
   wrong: a mask with colour Zero/One and alpha One/Zero adds to the
   destination. The words end at the command position (CmdBuf::m_cmdPos, 112
   bytes into the object). If they are not the ones expected it is another
   deko3d, which is left alone. */
static __attribute__((noinline)) void blend_alpha_fix(DkCmdBuf cb, uint32_t id,
                                                      const DkBlendState *b)
{
    uint32_t want[BLEND_WORDS], *end;
    memcpy(&end, (const uint8_t *)cb + 112, sizeof(end));
    uint32_t *const got = end ? end - BLEND_WORDS : NULL;
    const uint32_t alpha = blend_factor_hw(b->dstAlphaBlendFactor);
    blend_words(want, id, b);
    if (got && !memcmp(got, want, sizeof(want))) {
        got[BLEND_ALPHA_DST] = alpha;
        ONCE_INFO("NVN: deko3d puts the colour factor where a blend state's alpha destination "
                  "factor belongs, which is put right from here on; seen first with target %u, "
                  "colour %u/%u, alpha %u/%u",
                  id, b->srcColorBlendFactor, b->dstColorBlendFactor, b->srcAlphaBlendFactor,
                  b->dstAlphaBlendFactor);
        return;
    }
    want[BLEND_ALPHA_DST] = alpha; /* a deko3d that does it right */
    if (!got || memcmp(got, want, sizeof(want))) {
        ONCE("NVN: deko3d did not write the blend method in the known form, so its alpha "
             "destination factors are used unchanged");
    }
}

/* Binds b as the blend state of target id. */
static inline void bind_blend(DkCmdBuf cb, uint32_t id, const DkBlendState *b)
{
    dkCmdBufBindBlendStates(cb, id, b, 1);
    if (b->dstColorBlendFactor != b->dstAlphaBlendFactor) {
        blend_alpha_fix(cb, id, b);
    }
}

/* Binds the game's polygon state with what NVN sets apart from it: rasterizer
   discard, depth clamp, and NVN2's provoking vertex mode. */
static void rast_bind(DkCmdBuf cb, const NvnReplayState *rs)
{
    DkRasterizerState s = rs->rast.state;
    s.depthClampEnable = rs->rast.depth_clamp;
    s.rasterizerEnable = !rs->rast.discard;
    if (rs->rast.provoking) {
        s.provokingVertex = rs->rast.provoking == 1 ? DkProvokingVertex_First
                                                    : DkProvokingVertex_Last;
    }
    dkCmdBufBindRasterizerState(cb, &s);
}

/* --- diagnostics: work left out by its shaders ------------------------------------------ */

/* gpu_bisect (o2n/bisect.h): each phase leaves out other ones of the listed
   shaders. The phase follows the uptime, whatever the frame rate, and is
   drawn as a number in the picture's top left corner (bisect_record), so
   that each frame of a recording tells its phase. */
static uint32_t g_bisect_n, g_bisect_phases, g_bisect_phase, g_bisect_ms;
static uint64_t g_bisect_left_out;

/* Whether this phase leaves out what uses s. NvnShader.bisect: 0 not looked
   up yet, 1 not listed, else 2 + its index. */
static bool bisect_shader(NvnShader *s)
{
    if (!s->bisect) {
        const uint32_t i = key_index(g_profile->game->bisect, g_bisect_n, s->key);
        s->bisect = (uint16_t)(i < g_bisect_n ? i + 2 : 1);
    }
    return s->bisect > 1 && o2n_bisect_skips(g_bisect_phase, s->bisect - 2u);
}

/* gpu_skip: draws and dispatches with a listed shader are left
   out; the first few are logged with what they would have read. */
static uint32_t g_skip_n;
static uint64_t g_skip_draws_left_out, g_skip_left_out;
static bool g_skip_last;

/* NvnShader.skip: 0 not looked up yet, 1 not listed, 2 listed. */
static bool skip_shader(NvnShader *s)
{
    if (!s->skip) {
        s->skip = key_index(g_profile->game->skip, g_skip_n, s->key) < g_skip_n ? 2 : 1;
    }
    return s->skip == 2;
}

/* Whether left_out holds for a shader of the graphics programs, which
   draw_ready has found (prog.shader). */
static inline bool any_stage(const NvnReplayState *rs, bool (*left_out)(NvnShader *))
{
    for (uint32_t st = 0; st < DkStage_MaxGraphics; st++) {
        if (rs->prog.shader[st] && left_out(rs->prog.shader[st])) {
            return true;
        }
    }
    return false;
}

static bool skip_leaves_out(const NvnReplayState *rs)
{
    return any_stage(rs, skip_shader);
}

static bool bisect_leaves_out(const NvnReplayState *rs)
{
    return any_stage(rs, bisect_shader);
}

/* At each present: the phase now. */
static void bisect_tick(uint64_t presents)
{
    if (!g_bisect_n) {
        return;
    }
    const uint64_t ms = armTicksToNs(armGetSystemTick()) / 1000000ull;
    const uint32_t phase = (uint32_t)(ms / g_bisect_ms % g_bisect_phases);
    if (presents > 1 && phase == g_bisect_phase) {
        return;
    }
    g_bisect_phase = phase;
    uint32_t out = 0;
    for (uint32_t i = 0; i < g_bisect_n; i++) {
        out += o2n_bisect_skips(phase, i);
    }
    O2N_INFO("NVN: bisect step %u of %u since present %lu: skipping %u of the %u shaders on the "
             "list (%lu draws skipped by now)",
             phase, g_bisect_phases, LU(presents), out, g_bisect_n, LU(g_bisect_left_out));
}
