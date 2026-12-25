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

/* Copies at most max keys from an option's list; returns how many. */
static uint32_t keys_set(uint64_t *list, uint32_t max, const uint64_t *keys, uint32_t n)
{
    n = n > max ? max : n;
    memcpy(list, keys, n * sizeof(*list));
    return n;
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

/* --- shader pack ---------------------------------------------------------------- */

/* The game's folder on the SD card: its packs, captures and lists. */
static char g_game_dir[O2N_PATH_MAX];

const char *o2n_nvn_game_dir(void)
{
    return g_game_dir;
}

void o2n_nvn_set_game_dir(const char *path)
{
    snprintf(g_game_dir, sizeof(g_game_dir), "%s", path);
}

/* The path of a file in the game's folder, good until the next call; NULL: too
   long. Service thread. */
static const char *game_path(const char *name)
{
    static char path[O2N_PATH_MAX];
    const int n = snprintf(path, sizeof(path), "%s/%s", g_game_dir, name);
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

/* Logs and captures go to the game's log folder (o2n_log_dir). */
static FILE *log_fopen(const char *name, const char *mode)
{
    char where[O2N_PATH_MAX];
    const int n = snprintf(where, sizeof(where), "%s/%s", o2n_log_dir(), name);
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

/* Packs and the storage slot table begin alike: a header, then its count of
   records, `least` to `most` of them and `each` bytes long. Returns those, from
   malloc, and the header in *h. NULL: *h is not of this kind (its count is 0
   then), or the records are not all there. */
static void *pack_table(FILE *f, const char *magic, uint32_t least, uint32_t most, size_t each,
                        O2nPackHeader *h)
{
    if (fread(h, sizeof(*h), 1, f) != 1 || memcmp(h->magic, magic, sizeof(h->magic)) != 0 ||
        h->count < least || h->count > most) {
        h->count = 0;
        return NULL;
    }
    void *recs = malloc(h->count * each + 1); /* no NULL for an empty table */
    if (recs && fread(recs, each, h->count, f) != h->count) {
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
    uint32_t count;
    uint32_t scratch;    /* what its graphics shaders need at most, per warp */
} PackPart;
static PackPart g_packs[O2N_PACK_PARTS + 1];
static uint32_t g_npacks;
static bool g_fix_open;

static bool from_fix(const PackPart *part)
{
    return g_fix_open && part == g_packs;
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
    O2nPackIndex *const index =
        pack_table(f, O2N_PACK_MAGIC, 1, O2N_PACK_MAX, sizeof(*index), &head);
    if (!index) {
        if (head.count) {
            O2N_ERR("NVN: could not read the index of shader pack %s (%u entries)", path,
                    head.count);
        } else {
            O2N_ERR("NVN: %s is not a shader pack", path);
        }
        fclose(f);
        return false;
    }
    const bool told = head.gfx_scratch & O2N_PACK_SCRATCH_SET;
    const uint32_t scratch =
        told ? head.gfx_scratch & ~O2N_PACK_SCRATCH_SET : QUEUE_SCRATCH_DEFAULT;
    g_packs[g_npacks++] = (PackPart){.f = f, .path = strdup(path), .index = index,
                                     .count = head.count, .scratch = scratch};
    if (!told) {
        O2N_INFO("NVN: %s holds %u shaders; the pack is of an older kind, so 0x%x per warp is "
                 "assumed as graphics scratch",
                 path, head.count, scratch);
    } else {
        O2N_INFO("NVN: %s holds %u shaders, which need up to 0x%x of graphics scratch per warp",
                 path, head.count, scratch);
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
    g_sbuf_fix = pack_table(f, O2N_SBUF_MAGIC, 0, O2N_SBUF_MAX, sizeof(*g_sbuf_fix), &head);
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

/* Options about single shaders, set at boot before the game has a device. */

/* shader_swap (game.ini): the game's shader `from` is loaded as the pack's
   module `to`. Of two for one shader the first counts. */
static struct {
    uint32_t n;
    struct {
        uint64_t from, to;
    } pair[O2N_SHADER_SWAP_MAX];
} g_swaps;

void o2n_nvn_set_shader_swaps(const uint64_t *from, const uint64_t *to, uint32_t n)
{
    g_swaps.n = n < O2N_SHADER_SWAP_MAX ? n : O2N_SHADER_SWAP_MAX;
    for (uint32_t i = 0; i < g_swaps.n; i++) {
        g_swaps.pair[i].from = from[i];
        g_swaps.pair[i].to = to[i];
    }
}

/* The key in the pack for the game's shader key. */
static uint64_t pack_key(uint64_t key)
{
    uint32_t i = 0;
    while (i < g_swaps.n && g_swaps.pair[i].from != key) {
        i++;
    }
    return i < g_swaps.n ? g_swaps.pair[i].to : key;
}

/* shader_depth_off (o2n/config.h): pixel shaders that are to write no depth. */
static struct {
    uint32_t n;
    uint64_t key[O2N_SHADER_DEPTH_OFF_MAX];
} g_no_depth;

void o2n_nvn_set_shader_depth_off(const uint64_t *keys, uint32_t n)
{
    g_no_depth.n = keys_set(g_no_depth.key, O2N_SHADER_DEPTH_OFF_MAX, keys, n);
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
static void note_missing(uint64_t key)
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
