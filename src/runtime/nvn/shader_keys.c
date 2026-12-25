/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn.c, which includes it. */

/* --- shader keys -----------------------------------------------------------------------------------------
 *
 * The runtime runs its own translation of each shader and finds it by a key:
 * the first 8 bytes of SHA-256 over the first CTL_HEAD bytes of the shader's
 * control section (bytes 0x30..0x33 taken as zero) and its code.
 *
 * Control section, what is read of it (NVN2's magic and version at +0, +4):
 * a variant ID at +0x20..0x2F, where in the code area the shader's own
 * constants start (c1) at +0x40, the size of the code area at +0x44. */
#define CTL_HEAD 0x48u
#define CTL_MAGIC 0x98761234u
#define CTL_VERSION 0xC9u

/* Keys already worked out, by the code's GPU address and its control
   section. Not only for speed: the console never runs the game's code, so the
   memory of keyed code may be given back (NC_SHADER_SEEN), and then the key
   can only come from here. So only shaders that got a place here are reported
   to the service thread. */
#define KEYS_BITS 16
#define KEYS_MAX (1u << KEYS_BITS)
#define KEYS_PROBES 32u
enum { KEY_FREE = 0, KEY_SET = 1, KEY_AHEAD = 2 /* by code_pool_prekey, not set by the game yet */ };

/* A control section by hashes of its head. */
typedef struct {
    uint64_t all;
    uint64_t family; /* without the variant ID: an archive's variants of a
                        shader share its code and differ only there */
} CtlId;

/* The table, and how it fared: entries, and inserts that found no place. */
typedef struct {
    uint64_t key;
    uint64_t gpu; /* where the code is for the game */
    uint64_t cpu; /* and for the CPU, if its memory may be given back, else 0 */
    CtlId ctl;
    uint32_t ncode, state;
} KeyEntry;
static KeyEntry g_keys[KEYS_MAX];
static struct {
    O2nSpin lock;
    uint32_t used, full;
} g_keys_are;

/* For the memory report: how full the table is, and how often it was too full. */
void o2n_nvn_shader_cache_stats(uint32_t *used, uint32_t *full)
{
    *used = COUNTED(g_keys_are.used);
    *full = COUNTED(g_keys_are.full);
}

/* A control section as the table and the key take it. */
typedef struct {
    uint8_t head[CTL_HEAD]; /* its first bytes, as they are hashed for the key */
    CtlId id;
} CtlHash;

/* 64-bit FNV-1a: its start, and what one more byte does. */
#define FNV_START 0xcbf29ce484222325ull
static uint64_t fnv_byte(uint64_t h, uint8_t byte)
{
    return (h ^ byte) * 0x100000001b3ull;
}

static void ctl_hash(CtlHash *h, const uint8_t *ctl)
{
    CtlId id = {FNV_START, FNV_START};
    o2n_memcpy(h->head, ctl, CTL_HEAD);
    o2n_memset(h->head + 0x30, 0, 4);
    for (uint32_t i = 0; i < CTL_HEAD; i++) {
        const bool variant = i >= 0x20 && i < 0x30;
        id.all = fnv_byte(id.all, h->head[i]);
        id.family = fnv_byte(id.family, variant ? 0 : h->head[i]);
    }
    h->id = id;
}

static uint64_t shader_sha(const CtlHash *h, const uint8_t *code, uint32_t ncode)
{
    O2nSha256 sha;
    uint8_t digest[32];
    o2n_sha256_init(&sha);
    o2n_sha256_update(&sha, h->head, CTL_HEAD);
    o2n_sha256_update(&sha, code, ncode);
    o2n_sha256_final(&sha, digest);
    uint64_t key = 0;
    for (int i = 0; i < 8; i++) {
        key = key << 8 | digest[i];
    }
    return key;
}

/* The entry of a shader, or the free one where it would go (KEY_FREE); NULL
   if there is neither within KEYS_PROBES. Lock held. */
static KeyEntry *key_place(uint64_t gpu, uint32_t ncode, uint64_t control)
{
    uint32_t at = (uint32_t)(((gpu ^ control ^ ncode) * 0x9e3779b97f4a7c15ull) >> 40);
    for (uint32_t n = 0; n < KEYS_PROBES; n++) {
        KeyEntry *e = &g_keys[(at + n) % KEYS_MAX];
        if (!e->state || (e->gpu == gpu && e->ncode == ncode && e->ctl.all == control)) {
            return e;
        }
    }
    return NULL;
}

/* Takes a shader's key from the table. *first (may be NULL): the key was
   worked out ahead, and this is the game's first use of it. */
static bool key_get(uint64_t gpu, uint32_t ncode, uint64_t control, uint64_t *key, bool *first)
{
    o2n_spin_lock(&g_keys_are.lock);
    KeyEntry *e = key_place(gpu, ncode, control);
    bool found = e && e->state;
    if (found) {
        *key = e->key;
        if (first && e->state == KEY_AHEAD) {
            e->state = KEY_SET;
            *first = true;
        }
    }
    o2n_spin_unlock(&g_keys_are.lock);
    return found;
}

/* Puts a shader's key in the table; false if it has no place there. An entry
   that is there is written over, but by KEY_AHEAD left alone. */
static bool key_put(uint64_t gpu, uint32_t ncode, const CtlId *ctl, uint64_t key, uint64_t cpu,
                    uint32_t state)
{
    o2n_spin_lock(&g_keys_are.lock);
    KeyEntry *e = key_place(gpu, ncode, ctl->all);
    if (!e) {
        g_keys_are.full++;
    } else if (!e->state || state != KEY_AHEAD) {
        g_keys_are.used += !e->state;
        *e = (KeyEntry){.key = key,
                        .gpu = gpu,
                        .cpu = cpu,
                        .ctl = *ctl,
                        .ncode = ncode,
                        .state = state};
    }
    o2n_spin_unlock(&g_keys_are.lock);
    return e != NULL;
}

/* The key of code whose memory was given back, by its CPU address: a pool
   made again over the same memory gives it a new GPU address, and a variant
   has another control section. Nothing has written there since, so an entry
   for that place and family is of this very code. Looks through the whole
   table, but this is rare. */
static bool key_by_memory(uint64_t cpu, uint32_t ncode, uint64_t family, uint64_t *key)
{
    const KeyEntry *same = NULL;
    o2n_spin_lock(&g_keys_are.lock);
    for (const KeyEntry *e = g_keys; !same && e < &g_keys[KEYS_MAX]; e++) {
        if (e->cpu == cpu && e->state && e->ctl.family == family && e->ncode == ncode) {
            same = e;
        }
    }
    if (same) {
        *key = same->key;
    }
    o2n_spin_unlock(&g_keys_are.lock);
    return same != NULL;
}

/* --- keys for a whole shader file ahead of time --------------------------------------------
 *
 * Code goes back to the system where whole chunks of a pool are keyed, but
 * a game sets only a few of the shaders in its files, so most chunks would
 * never be. Often a code pool is exactly the code section of one BNSH file.
 * So the first shader keyed in a pool makes this look for that file: the
 * nearest BNSH header before the shader's control section, on a page start
 * (files are loaded 4 KiB aligned). If the file indeed lists that shader, all
 * its others whose code is in the pool are keyed too and handed to the
 * service thread, which keeps their constants and gives the code back. In
 * any other case nothing happens. */
#define BNSH_MAGIC 0x48534E42ull /* "BNSH\0\0\0\0" */
#define BNSH_GRSC 0x63737267u    /* "grsc", its first block, at +0x60 */
#define BNSH_BACK 0x1000000u     /* how far back a header is looked for */
#define BNSH_STAGES 6u

static bool fits(uint64_t off, uint64_t n, uint64_t size)
{
    return off <= size && n <= size - off;
}

/* Whether some chunk of [at, stop) counts as mapped. */
static bool any_chunk_mapped(const O2nCommit *c, uint64_t at, uint64_t stop)
{
    const uint64_t chunk = 1ull << c->shift;
    while (at < stop && !o2n_commit_mapped(c, at)) {
        at = (at | (chunk - 1)) + 1;
    }
    return at < stop;
}

/* Whether [a, a + n) can be read: it is readable, or lazy memory that a read
   would map. A chunk that counts as mapped may still not be, if it is
   another pool's that the CPU may not touch. */
static bool lazy_readable(const O2nCommit *c, uint64_t a, uint64_t n)
{
    const uint64_t end = a + n;
    uint64_t at = a & ~0xFFFull;
    while (at < end) {
        MemoryInfo m;
        u32 page;
        if (!o2n_commit_inside(c, at) || R_FAILED(svcQueryMemory(&m, &page, at))) {
            return false;
        }
        const uint64_t next = m.addr + m.size, stop = next < end ? next : end;
        const bool readable = m.perm & Perm_R;
        if (next <= at || (!readable && any_chunk_mapped(c, at, stop))) {
            return false;
        }
        at = next;
    }
    return true;
}

/* A BNSH file in memory, and where a walk over its stage records is. */
typedef struct {
    const uint8_t *file;
    uint64_t at, size;
    uint64_t variants; /* offset of its table of nvariant */
    uint32_t nvariant;
    uint64_t pool, pool_size; /* the code pool's CPU memory */
    uint32_t variant, stage;  /* the next record */
    uint32_t skipped;         /* records that make no sense */
} BnshWalk;

/* One of them. */
typedef struct {
    const uint8_t *ctl;
    uint64_t code; /* CPU address, in the pool or in the file */
    uint32_t ncode;
    bool in_file;
} BnshStage;

/* A pointer in the file as an offset into it: it is stored as one, and is an
   address once the game has relocated the file. ~0: it points elsewhere. */
static uint64_t bnsh_off(const BnshWalk *w, uint64_t field)
{
    uint64_t v = o2n_rd64(w->file + field);
    return v < w->size ? v : v - w->at < w->size ? v - w->at : ~0ull;
}

static bool bnsh_stage(const BnshWalk *w, uint64_t rec, BnshStage *s)
{
    uint64_t ctl = bnsh_off(w, rec + 8), raw = o2n_rd64(w->file + rec + 0x10);
    if (!fits(ctl, CTL_HEAD, w->size)) {
        return false;
    }
    uint64_t off = bnsh_off(w, rec + 0x10);
    s->ctl = w->file + ctl;
    s->ncode = o2n_rd32(w->file + rec + 0x18);
    s->code = raw - w->pool < w->pool_size ? raw : off != ~0ull ? w->at + off : 0;
    s->in_file = s->code && fits(s->code - w->at, s->ncode, w->size);
    return s->code && s->ncode &&
           (s->in_file || fits(s->code - w->pool, s->ncode, w->pool_size)) &&
           o2n_rd32(s->ctl) == CTL_MAGIC && o2n_rd32(s->ctl + 4) == CTL_VERSION &&
           o2n_rd32(s->ctl + 0x44) == s->ncode;
}

/* The next valid stage record; false at the end. */
static bool bnsh_next(BnshWalk *w, BnshStage *s)
{
    for (; w->variant < w->nvariant; w->variant++, w->stage = 0) {
        uint64_t prog = bnsh_off(w, w->variants + 0x40ull * w->variant + 0x10);
        if (!prog || !fits(prog, 0x38, w->size)) {
            continue;
        }
        while (w->stage < BNSH_STAGES) {
            uint64_t rec = bnsh_off(w, prog + 8 + 8 * w->stage++);
            if (!rec || !fits(rec, 0x20, w->size)) {
                continue; /* the program has no such stage */
            }
            if (bnsh_stage(w, rec, s)) {
                return true;
            }
            w->skipped++;
        }
    }
    return false;
}

/* The nearest BNSH header before address a, on the start of a page that can be
   read; 0: there is none. */
static uint64_t bnsh_before(const O2nCommit *c, uint64_t a)
{
    MemoryInfo around = {0}; /* the mapping looked up last */
    for (uint64_t at = a & ~0xFFFull; a - at <= BNSH_BACK && o2n_commit_inside(c, at);
         at -= 0x1000) {
        if (!o2n_commit_mapped(c, at)) {
            continue;
        }
        u32 page;
        if (at - around.addr >= around.size &&
            R_FAILED(svcQueryMemory(&around, &page, at))) {
            break;
        }
        const uint8_t *const p = (const uint8_t *)(uintptr_t)at;
        if ((around.perm & Perm_R) && o2n_rd64(p) == BNSH_MAGIC &&
            o2n_rd32(p + 0x60) == BNSH_GRSC) {
            return at;
        }
    }
    return 0;
}

/* Makes *w ready to walk the file whose header is at w->at, which the control
   section at ctl is to be in. NULL, or why that is not possible. */
static const char *bnsh_open(const O2nCommit *c, BnshWalk *w, uint64_t ctl)
{
    if (!w->at) {
        return "nothing in front of its first control section is a BNSH header";
    }
    w->file = (const uint8_t *)(uintptr_t)w->at;
    w->size = o2n_rd32(w->file + 0x1C);
    if (w->size <= ctl + CTL_HEAD - w->at || w->size >= 1ull << 31 ||
        !lazy_readable(c, w->at, w->size)) {
        return "its first control section lies outside the BNSH header in front of it";
    }
    w->nvariant = o2n_rd32(w->file + 0x7C);
    w->variants = bnsh_off(w, 0x80);
    const bool sane =
        w->nvariant <= 1u << 20 && fits(w->variants, 0x40ull * w->nvariant, w->size);
    return sane ? NULL : "the variation table in its BNSH file makes no sense";
}

/* The shader code pool, with a GPU address, around CPU address a: its slot,
   0 if there is none. */
static uint32_t code_pool_at(uint64_t a)
{
    uint32_t top = nvn_pools_top();
    for (uint32_t slot = 1; slot <= top; slot++) {
        const NvnPoolHost *const h = pool_at(slot);
        if (h->used && h->cpu && (h->flags & NVN_POOL_SHADER_CODE) && pool_whole(h) &&
            a - (uint64_t)(uintptr_t)h->cpu < h->size) {
            return slot;
        }
    }
    return 0;
}

/* Shaders on their way to the service thread: a few at a time, as game
   threads have no heap. */
typedef struct {
    NvnPrekey e[64];
    uint32_t n, slot;
    uint64_t given; /* bytes of code given back for them */
} PrekeyBatch;

static void prekey_send(PrekeyBatch *b)
{
    if (b->n) {
        NvnCall c = {.op = NC_SHADER_POOL, .a = {b->n, b->slot}, .p = {b->e}};
        rpc(&c);
        b->given += c.a[2];
        b->n = 0;
    }
}

typedef enum { PREKEY_DONE, PREKEY_HAD, PREKEY_NO, PREKEY_KINDS } Prekeyed;

/* Keys one stage of the file whose code is at cpu in pool h. copied: the pool
   holds a copy of the file's code, which must be the same. */
static Prekeyed prekey_stage(PrekeyBatch *b, const NvnPoolHost *h, const BnshStage *s,
                             uint64_t cpu, bool copied)
{
    const uint64_t off = cpu - (uint64_t)(uintptr_t)h->cpu;
    if (!fits(off, s->ncode, h->size) || (copied && !s->in_file)) {
        return PREKEY_NO;
    }
    CtlHash ctl;
    uint64_t key;
    ctl_hash(&ctl, s->ctl);
    if (key_get(h->gpu + off, s->ncode, ctl.id.all, &key, NULL)) {
        return PREKEY_HAD;
    }
    const uint8_t *code = (const uint8_t *)(uintptr_t)cpu;
    if (o2n_nvn_code_gone(cpu, s->ncode)) {
        /* A variant of one keyed before. */
        if (!key_by_memory(cpu, s->ncode, ctl.id.family, &key)) {
            return PREKEY_NO;
        }
    } else {
        if (copied && o2n_memcmp(code, (const void *)(uintptr_t)s->code, s->ncode)) {
            return PREKEY_NO;
        }
        key = shader_sha(&ctl, code, s->ncode);
    }
    if (!key_put(h->gpu + off, s->ncode, &ctl.id, key, cpu, KEY_AHEAD)) {
        return PREKEY_NO; /* the table is full: its code has to stay */
    }
    uint32_t c1 = o2n_rd32(s->ctl + 0x40);
    b->e[b->n++] = (NvnPrekey){cpu, s->ncode, c1 < s->ncode ? c1 : s->ncode, key};
    if (b->n == sizeof(b->e) / sizeof(b->e[0])) {
        prekey_send(b);
    }
    return PREKEY_DONE;
}

/* The record of the shader whose control section is at ctl, by a walk of its
   own; false: the file has none. *seen: how many others it looked at. */
static bool bnsh_record(BnshWalk w, const uint8_t *ctl, BnshStage *s, uint32_t *seen)
{
    for (; bnsh_next(&w, s); ++*seen) {
        if (s->ctl == ctl) {
            return true;
        }
    }
    return false;
}

/* Keys all shaders of the file that w is at the start of. Their code is
   `moved` bytes on from where the records say. */
static void prekey_file(BnshWalk *w, const NvnPoolHost *h, uint32_t slot, uint64_t moved)
{
    static uint32_t files;
    PrekeyBatch b;
    b.n = 0; /* not all of it: it is large */
    b.slot = slot;
    b.given = 0;
    uint32_t count[PREKEY_KINDS] = {0};
    BnshStage s;
    while (bnsh_next(w, &s)) {
        count[prekey_stage(&b, h, &s, s.code + moved, moved != 0)]++;
    }
    prekey_send(&b);
    const uint32_t before = __atomic_fetch_add(&files, 1, __ATOMIC_RELAXED);
    if (log_due(before, 7)) {
        O2N_INFO("NVN: shader code pool %u (%lu KiB) has a BNSH file (%s): %u of its shaders keyed "
                 "ahead, %u not, %lu KiB of code given back; %u such pools so far",
                 slot, (unsigned long)(h->size >> 10),
                 moved ? "with a copy of its code" : "in place", count[PREKEY_DONE],
                 count[PREKEY_NO] + w->skipped, (unsigned long)(b.given >> 10), before + 1);
    }
}

/* A shader with its code at cpu and its control section at ctl was keyed: if
   it is the first in its pool, keys the rest of its file. */
static void code_pool_prekey(uint64_t cpu, const uint8_t *ctl)
{
    static uint32_t missed;
    const uint32_t slot = code_pool_at(cpu);
    NvnPoolHost *const h = pool_at(slot);
    if (!h || __atomic_exchange_n(&h->prekeyed, 1, __ATOMIC_ACQ_REL)) { /* once for each pool */
        return;
    }
    const O2nCommit *const c = &g_o2n_commit;
    const uint64_t at = (uint64_t)(uintptr_t)ctl, pool = (uint64_t)(uintptr_t)h->cpu;
    BnshWalk w = {.at = bnsh_before(c, at), .pool = pool, .pool_size = h->size};
    const char *why = bnsh_open(c, &w, at);
    /* First the record of this very shader: without it the file is not known
       to be the pool's. It also tells where the code is in the pool: the
       records either point there, or into the file, of whose code the pool
       has a copy. */
    BnshStage s;
    uint32_t seen = 0;
    if (!why && !bnsh_record(w, ctl, &s, &seen)) {
        why = "its BNSH file has the first shader in none of its stage records";
    }
    if (!why) {
        prekey_file(&w, h, slot, cpu - s.code);
        return;
    }
    const uint32_t before = __atomic_fetch_add(&missed, 1, __ATOMIC_RELAXED);
    if (log_due(before, 7)) {
        O2N_INFO("NVN: shader pool %u (%lu KiB at 0x%lx) not keyed ahead: %s (control "
                 "section at 0x%lx, %s lazy memory; header at 0x%lx; %u stage records); its "
                 "code goes back shader by shader (%u such pools)",
                 slot, (unsigned long)(h->size >> 10), (unsigned long)pool, why, (unsigned long)at,
                 o2n_commit_inside(c, at) ? "in" : "outside", (unsigned long)w.at, seen,
                 before + 1);
    }
}
