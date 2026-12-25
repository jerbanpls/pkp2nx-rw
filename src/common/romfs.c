// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/romfs.h>
#include <o2n/util.h>
#include <stdlib.h>
#include <string.h>

uint32_t o2n_romfs_hash(uint32_t parent, const char *name, size_t len)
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
uint32_t o2n_romfs_buckets(uint32_t n)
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
        return (O2nRomfsSpan){.kind = O2N_ROMFS_SPAN_MEM,
                              .len = sizeof img->header - off,
                              .mem = &img->header[off]};
    if (off >= img->meta_offset)
        return (O2nRomfsSpan){.kind = O2N_ROMFS_SPAN_MEM,
                              .len = img->size - off,
                              .mem = &img->meta[off - img->meta_offset]};

    /* The files, with padding before, between and behind them. */
    uint64_t next = img->meta_offset;
    if (img->file_count) {
        const uint32_t at = file_near(img, off);
        const O2nRomfsFile *const f = &img->files[at];
        if (off < f->offset) {
            next = f->offset;
        } else {
            const uint64_t in = off - f->offset;
            if (in < f->size)
                return (O2nRomfsSpan){.kind = O2N_ROMFS_SPAN_FILE,
                                      .len = f->size - in,
                                      .file = at,
                                      .file_off = in};
            if (at + 1 < img->file_count) next = f[1].offset;
        }
    }
    return (O2nRomfsSpan){.kind = O2N_ROMFS_SPAN_ZERO, .len = next - off};
}

bool o2n_romfs_span(const O2nRomfsImage *img, uint64_t off, uint64_t len, O2nRomfsSpan *s)
{
    if (off >= img->size) return false;
    *s = stretch(img, off);
    if (len < s->len) s->len = len;
    return true;
}

/* The length of the name without the ending of a file in parts; 0: it is none. */
size_t o2n_romfs_parts_base(const char *name)
{
    static const char ending[] = O2N_ROMFS_PARTS_SUFFIX;
    const size_t all = o2n_strlen(name);
    if (all < sizeof ending) return 0;
    const size_t base = all - (sizeof ending - 1);
    return o2n_memcmp(name + base, ending, sizeof ending) ? 0 : base;
}

/* A part's file name is its number, written the one usual way. -1: it is not. */
int o2n_romfs_part_index(const char *name)
{
    unsigned value = 0;
    const char *s = name;
    do {
        const unsigned digit = (unsigned)(*s - '0');
        if (digit > 9 || (s != name && !value)) return -1;
        value = 10 * value + digit;
        if (value >= O2N_ROMFS_PART_MAX) return -1;
    } while (*++s);
    return (int)value;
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

int o2n_romfs_pack_open(const uint8_t *d, size_t len, O2nRomfsPackIndex *ix, char *err,
                        size_t errsz)
{
    if (len < PACK_FIXED || o2n_memcmp(d, O2N_ROMFS_PACK_MAGIC, 8))
        return o2n_refuse(err, errsz, "RomFS: invalid packed index header");
    const uint32_t count = o2n_rd32(d + 8), parts = o2n_rd32(d + 12);
    const uint8_t *const sizes = d + PACK_FIXED;
    if (count > O2N_ROMFS_PACK_MAX_ENTRIES || parts - 1u >= O2N_ROMFS_PART_MAX ||
        (len - PACK_FIXED) / 8 < parts)
        return o2n_refuse(err, errsz, "RomFS: invalid entry or part count");
    ix->count = count;
    ix->parts = parts;
    ix->data_size = o2n_rd64(d + 16);
    ix->next = PACK_FIXED + 8 * parts;
    ix->taken = 0;

    uint64_t open = ix->data_size;
    for (uint32_t i = 0; i < parts; ++i) {
        const uint64_t size = ix->sizes[i] = o2n_rd64(sizes + 8 * i);
        if (size > UINT32_MAX || size > open)
            return o2n_refuse(err, errsz, "RomFS: invalid part length");
        open -= size;
    }
    return open ? o2n_refuse(err, errsz, "RomFS: part lengths do not add up") : 0;
}

/* Whether the pack's data has the bytes of this item; a folder has none. */
static bool item_fits(const O2nRomfsPackItem *item, uint64_t data_size)
{
    if (item->dir) return !item->offset && !item->size;
    return item->offset <= data_size && item->size <= data_size - item->offset;
}

int o2n_romfs_pack_next(const uint8_t *d, size_t len, O2nRomfsPackIndex *ix,
                        O2nRomfsPackItem *it, char *err, size_t errsz)
{
    if (ix->taken == ix->count) {
        if (ix->next == len) return 0;
        return o2n_refuse(err, errsz, "RomFS: unexpected index length");
    }
    const size_t from = O2N_ALIGN_UP(ix->next, 8);
    if (from > len || len - from < ITEM_FIXED)
        return o2n_refuse(err, errsz, "RomFS: incomplete packed entry");
    const uint8_t *const row = d + from;
    const size_t room = len - from - ITEM_FIXED;
    const uint32_t kind = o2n_rd32(row + 16), flags = kind & 0xffffu;
    const O2nRomfsPackItem item = {
        .offset = o2n_rd64(row),
        .size = o2n_rd64(row + 8),
        .dir = flags == O2N_ROMFS_PACK_DIR,
        .path = (const char *)row + ITEM_FIXED,
        .path_len = kind >> 16,
    };
    if (item.path_len > room || !valid_path(item.path, item.path_len))
        return o2n_refuse(err, errsz, "RomFS: invalid packed path");
    if ((flags && !item.dir) || !item_fits(&item, ix->data_size))
        return o2n_refuse(err, errsz, "RomFS: invalid packed file range or flags");
    *it = item;
    ix->next = from + ITEM_FIXED + item.path_len;
    ++ix->taken;
    return 1;
}

int o2n_rovl_parse(const uint8_t *d, size_t n, uint64_t pack_size, O2nRovlEntry *out,
                   uint32_t max, char *err, size_t errsz)
{
    if (n < O2N_ROVL_HEADER || o2n_memcmp(d, O2N_ROVL_MAGIC, 8) ||
        o2n_rd32(d+12) != O2N_ROVL_ENTRY)
        return o2n_refuse(err, errsz, "RomFS: invalid overlay header");
    uint32_t count = o2n_rd32(d+8);
    if (count > max || count > O2N_ROVL_MAX ||
        count > (n-O2N_ROVL_HEADER)/O2N_ROVL_ENTRY)
        return o2n_refuse(err, errsz, "RomFS: invalid overlay table length");
    size_t floor = O2N_ROVL_HEADER + count*O2N_ROVL_ENTRY;
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t *r = d + O2N_ROVL_HEADER + i*O2N_ROVL_ENTRY;
        O2nRovlEntry *item = out + i;
        size_t chars = o2n_strnlen((const char *)r, O2N_ROVL_PATH);
        if (chars == O2N_ROVL_PATH || !valid_path((const char *)r, chars))
            return o2n_refuse(err, errsz, "RomFS: invalid overlay path");
        o2n_memcpy(item->path, r, chars+1);
        item->file_size = o2n_rd64(r+256);
        item->offset = o2n_rd64(r+264);
        item->length = o2n_rd64(r+272);
        item->data = o2n_rd64(r+280);
        item->check = o2n_rd64(r+288);
        if (!item->length || item->offset > item->file_size ||
            item->length > item->file_size-item->offset || item->data < floor ||
            item->data > pack_size || item->length > pack_size-item->data)
            return o2n_refuse(err, errsz, "RomFS: overlay extends outside file or pack");
        if (i) {
            O2nRovlEntry *prev = item-1;
            int order = o2n_strcmp(prev->path, item->path);
            if (order > 0 || (!order && prev->offset+prev->length > item->offset))
                return o2n_refuse(err, errsz, "RomFS: overlapping or unsorted overlays");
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
        o2n_wr32(row+4, O2N_ROMFS_EMPTY);
        if (file || i) {
            o2n_wr32(tails[parent], node->offset);
            tails[parent] = row+4;
        }
        if (file) {
            const O2nRomfsFile *f = image->files+i;
            o2n_wr64(row+8, f->offset-O2N_ROMFS_PARTITION);
            o2n_wr64(row+16, f->size);
        } else {
            o2n_wr32(row+8, O2N_ROMFS_EMPTY);
            o2n_wr32(row+12, O2N_ROMFS_EMPTY);
        }
        uint32_t bytes = node->length-node->leaf;
        const char *name = node->path+node->leaf;
        uint32_t bucket = o2n_romfs_hash(owner, name, bytes) % table.count;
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
    img->data_end = cursor;
    problem = "image tables exceed format limits";
    if (cursor > UINT64_MAX-3) goto fail;
    img->meta_offset = O2N_ALIGN_UP(cursor,4);
    uint64_t lengths[] = {4ull*o2n_romfs_buckets(nd), measure(dirs,nd,24),
                          4ull*o2n_romfs_buckets(nf), measure(files,nf,32)};
    uint64_t total = lengths[0]+lengths[1]+lengths[2]+lengths[3];
    if (total > UINT32_MAX || total > UINT64_MAX-img->meta_offset) goto fail;
    img->meta_size = (uint32_t)total;
    img->size = img->meta_offset + total;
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
        o2n_wr64(img->header+8+16*i, img->meta_offset+offset);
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
