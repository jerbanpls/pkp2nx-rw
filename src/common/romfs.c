// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/romfs.h>
#include <o2n/util.h>
#include <stdlib.h>
#include <string.h>

#define EMPTY_LINK 0xFFFFFFFFu /* in the tables: there is no more */

/* The tables' hash of a name in a folder. */
static uint32_t name_hash(uint32_t parent, const char *name, size_t len)
{
    uint32_t state = parent ^ 123456789u;
    for (size_t i = 0; i < len; ++i) {
        state = (state << 27) | (state >> 5);
        state ^= (uint8_t)name[i];
    }
    return state;
}

/* The format's own rule for the size of a hash table: below 19 the next odd number,
 * at least 3; from there on the next that none of these divides. 0: too large. */
static uint32_t table_buckets(uint32_t n)
{
    static const uint8_t primes[] = {3, 5, 7, 11, 13, 17};
    if (n < 19) return n < 3 ? 3 : n | 1u;
    uint64_t size = n | 1u;
    for (size_t p = 0; p < O2N_ARRAY_SIZE(primes);) {
        if (size % primes[p]) {
            ++p;
        } else {
            size += 2;
            p = 0;
        }
    }
    return size <= UINT32_MAX ? (uint32_t)size : 0;
}

/* The last file that starts at or before off, or the first one: files of no bytes share
 * their start with the next. The steps depend on the number of files alone. */
static uint32_t file_near(const O2nRomfsImage *img, uint64_t off)
{
    uint32_t base = 0;
    for (uint32_t width = img->file_count; width > 1; width -= width / 2) {
        const uint32_t probe = base + width / 2;
        base = img->files[probe].offset <= off ? probe : base;
    }
    return base;
}

/* What stands in the image from off up to the next change, however long. */
static O2nRomfsSpan stretch(const O2nRomfsImage *img, uint64_t off)
{
    if (off < sizeof img->header)
        return (O2nRomfsSpan){.len = sizeof img->header - off,
                              .mem = &img->header[off]};
    const uint64_t tables = img->size - img->meta_size;
    if (off >= tables)
        return (O2nRomfsSpan){.len = img->size - off, .mem = &img->meta[off - tables]};

    /* The files, with padding before, between and behind them. */
    uint64_t next = tables;
    if (img->file_count) {
        const uint32_t at = file_near(img, off);
        const O2nRomfsFile *const f = &img->files[at];
        if (off < f->offset) {
            next = f->offset;
        } else {
            const uint64_t in = off - f->offset;
            if (in < f->size)
                return (O2nRomfsSpan){.len = f->size - in, .file = f, .file_off = in};
            if (at + 1 < img->file_count) next = f[1].offset;
        }
    }
    return (O2nRomfsSpan){.len = next - off};
}

bool o2n_romfs_span(const O2nRomfsImage *img, uint64_t off, uint64_t len, O2nRomfsSpan *s)
{
    if (off >= img->size) return false;
    *s = stretch(img, off);
    if (len < s->len) s->len = len;
    return true;
}

char *o2n_romfs_parts_suffix(const char *name)
{
    static const char ending[] = O2N_ROMFS_PARTS_SUFFIX;
    const size_t all = o2n_strlen(name);
    if (all < sizeof ending) return NULL; /* a name before it, too */
    const char *const at = name + all - (sizeof ending - 1);
    return o2n_memcmp(at, ending, sizeof ending) ? NULL : (char *)at;
}

/* A part's file name is its number, written the one usual way. */
bool o2n_romfs_part_seen(uint64_t *seen, const char *name)
{
    unsigned value = 0;
    const char *s = name;
    do {
        const unsigned digit = (unsigned)(*s - '0');
        if (digit > 9 || (s != name && !value)) return false;
        value = 10 * value + digit;
        if (value >= O2N_ROMFS_PART_MAX) return false;
    } while (*++s);
    *seen |= 1ull << value;
    return true;
}

bool o2n_romfs_part_at(const uint64_t *sizes, uint32_t n, uint64_t off, O2nRomfsPartSpot *spot)
{
    for (uint32_t part = 0; part < n; off -= sizes[part++]) {
        if (off >= sizes[part]) continue;
        *spot = (O2nRomfsPartSpot){.part = part, .offset = off, .left = sizes[part] - off};
        return true;
    }
    return false;
}

static bool valid_path(const char *path, size_t bytes)
{
    if (!bytes || bytes >= O2N_ROMFS_PATH_MAX || path[bytes-1] == '/') return false;
    for (size_t i = 0; i < bytes; ++i) {
        if (!path[i] || (path[i] == '/' && (!i || path[i-1] == '/'))) return false;
    }
    return true;
}

/* An index of a pack: magic, entries, parts, bytes of data; the size of each part; then
 * the entries, each at the next multiple of 8: offset, size, flags and length of the path
 * in one word, path. */
enum { PACK_FIXED = 24, ITEM_FIXED = 20 };

static bool pack_bad(O2nRomfsPack *pack, const char *why)
{
    pack->wrong = why;
    return false;
}

bool o2n_romfs_pack_begin(O2nRomfsPack *pack, const uint8_t *index, size_t len)
{
    *pack = (O2nRomfsPack){.index = index, .len = len};
    if (len < PACK_FIXED || o2n_memcmp(index, O2N_ROMFS_PACK_MAGIC, 8))
        return pack_bad(pack, "RomFS: invalid packed index header");
    pack->count = o2n_rd32(index + 8);
    pack->parts = o2n_rd32(index + 12);
    if (pack->count > O2N_ROMFS_PACK_MAX_ENTRIES || pack->parts - 1u >= O2N_ROMFS_PART_MAX ||
        (len - PACK_FIXED) / 8 < pack->parts)
        return pack_bad(pack, "RomFS: invalid entry or part count");
    pack->data_size = o2n_rd64(index + 16);
    pack->next = PACK_FIXED + 8 * pack->parts;

    uint64_t open = pack->data_size;
    for (uint32_t i = 0; i < pack->parts; ++i) {
        const uint64_t size = pack->sizes[i] = o2n_rd64(index + PACK_FIXED + 8 * i);
        if (size > UINT32_MAX || size > open)
            return pack_bad(pack, "RomFS: invalid part length");
        open -= size;
    }
    return open ? pack_bad(pack, "RomFS: part lengths do not add up") : true;
}

/* Whether the pack's data has the bytes of this item; a folder has none. */
static bool item_fits(const O2nRomfsPackItem *item, uint64_t data_size)
{
    if (item->dir) return !item->offset && !item->size;
    return item->offset <= data_size && item->size <= data_size - item->offset;
}

bool o2n_romfs_pack_item(O2nRomfsPack *pack, O2nRomfsPackItem *item)
{
    if (pack->taken == pack->count)
        return pack->next == pack->len ? false
                                       : pack_bad(pack, "RomFS: unexpected index length");
    const size_t from = O2N_ALIGN_UP(pack->next, 8);
    if (from > pack->len || pack->len - from < ITEM_FIXED)
        return pack_bad(pack, "RomFS: incomplete packed entry");
    const uint8_t *const row = pack->index + from;
    const size_t room = pack->len - from - ITEM_FIXED;
    const uint32_t kind = o2n_rd32(row + 16), flags = kind & 0xffffu;
    const O2nRomfsPackItem found = {
        .offset = o2n_rd64(row),
        .size = o2n_rd64(row + 8),
        .dir = flags == O2N_ROMFS_PACK_DIR,
        .path = (const char *)row + ITEM_FIXED,
        .path_len = kind >> 16,
    };
    if (found.path_len > room || !valid_path(found.path, found.path_len))
        return pack_bad(pack, "RomFS: invalid packed path");
    if ((flags && !found.dir) || !item_fits(&found, pack->data_size))
        return pack_bad(pack, "RomFS: invalid packed file range or flags");
    *item = found;
    pack->next = from + ITEM_FIXED + found.path_len;
    ++pack->taken;
    return true;
}

static int rovl_bad(const char **wrong, const char *why)
{
    *wrong = why;
    return -1;
}

int o2n_rovl_parse(const uint8_t *d, size_t n, uint64_t pack_size, O2nRovlEntry *out,
                   uint32_t max, const char **wrong)
{
    if (n < O2N_ROVL_HEADER || o2n_memcmp(d, O2N_ROVL_MAGIC, 8) ||
        o2n_rd32(d+12) != O2N_ROVL_ENTRY)
        return rovl_bad(wrong, "RomFS: invalid overlay header");
    uint32_t count = o2n_rd32(d+8);
    if (count > max || count > O2N_ROVL_MAX ||
        count > (n-O2N_ROVL_HEADER)/O2N_ROVL_ENTRY)
        return rovl_bad(wrong, "RomFS: invalid overlay table length");
    size_t floor = O2N_ROVL_HEADER + count*O2N_ROVL_ENTRY;
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t *r = d + O2N_ROVL_HEADER + i*O2N_ROVL_ENTRY;
        O2nRovlEntry *item = out + i;
        size_t chars = o2n_strnlen((const char *)r, O2N_ROVL_PATH);
        if (chars == O2N_ROVL_PATH || !valid_path((const char *)r, chars))
            return rovl_bad(wrong, "RomFS: invalid overlay path");
        *item = (O2nRovlEntry){
            .path = (const char *)r,
            .file_size = o2n_rd64(r+256),
            .check = o2n_rd64(r+288),
            .range = {.offset = o2n_rd64(r+264), .length = o2n_rd64(r+272),
                      .data = o2n_rd64(r+280)},
        };
        const O2nRovl *const range = &item->range;
        if (!range->length || range->offset > item->file_size ||
            range->length > item->file_size-range->offset || range->data < floor ||
            range->data > pack_size || range->length > pack_size-range->data)
            return rovl_bad(wrong, "RomFS: overlay extends outside file or pack");
        if (i) {
            const O2nRovlEntry *prev = item-1;
            int order = o2n_strcmp(prev->path, item->path);
            if (order > 0 || (!order && prev->range.offset+prev->range.length > range->offset))
                return rovl_bad(wrong, "RomFS: overlapping or unsorted overlays");
        }
    }
    return (int)count;
}

/* The first overlay that does not end before byte off of the entry, as they are
 * sorted; n if all do. */
static uint32_t first_overlay(const O2nRovl *ov, uint32_t n, uint32_t entry, uint64_t off)
{
    uint32_t first = 0;
    while (n) { /* so many are left to look at, from first on */
        uint32_t half = n/2;
        const O2nRovl *mid = ov + first + half;
        bool before = mid->entry == entry ? mid->offset + mid->length <= off : mid->entry < entry;
        first += before ? half+1 : 0;
        n = before ? n-half-1 : half;
    }
    return first;
}

uint64_t o2n_rovl_piece(const O2nRovl *ov, uint32_t n, uint32_t entry, uint64_t off, uint64_t len,
                        uint64_t *pack, uint32_t *index)
{
    const uint32_t at = first_overlay(ov, n, entry, off);
    const O2nRovl *next = ov + at;
    uint64_t same = len; /* from off on, bytes that come from one place */
    *pack = UINT64_MAX;
    *index = UINT32_MAX;
    if (at < n && next->entry == entry) {
        if (off < next->offset) {
            same = next->offset - off;
        } else {
            *index = at;
            *pack = next->data + (off - next->offset);
            same = next->length - (off - next->offset);
        }
    }
    return len < same ? len : same;
}

/* Boot-time builder. Paths are non-owning slices of the input, including
 * the implicit parent directories. Offsets are relative to each table. */
typedef struct {
    const char *path;
    uint32_t length, leaf, source, offset;
} Node;

static int compare_nodes(const void *left, const void *right)
{
    const Node *a = left, *b = right;
    size_t shared = a->length < b->length ? a->length : b->length;
    int order = o2n_memcmp(a->path, b->path, shared);
    return order ? order : (int)a->length - (int)b->length;
}

static uint32_t locate(Node *dirs, uint32_t n, const Node *key)
{
    uint32_t low = 0;
    while (low < n) {
        uint32_t at = low + (n-low)/2;
        if (compare_nodes(dirs+at, key) < 0) low = at+1;
        else n = at;
    }
    return low;
}

static uint64_t measure(Node *nodes, uint32_t count, unsigned fixed)
{
    uint64_t bytes = 0;
    for (uint32_t i = 0; i < count; ++i) {
        Node *node = nodes + i;
        node->offset = (uint32_t)bytes;
        bytes += fixed + O2N_ALIGN_UP(node->length - node->leaf, 4);
    }
    return bytes;
}

typedef struct {
    uint8_t *buckets, *records;
    uint32_t count;
} Table;

/* The current tail points at the field that should hold the next
 * sibling. Initially this is the parent's first-child field. */
static void serialize(Table table, Table directories, Node *dirs, Node *nodes,
                      uint32_t count, O2nRomfsImage *image, uint8_t **tails, bool file)
{
    unsigned fixed = file ? 32 : 24;
    for (uint32_t i = 0; i < image->dir_count; ++i)
        tails[i] = directories.records + dirs[i].offset + (file ? 12 : 8);
    for (uint32_t i = 0; i < count; ++i) {
        Node *node = nodes+i;
        Node key = {.path=node->path, .length=node->leaf ? node->leaf-1 : 0};
        uint32_t parent = locate(dirs, image->dir_count, &key);
        uint32_t owner = dirs[parent].offset;
        uint8_t *row = table.records + node->offset;
        o2n_wr32(row, owner);
        o2n_wr32(row+4, EMPTY_LINK);
        if (file || i) {
            o2n_wr32(tails[parent], node->offset);
            tails[parent] = row+4;
        }
        if (file) {
            const O2nRomfsFile *f = image->files+i;
            o2n_wr64(row+8, f->offset-O2N_ROMFS_PARTITION);
            o2n_wr64(row+16, f->size);
        } else {
            o2n_wr32(row+8, EMPTY_LINK);
            o2n_wr32(row+12, EMPTY_LINK);
        }
        uint32_t bytes = node->length-node->leaf;
        const char *name = node->path+node->leaf;
        uint32_t bucket = name_hash(owner, name, bytes) % table.count;
        uint8_t *head = table.buckets + bucket*4;
        o2n_wr32(row+fixed-8, o2n_rd32(head));
        o2n_wr32(head, node->offset);
        o2n_wr32(row+fixed-4, bytes);
        o2n_memcpy(row+fixed, name, bytes);
    }
}

void o2n_romfs_free(O2nRomfsImage *img)
{
    free(img->meta);
    free(img->files);
    *img = (O2nRomfsImage){0};
}

int o2n_romfs_build(const O2nRomfsEntry *entries, uint32_t count, O2nRomfsImage *img, char *err,
                    size_t errsz)
{
    *img = (O2nRomfsImage){0};
    const char *problem = "not enough memory for image tables";
    Node *dirs = NULL, *files = NULL;
    uint8_t **tails = NULL;
    size_t slots = 1;
    for (uint32_t i = 0; i < count; ++i) {
        const char *path = entries[i].path;
        if (!path || !valid_path(path, o2n_strlen(path)))
            return o2n_refuse(err, errsz, "RomFS: invalid relative path");
        slots += entries[i].dir;
        for (; *path; ++path) slots += *path == '/';
    }
    if (slots > UINT32_MAX) return o2n_refuse(err, errsz, "RomFS: too many directory paths");
    dirs = calloc(slots, sizeof *dirs);
    files = calloc(count ? count : 1, sizeof *files);
    if (!dirs || !files) goto fail;
    dirs[0].path = "";
    uint32_t nd = 1, nf = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const char *path = entries[i].path;
        uint32_t leaf = 0;
        for (uint32_t j = 0; ; ++j) {
            if (path[j] && path[j] != '/') continue;
            Node node = {path, j, leaf, i, 0};
            if (path[j] || entries[i].dir) dirs[nd++] = node;
            else files[nf++] = node;
            if (!path[j]) break;
            leaf = j+1;
        }
    }
    qsort(dirs, nd, sizeof *dirs, compare_nodes);
    qsort(files, nf, sizeof *files, compare_nodes);
    uint32_t unique = 1;
    for (uint32_t i = 1; i < nd; ++i)
        if (compare_nodes(dirs+unique-1, dirs+i)) dirs[unique++] = dirs[i];
    nd = unique;
    img->dir_count = nd;
    img->file_count = nf;
    tails = calloc(nd, sizeof *tails);
    if (nf) img->files = calloc(nf, sizeof *img->files);
    if (!tails || (nf && !img->files)) goto fail;

    uint64_t cursor = O2N_ROMFS_PARTITION;
    for (uint32_t i = 0; i < nf; ++i) {
        Node *file = files+i;
        uint32_t found = locate(dirs, nd, file);
        if ((i && !compare_nodes(file-1, file)) ||
            (found < nd && !compare_nodes(dirs+found, file))) {
            problem = "duplicate or conflicting file path";
            goto fail;
        }
        uint64_t bytes = entries[file->source].size;
        problem = "image is too large";
        if (cursor > UINT64_MAX-15) goto fail;
        cursor = O2N_ALIGN_UP(cursor,16);
        if (bytes > UINT64_MAX-cursor) goto fail;
        img->files[i] = (O2nRomfsFile){cursor,bytes,file->source};
        cursor += bytes;
    }
    problem = "image tables exceed format limits";
    if (cursor > UINT64_MAX-3) goto fail;
    const uint64_t tables = O2N_ALIGN_UP(cursor,4); /* right after the files */
    uint64_t lengths[] = {4ull*table_buckets(nd), measure(dirs,nd,24),
                          4ull*table_buckets(nf), measure(files,nf,32)};
    uint64_t total = lengths[0]+lengths[1]+lengths[2]+lengths[3];
    if (total > UINT32_MAX || total > UINT64_MAX-tables) goto fail;
    img->meta_size = (uint32_t)total;
    img->size = tables + total;
    img->meta = calloc(1, total);
    if (!img->meta) {
        problem = "not enough memory for metadata";
        goto fail;
    }
    o2n_wr64(img->header, sizeof img->header);
    o2n_wr64(img->header+72, O2N_ROMFS_PARTITION);
    uint8_t *regions[4];
    size_t offset = 0;
    for (unsigned i = 0; i < 4; ++i) {
        regions[i] = img->meta+offset;
        if (!(i&1)) o2n_memset(regions[i], 255, lengths[i]);
        o2n_wr64(img->header+8+16*i, tables+offset);
        o2n_wr64(img->header+16+16*i, lengths[i]);
        offset += lengths[i];
    }
    Table directory = {regions[0],regions[1],lengths[0]/4};
    Table file = {regions[2],regions[3],lengths[2]/4};
    serialize(directory, directory, dirs, dirs, nd, img, tails, false);
    serialize(file, directory, dirs, files, nf, img, tails, true);
    problem = NULL;
fail:
    free(tails);
    free(files);
    free(dirs);
    if (!problem) return 0;
    o2n_romfs_free(img);
    return o2n_refuse(err, errsz, "RomFS: %s", problem);
}
