/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- lists and sets of shader keys ---------------------------------------------- */

/* Where key is among the n of list; n: it is not there. */
static uint32_t key_index(const uint64_t *list, uint32_t n, uint64_t key)
{
    uint32_t i = 0;
    while (i < n && list[i] != key) {
        i++;
    }
    return i;
}

/* The first of n records, `stride` bytes each and sorted by the key they
   begin with, that has this key. NULL: none. */
static const void *key_search(const void *recs, uint32_t n, size_t stride, uint64_t key)
{
    const uint8_t *r = recs;
    uint32_t at = 0;
    for (uint32_t end = n; at < end;) {
        const uint32_t mid = at + (end - at) / 2;
        if (*(const uint64_t *)(r + mid * stride) >= key) {
            end = mid;
        } else {
            at = mid + 1;
        }
    }
    r += at * stride;
    return at < n && *(const uint64_t *)r == key ? r : NULL;
}

/* A set of keys: `size` places, a power of two, 0 for a free one. It is filled
   to a half at most, so that a search ends soon; later keys are not taken. */
typedef struct {
    uint64_t *key;
    uint32_t size, n;
} KeySet;

static inline uint32_t key_home(uint64_t key, uint32_t size)
{
    return (uint32_t)(key ^ key >> 29) & (size - 1);
}

/* The place of key, or the free one where it belongs. */
static uint32_t key_place(const KeySet *s, uint64_t key)
{
    uint32_t i = key_home(key, s->size);
    while (s->key[i] && s->key[i] != key) {
        i = (i + 1) & (s->size - 1);
    }
    return i;
}

/* Puts key in as the set's n-th: its place, or -1 if it was there or is not
   taken. */
static int32_t key_add(KeySet *s, uint64_t key)
{
    if (!key || s->n >= s->size / 2) {
        return -1;
    }
    const uint32_t i = key_place(s, key);
    if (s->key[i]) {
        return -1;
    }
    s->key[i] = key;
    s->n++;
    return (int32_t)i;
}

/* --- the shader pack and the files beside it ------------------------------------------- */

/* The path of a file in the game's folder, good until the next call; NULL: too
   long. Service thread. */
static const char *game_path(const char *name)
{
    static char path[O2N_PATH_MAX];
    const int n = snprintf(path, sizeof(path), "%s/%s", g_o2n_gfx.game_dir, name);
    return n < (int)sizeof(path) ? path : NULL;
}

/* Opens a file that is read in large pieces, each one request to the SD
   card. Through stdio's buffer it would be a request for each KiB, as libnx
   names no block size and newlib then takes 1 KiB: hundreds for the index of
   a pack. */
static FILE *open_unbuffered(const char *path)
{
    FILE *const f = fopen(path, "rb");
    if (!f) {
        return NULL;
    }
    setvbuf(f, NULL, _IONBF, 0);
    return f;
}

/* Logs and captures go to the game's log folder (o2n_log_path). */
static FILE *log_fopen(const char *name, const char *mode)
{
    char where[O2N_PATH_MAX];
    const int n = o2n_log_path(where, sizeof(where), "%s", name);
    return n > 0 ? fopen(where, mode) : NULL;
}

/* The lists of shaders a run leaves in the log folder, for a look and for the
   offline tools: those no pack has, those loaded, what images are used as. */
enum { LIST_MISSING, LIST_LOADED, LIST_IMAGES, LISTS };
static struct {
    const char *name;
    FILE *f;
} g_lists[LISTS] = {
    [LIST_MISSING] = {.name = "shaders-missing.txt"},
    [LIST_LOADED] = {.name = "shaders-loaded.txt"},
    [LIST_IMAGES] = {.name = "shader-images.txt"},
};

/* One of them, opened when it is first needed; NULL with log_level off, or if
   that fails. */
static FILE *list_file(uint32_t list)
{
    FILE **const f = &g_lists[list].f;
    if (!*f && o2n_log_get_level() != O2N_LOG_OFF) {
        *f = log_fopen(g_lists[list].name, "w");
    }
    return *f;
}

/* Writes all of them through to the SD card. */
static void lists_flush(void)
{
    for (uint32_t i = 0; i < LISTS; i++) {
        if (g_lists[i].f) {
            fflush(g_lists[i].f);
        }
    }
}

/* Packs and the storage slot table begin alike: a header, then their records.
   False: *h does not count `least` to `most` of them, or is no header. */
static bool pack_head(FILE *f, uint32_t least, uint32_t most, O2nPackHeader *h)
{
    return fread(h, sizeof(*h), 1, f) == 1 && h->count >= least && h->count <= most;
}

static bool pack_is(const O2nPackHeader *h, const char *magic)
{
    return memcmp(h->magic, magic, sizeof(h->magic)) == 0;
}

/* The next n records of `each` bytes, from malloc. NULL: they are not all
   there. */
static void *pack_records(FILE *f, uint32_t n, size_t each)
{
    void *recs = malloc(n * each + 1); /* no NULL for an empty table */
    if (recs && fread(recs, each, n, f) != n) {
        free(recs);
        recs = NULL;
    }
    return recs;
}

/* The open packs, searched in this order: the fix pack if there is one
   (g_fix_open), whose shaders replace those of the parts, then the parts. */
typedef struct {
    FILE *f;             /* the service thread's */
    char *path;          /* the prefetch thread opens its own */
    O2nPackIndex *index; /* sorted by key */
    O2nPackDict *shared; /* of a small pack */
    bool small;          /* its shaders have to be unpacked */
    uint32_t count;
    uint32_t scratch;    /* what its graphics shaders need at most, per warp */
} PackPart;
static PackPart g_packs[1 + O2N_PACK_PARTS]; /* in the order they are searched */
static uint32_t g_npacks;
static bool g_fix_open; /* the first of them is the fix pack */

static bool from_fix(const PackPart *part)
{
    return g_fix_open && part == g_packs;
}

/* The shared words of a small pack, whose header was just read. False: they are
   not there as they should be. */
static bool pack_shared(FILE *f, O2nPackDict **shared)
{
    O2nPackShared at;
    *shared = NULL;
    if (fread(&at, sizeof(at), 1, f) != 1 || at.size > O2N_PACK_SHARED_MAX) {
        return false;
    }
    if (!at.size) {
        return true;
    }
    const long index = ftell(f);
    void *const words = fseek(f, (long)at.off, SEEK_SET) == 0 ? pack_records(f, 1, at.size) : NULL;
    if (words) {
        *shared = o2n_pack_dict(words, at.size);
        free(words);
    }
    return *shared && fseek(f, index, SEEK_SET) == 0;
}

/* Opens a pack as the next of g_packs. Only the first part has to exist;
   whatever else is wrong is logged for any. */
static bool pack_open_part(const char *path, bool required)
{
    FILE *const f = open_unbuffered(path);
    if (!f && required) {
        O2N_ERR("NVN: %s has no shader pack, so the picture stays empty", path);
    }
    if (!f) {
        return false;
    }
    O2nPackHeader head;
    const bool counted = pack_head(f, 1, O2N_PACK_MAX, &head);
    const bool small = counted && pack_is(&head, O2N_PACK_MAGIC_SMALL);
    if (!small && !(counted && pack_is(&head, O2N_PACK_MAGIC))) {
        O2N_ERR("NVN: %s is not a shader pack this version of PKP2NX can use", path);
        fclose(f);
        return false;
    }
    O2nPackDict *shared = NULL;
    O2nPackIndex *const index = small && !pack_shared(f, &shared)
                                    ? NULL
                                    : pack_records(f, head.count, sizeof(*index));
    if (!index) {
        O2N_ERR("NVN: could not read the index of shader pack %s (%u entries%s)", path, head.count,
                !small ? "" : shared ? ", small" : ", small; its shared words failed");
        o2n_pack_dict_free(shared);
        fclose(f);
        return false;
    }
    const bool told = head.gfx_scratch & O2N_PACK_SCRATCH_SET;
    const uint32_t scratch =
        told ? head.gfx_scratch & ~O2N_PACK_SCRATCH_SET : QUEUE_SCRATCH_DEFAULT;
    g_packs[g_npacks++] = (PackPart){.f = f, .path = strdup(path), .index = index,
                                     .shared = shared, .small = small, .count = head.count,
                                     .scratch = scratch};
    if (!told) {
        O2N_INFO("NVN: %s holds %u shaders; the pack is of an older kind, so 0x%x per warp is "
                 "assumed as graphics scratch",
                 path, head.count, scratch);
    } else {
        O2N_INFO("NVN: %s holds %u shaders%s, which need up to 0x%x of graphics scratch per warp",
                 path, head.count, small ? " in small form" : "", scratch);
    }
    return true;
}

/* The entry for key in the first pack that has one, and that pack. */
static const O2nPackIndex *pack_find(uint64_t key, PackPart **part)
{
    _Static_assert(offsetof(O2nPackIndex, key) == 0, "key_search");
    for (PackPart *p = g_packs; p < g_packs + g_npacks; p++) {
        const O2nPackIndex *ix = key_search(p->index, p->count, sizeof(*ix), key);
        if (ix) {
            *part = p;
            return ix;
        }
    }
    return NULL;
}

/* What an entry takes in memory at most, by a guess for a small pack: most
   shaders shrink to a quarter or a third. */
static uint32_t pack_room(const PackPart *part, const O2nPackIndex *ix)
{
    return part->small && ix->size < O2N_PACK_SHADER_MAX ? 8 * ix->size : ix->size;
}

/* The shader that part has at ix, from malloc, *size bytes. f is the caller's
   opened file of the part and *unpacker the caller's own, as two threads read.
   *unpack_ticks grows by the time that unpacking took. NULL: the card did not
   give the bytes, there was no memory, or they are damaged. */
static uint8_t *pack_read(const PackPart *part, const O2nPackIndex *ix, FILE *f,
                          O2nUnpacker **unpacker, uint32_t *size, uint64_t *unpack_ticks)
{
    uint8_t *const buf = malloc(ix->size);
    if (!buf || fseek(f, (long)ix->off, SEEK_SET) != 0 || fread(buf, 1, ix->size, f) != ix->size) {
        free(buf);
        return NULL;
    }
    *size = ix->size;
    if (!part->small) {
        return buf;
    }
    const uint64_t start = armGetSystemTick();
    uint8_t *const shader = o2n_pack_unpack(unpacker, part->shared, buf, ix->size, size);
    *unpack_ticks += armGetSystemTick() - start;
    free(buf);
    if (!shader) {
        O2N_ERR("NVN: shader %016lx cannot be unpacked: its %u bytes at 0x%x of %s are damaged, or "
                "memory is short",
                LU(ix->key), ix->size, ix->off, part->path ? part->path : "the pack");
    }
    return shader;
}

/* The pack may come with corrections of its storage buffer slots, sorted by
   key (nvn_pack.h O2N_SBUF_NAME). */
static O2nSbufEntry *g_sbuf_fix;
static uint32_t g_sbuf_nfix;

static void sbuf_fix_open(void)
{
    const char *const path = game_path(O2N_SBUF_NAME);
    if (!path) {
        return;
    }
    FILE *const f = open_unbuffered(path);
    if (!f) {
        O2N_INFO("NVN: without %s the storage buffers keep the slots the pack gives them",
                 O2N_SBUF_NAME);
        return;
    }
    O2nPackHeader head;
    if (pack_head(f, 0, O2N_SBUF_MAX, &head) && pack_is(&head, O2N_SBUF_MAGIC)) {
        g_sbuf_fix = pack_records(f, head.count, sizeof(*g_sbuf_fix));
    }
    fclose(f);
    if (g_sbuf_fix) {
        g_sbuf_nfix = head.count;
        O2N_INFO("NVN: %s corrects the storage buffer slots of %u shaders", path, head.count);
    } else {
        O2N_ERR("NVN: %s is left out: it is not a storage slot table", path);
    }
}

/* Corrects a shader that was just made from the pack. */
static void sbuf_fix_apply(NvnShader *s)
{
    _Static_assert(offsetof(O2nSbufEntry, key) == 0, "key_search");
    const O2nSbufEntry *e = key_search(g_sbuf_fix, g_sbuf_nfix, sizeof(*e), s->key);
    const uint32_t n = !e ? 0 : e->n < 16 ? e->n : 16;
    for (uint32_t i = 0; i < n; i++) {
        for (NvnBind *b = s->sbuf; b < s->sbuf + s->nsbuf; b++) {
            if (b->binding == e->pairs[i][0]) {
                b->slot = e->pairs[i][1];
            }
        }
    }
}

/* The scratch of the first queue: what the packs' graphics shaders need. If
   none needs any, or there is no pack, it stays at the default. */
static void queue_scratch_set(void)
{
    const uint32_t align = DK_PER_WARP_SCRATCH_MEM_ALIGNMENT;
    uint32_t most = 0;
    for (const PackPart *p = g_packs; p < g_packs + g_npacks; p++) {
        most = p->scratch > most ? p->scratch : most;
    }
    if (!most) {
        return;
    }
    const uint32_t want = (most + align - 1) & ~(align - 1);
    if (want > QUEUE_SCRATCH_CEIL) {
        g_first_queue.scratch = QUEUE_SCRATCH_CEIL;
        O2N_ERR("NVN: a graphics shader of the pack wants 0x%x bytes of scratch per warp, more "
                "than the 0x%x the first queue can have; shaders like it stay unloaded",
                want, QUEUE_SCRATCH_CEIL);
    } else {
        g_first_queue.scratch = want > SMALL_SCRATCH_PER_WARP ? want : SMALL_SCRATCH_PER_WARP;
    }
}

/* The part of the pack with this number; false: it is not there, and none
   after it is looked for. */
static bool pack_part(uint32_t n)
{
    char part[32];
    snprintf(part, sizeof(part), O2N_PACK_PART_FMT, n);
    const char *const path = game_path(n ? part : O2N_PACK_NAME);
    if (path) {
        return pack_open_part(path, n == 0);
    }
    O2N_ERR("NVN: the game folder's name leaves no room for the shader pack's path");
    return false;
}

/* Opens the packs and what goes with them, at the first call. True: there is
   a pack. */
static bool pack_open(void)
{
    static bool tried;
    if (!tried) {
        tried = true; /* whatever comes of it */
        sbuf_fix_open();
        warm_read();
        const char *const fix = game_path(O2N_PACK_FIX_NAME);
        g_fix_open = fix && pack_open_part(fix, false);
        for (uint32_t n = 0; n < O2N_PACK_PARTS && pack_part(n); n++) {
        }
        queue_scratch_set();
    }
    return g_npacks != 0;
}

/* The key in the pack for the game's shader key: shader_swap (game.ini) can name
   another module for it. Of two for one shader the first counts. */
static uint64_t pack_key(uint64_t key)
{
    const O2nNvnProfile *const p = g_profile;
    for (uint32_t i = 0; i < p->swaps; i++) {
        if (p->swap[i].from == key) {
            return p->swap[i].to;
        }
    }
    return key;
}

/* --- shader code memory ----------------------------------------------------------- */

/* Blocks of CODE_BLOCK are added while shaders load. They are small so that the
   game's pools can use what shaders do not need. A shader too large for one has
   a block to itself. */
#define CODE_BLOCKS 64
#define CODE_BLOCK ((uint32_t)MIB(4))
#define CODE_LARGEST ((uint32_t)MIB(64)) /* with the tail; more comes from a broken pack */
typedef struct {
    DkMemBlock mb;
    uint32_t size, used; /* bytes */
} CodeBlock;
static struct {
    CodeBlock block[CODE_BLOCKS];
    uint32_t n;
    CodeBlock *open; /* takes shaders now; NULL: none */
} g_code;

/* Adds a block of `size` bytes, for one shader alone or for many. NULL: there
   is no memory or no place for it. */
static CodeBlock *code_block(uint32_t size, bool alone)
{
    static uint64_t all; /* never freed but with the device */
    if (g_code.n == CODE_BLOCKS) {
        ONCE("NVN: shader code memory full (%u blocks)", CODE_BLOCKS);
        return NULL;
    }
    const DkMemBlockMaker maker =
        block_maker(size, DkMemBlockFlags_Code | DkMemBlockFlags_CpuUncached |
                              DkMemBlockFlags_GpuCached);
    CodeBlock *const b = &g_code.block[g_code.n];
    *b = (CodeBlock){.mb = memblock_create(&maker), .size = size};
    if (!b->mb) {
        ONCE("NVN: could not make a block of %u KiB for shader code", size >> 10);
        return NULL;
    }
    all = g_code.n++ ? all + size : size;
    O2N_INFO("NVN: shader code block %u (%u KiB%s; %lu KiB in all)", g_code.n, size >> 10,
             alone ? ", one shader" : "", LU(all >> 10));
    return b;
}

/* Where a shader's code lies; mb NULL: nowhere. */
typedef struct {
    DkMemBlock mb;
    uint32_t off;
} CodePlace;

/* Memory for size bytes of code, for good. The GPU fetches past a shader's
   end, so a block's last DK_SHADER_CODE_UNUSABLE_SIZE bytes take none. */
static CodePlace code_place(uint32_t size)
{
    if (size > CODE_LARGEST - DK_SHADER_CODE_UNUSABLE_SIZE) {
        return (CodePlace){0};
    }
    const uint32_t room = O2N_ALIGN_UP(size, (uint32_t)DK_SHADER_CODE_ALIGNMENT);
    const uint32_t need = room + DK_SHADER_CODE_UNUSABLE_SIZE;
    CodeBlock *b = g_code.open;
    if (need > CODE_BLOCK) {
        b = code_block(O2N_ALIGN_UP(need, (uint32_t)DK_MEMBLOCK_ALIGNMENT), true);
    } else if (!b || need > b->size - b->used) {
        b = code_block(CODE_BLOCK, false);
        g_code.open = b ? b : g_code.open;
    }
    if (!b) {
        return (CodePlace){0};
    }
    const CodePlace at = {b->mb, b->used};
    b->used += room;
    return at;
}

/* The device goes: all blocks do. */
static void code_drop(void)
{
    while (g_code.n) {
        dkMemBlockDestroy(g_code.block[--g_code.n].mb);
    }
    g_code.open = NULL;
}

/* --- diagnostics: shaders a run asked for ------------------------------------------ */

/* logs/shaders-missing.txt: the keys no pack has, a hex key a line, each once.
   The next translation needs just these. */
static void shader_missing(uint64_t key)
{
    static uint64_t place[16384];
    static KeySet told = {.key = place, .size = 16384};
    FILE *const f = key_add(&told, key) >= 0 ? list_file(LIST_MISSING) : NULL;
    if (f) {
        fprintf(f, "%016lx\n", LU(key));
        if (told.n % 32 == 1) {
            fflush(f);
        }
    }
}
