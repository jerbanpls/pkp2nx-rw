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

/* Sets of keys: a table of a power of two, 0 for a free place, that is
   filled to a half at most. */
static inline uint32_t key_home(uint64_t key, uint32_t size)
{
    return (uint32_t)(key ^ key >> 29) & (size - 1);
}

/* The place of key, or the free one where it belongs. */
static uint32_t key_place(const uint64_t *set, uint32_t size, uint64_t key)
{
    uint32_t i = key_home(key, size);
    while (set[i] && set[i] != key) {
        i = (i + 1) & (size - 1);
    }
    return i;
}

/* True: key is new, and in the set now as its *n-th. */
static bool key_add(uint64_t *set, uint32_t size, uint32_t *n, uint64_t key)
{
    if (!key || *n >= size / 2) {
        return false;
    }
    const uint32_t i = key_place(set, size, key);
    if (set[i]) {
        return false;
    }
    set[i] = key;
    ++*n;
    return true;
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

/* The path of a file in the game's folder; false: too long. */
static bool game_path(char path[O2N_PATH_MAX], const char *name)
{
    return snprintf(path, O2N_PATH_MAX, "%s/%s", g_game_dir, name) < O2N_PATH_MAX;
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

/* The log *f, opened when it is first needed; NULL with log_level off, or if
   that fails. */
static FILE *log_lazy(FILE **f, const char *name)
{
    if (!*f && o2n_log_get_level() != O2N_LOG_OFF) {
        *f = log_fopen(name, "w");
    }
    return *f;
}

/* The header that packs and the storage slot table begin with. */
static bool pack_header(FILE *f, const char *magic, O2nPackHeader *h)
{
    return fread(h, sizeof(*h), 1, f) == 1 && memcmp(h->magic, magic, sizeof(h->magic)) == 0;
}

/* The open packs, searched in this order: the fix pack if there is one
   (g_fix_open), whose shaders replace those of the parts, then the parts. */
typedef struct {
    FILE *f;             /* the service thread's */
    char *path;          /* the prefetch thread opens its own */
    O2nPackIndex *index; /* sorted by key */
    uint32_t count;
} PackPart;
static PackPart g_packs[O2N_PACK_PARTS + 1];
static uint32_t g_npacks;
static bool g_fix_open;
static bool g_pack_tried;

static bool from_fix(const PackPart *part)
{
    return g_fix_open && part == g_packs;
}

/* Opens a pack as the next of g_packs. Only the first part has to exist;
   whatever else is wrong is logged for any. */
static bool pack_open_part(const char *path, bool required)
{
    O2nPackHeader h;
    O2nPackIndex *index = NULL;
    FILE *const f = open_unbuffered(path);
    if (!f && required) {
        O2N_ERR("NVN: %s has no shader pack, so the picture stays empty", path);
    }
    if (!f) {
        return false;
    }
    if (!pack_header(f, O2N_PACK_MAGIC, &h) || !h.count || h.count > O2N_PACK_MAX) {
        O2N_ERR("NVN: %s is not a shader pack", path);
        goto bad;
    }
    index = malloc(h.count * sizeof(*index));
    if (!index || fread(index, sizeof(*index), h.count, f) != h.count) {
        O2N_ERR("NVN: could not read the index of shader pack %s (%u entries)", path, h.count);
        goto bad;
    }
    g_packs[g_npacks++] = (PackPart){.f = f, .path = strdup(path), .index = index,
                                     .count = h.count};
    const bool told = h.gfx_scratch & O2N_PACK_SCRATCH_SET;
    const uint32_t scratch = told ? h.gfx_scratch & ~O2N_PACK_SCRATCH_SET : QUEUE_SCRATCH_DEFAULT;
    if (scratch > g_pack_gfx_scratch) {
        g_pack_gfx_scratch = scratch;
    }
    if (!told) {
        O2N_INFO("NVN: %s holds %u shaders; the pack is of an older kind, so 0x%x per warp is "
                 "assumed as graphics scratch",
                 path, h.count, scratch);
    } else {
        O2N_INFO("NVN: %s holds %u shaders, which need up to 0x%x of graphics scratch per warp",
                 path,
                 h.count, scratch);
    }
    return true;
bad:
    free(index);
    fclose(f);
    return false;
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

/* Its entries and their count; NULL: the file is not one. */
static O2nSbufEntry *sbuf_fix_read(FILE *f, uint32_t *n)
{
    O2nPackHeader h;
    if (!pack_header(f, O2N_SBUF_MAGIC, &h) || h.count > O2N_SBUF_MAX) {
        return NULL;
    }
    *n = h.count;
    O2nSbufEntry *e = malloc(h.count * sizeof(*e) + 1); /* no NULL for an empty table */
    if (e && fread(e, sizeof(*e), h.count, f) != h.count) {
        free(e);
        e = NULL;
    }
    return e;
}

static void sbuf_fix_open(void)
{
    char path[O2N_PATH_MAX];
    FILE *f = NULL;
    if (!game_path(path, O2N_SBUF_NAME)) {
        return;
    }
    if (!(f = open_unbuffered(path))) {
        O2N_INFO("NVN: without %s the storage buffers keep the slots the pack gives them",
                 O2N_SBUF_NAME);
        return;
    }
    uint32_t n = 0;
    g_sbuf_fix = sbuf_fix_read(f, &n);
    fclose(f);
    if (g_sbuf_fix) {
        g_sbuf_nfix = n;
        O2N_INFO("NVN: %s corrects the storage buffer slots of %u shaders", path, n);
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

/* The scratch of the first queue: what the packs' graphics shaders need. */
static void queue_scratch_set(void)
{
    const uint32_t align = DK_PER_WARP_SCRATCH_MEM_ALIGNMENT;
    const uint32_t want = (g_pack_gfx_scratch + align - 1) & ~(align - 1);
    if (want > QUEUE_SCRATCH_CEIL) {
        g_queue_scratch = QUEUE_SCRATCH_CEIL;
        O2N_ERR("NVN: a graphics shader of the pack wants 0x%x bytes of scratch per warp, more "
                "than the 0x%x the first queue can have; shaders like it stay unloaded",
                want, QUEUE_SCRATCH_CEIL);
    } else {
        g_queue_scratch = want > SMALL_SCRATCH_PER_WARP ? want : SMALL_SCRATCH_PER_WARP;
    }
}

static void warm_read(void);

/* The part of the pack with this number; false: it is not there, and none
   after it is looked for. */
static bool pack_part(uint32_t n)
{
    char path[O2N_PATH_MAX], part[32];
    snprintf(part, sizeof(part), O2N_PACK_PART_FMT, n);
    if (game_path(path, n ? part : O2N_PACK_NAME)) {
        return pack_open_part(path, n == 0);
    }
    O2N_ERR("NVN: the game folder's name leaves no room for the shader pack's path");
    return false;
}

/* Opens the packs and what goes with them, once. */
static void pack_open(void)
{
    if (g_pack_tried) {
        return;
    }
    char fix[O2N_PATH_MAX];
    uint32_t n = 0;
    g_pack_tried = true; /* whatever comes of it */
    sbuf_fix_open();
    warm_read();
    g_fix_open = game_path(fix, O2N_PACK_FIX_NAME) && pack_open_part(fix, false);
    while (n < O2N_PACK_PARTS && pack_part(n)) {
        n++;
    }
    if (g_pack_gfx_scratch) {
        queue_scratch_set();
    }
}

/* Options about single shaders, set at boot before the game has a device. */

/* shader_swap (game.ini): the game's shader `from` is loaded as the pack's
   module `to`. */
static uint32_t g_nswap;
static uint64_t g_swap_to[O2N_SHADER_SWAP_MAX];
static uint64_t g_swap_from[O2N_SHADER_SWAP_MAX];

void o2n_nvn_set_shader_swaps(const uint64_t *from, const uint64_t *to, uint32_t n)
{
    (void)keys_set(g_swap_to, O2N_SHADER_SWAP_MAX, to, n);
    g_nswap = keys_set(g_swap_from, O2N_SHADER_SWAP_MAX, from, n);
}

/* The key in the pack for the game's shader key. */
static uint64_t swap_key(uint64_t key)
{
    const uint32_t i = key_index(g_swap_from, g_nswap, key);
    return i < g_nswap ? g_swap_to[i] : key;
}

/* shader_depth_off (o2n/config.h): pixel shaders that are to write no depth. */
static uint64_t g_depth_off[O2N_SHADER_DEPTH_OFF_MAX];
static uint32_t g_ndepth_off;

void o2n_nvn_set_shader_depth_off(const uint64_t *keys, uint32_t n)
{
    g_ndepth_off = keys_set(g_depth_off, O2N_SHADER_DEPTH_OFF_MAX, keys, n);
}

/* --- shader code memory ----------------------------------------------------------- */

typedef struct {
    DkMemBlock mb;
    uint32_t size, used; /* bytes */
} CodeBlock;
static CodeBlock g_code[CODE_ARENAS];
static uint32_t g_ncode;
static int32_t g_code_cur = -1; /* the block that takes shaders now, -1: none */

/* Adds a block of `size` bytes, for one shader alone or for many. Returns
   its index, -1 if there is no memory or no place for it. */
static int32_t code_block(uint32_t size, bool alone)
{
    static uint64_t all; /* never freed but with the device */
    if (g_ncode == CODE_ARENAS) {
        ONCE("NVN: shader code memory full (%u blocks)", CODE_ARENAS);
        return -1;
    }
    const DkMemBlockMaker maker =
        block_maker(size, DkMemBlockFlags_Code | DkMemBlockFlags_CpuUncached |
                              DkMemBlockFlags_GpuCached);
    CodeBlock *const b = &g_code[g_ncode];
    *b = (CodeBlock){.mb = memblock_create(&maker), .size = size};
    if (!b->mb) {
        ONCE("NVN: could not make a block of %u KiB for shader code", size >> 10);
        return -1;
    }
    all = g_ncode ? all + size : size;
    O2N_INFO("NVN: shader code block %u (%u KiB%s; %lu KiB in all)", g_ncode + 1, size >> 10,
             alone ? ", one shader" : "", LU(all >> 10));
    return (int32_t)g_ncode++;
}

/* Memory for size bytes of code: at *off of *mb, for good. The GPU fetches
   past a shader's end, so a block's last DK_SHADER_CODE_UNUSABLE_SIZE bytes
   take none. */
static bool code_alloc(uint32_t size, DkMemBlock *mb, uint32_t *off)
{
    size = (size + DK_SHADER_CODE_ALIGNMENT - 1) & ~(DK_SHADER_CODE_ALIGNMENT - 1);
    const uint32_t need = size + DK_SHADER_CODE_UNUSABLE_SIZE;
    if (need > CODE_SHADER_MAX) {
        return false;
    }
    int32_t at = g_code_cur;
    if (at < 0 || need > g_code[at].size - g_code[at].used) {
        const bool alone = need > CODE_BLOCK;
        at = code_block(alone ? (need + DK_MEMBLOCK_ALIGNMENT - 1) & ~(DK_MEMBLOCK_ALIGNMENT - 1)
                              : CODE_BLOCK,
                        alone);
        if (at < 0) {
            return false;
        }
        g_code_cur = alone ? g_code_cur : at;
    }
    CodeBlock *const b = &g_code[at];
    *mb = b->mb;
    *off = b->used;
    b->used += size;
    return true;
}

/* --- diagnostics: shaders a run asked for ------------------------------------------ */

/* logs/shaders-missing.txt: the keys no pack has, a hex key a line. The next
   translation needs just these. */
static FILE *g_missing_file;

static void note_missing(uint64_t key)
{
    static uint32_t n;
    static uint64_t set[16384];
    if (!key_add(set, sizeof(set) / sizeof(set[0]), &n, key)) {
        return;
    }
    FILE *f = log_lazy(&g_missing_file, "shaders-missing.txt");
    if (f) {
        fprintf(f, "%016lx\n", LU(key));
        if (n % 32 == 1) {
            fflush(f);
        }
    }
}
