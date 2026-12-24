// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/romfs.h>
#include <o2n/util.h>
#include <stdlib.h>
#include <string.h>

static int reject(char *err, size_t length, const char *reason)
{
    if (err && length) o2n_snprintf(err, length, "RomFS: %s", reason);
    return -1;
}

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

bool o2n_romfs_span(const O2nRomfsImage *img, uint64_t off, uint64_t len, O2nRomfsSpan *s)
{
    if (off >= img->size) return false;
    uint64_t boundary;
    if (off >= img->meta_offset) {
        s->kind = O2N_ROMFS_SPAN_MEM;
        s->mem = img->meta + (off - img->meta_offset);
        boundary = img->size;
    } else if (off < sizeof img->header) {
        s->kind = O2N_ROMFS_SPAN_MEM;
        s->mem = img->header + off;
        boundary = sizeof img->header;
    } else {
        /* Upper bound on starts, with equal offsets going to the last
         * file (zero-length predecessors occupy no bytes). Keep the
         * search depth independent of the chosen half. */
        uint32_t base = 0, width = img->file_count;
        while (width > 1) {
            uint32_t half = width / 2;
            uint32_t probe = base + half;
            base = img->files[probe].offset <= off ? probe : base;
            width -= half;
        }
        s->kind = O2N_ROMFS_SPAN_ZERO;
        boundary = img->meta_offset;
        if (width) {
            const O2nRomfsFile *f = img->files + base;
            if (off < f->offset) boundary = f->offset;
            else if (off - f->offset < f->size) {
                s->kind = O2N_ROMFS_SPAN_FILE;
                s->file = base;
                s->file_off = off - f->offset;
                boundary = f->offset + f->size;
            } else if (base + 1 < img->file_count) boundary = f[1].offset;
        }
    }
    s->len = len < boundary-off ? len : boundary-off;
    return true;
}

size_t o2n_romfs_parts_base(const char *name)
{
    size_t size = o2n_strlen(name);
    size_t suffix = sizeof O2N_ROMFS_PARTS_SUFFIX - 1;
    if (size <= suffix || o2n_strcmp(name+size-suffix, O2N_ROMFS_PARTS_SUFFIX)) return 0;
    return size - suffix;
}

int o2n_romfs_part_index(const char *name)
{
    if (!*name || (*name == '0' && name[1])) return -1;
    unsigned value = 0;
    for (; *name; ++name) {
        if (*name < '0' || *name > '9') return -1;
        value = value * 10 + (*name - '0');
        if (value >= O2N_ROMFS_PART_MAX) return -1;
    }
    return (int)value;
}

bool o2n_romfs_part_at(const uint64_t *sizes, uint32_t n, uint64_t off, uint32_t *part,
                       uint64_t *in_part, uint64_t *left)
{
    uint32_t at = 0;
    for (; at < n && off >= sizes[at]; ++at) off -= sizes[at];
    if (at == n) return false;
    *part = at;
    *in_part = off;
    *left = sizes[at] - off;
    return true;
}

static bool valid_path(const char *path, size_t bytes)
{
    if (!bytes || bytes >= O2N_ROMFS_PATH_MAX || path[bytes-1] == '/') return false;
    for (size_t i = 0; i < bytes; ++i) {
        if (!path[i] || (path[i] == '/' && (!i || path[i-1] == '/'))) return false;
    }
    return true;
}

int o2n_romfs_pack_open(const uint8_t *d, size_t len, O2nRomfsPackIndex *ix, char *err,
                        size_t errsz)
{
    if (len < 24 || o2n_memcmp(d, O2N_ROMFS_PACK_MAGIC, 8))
        return reject(err, errsz, "invalid packed index header");
    uint32_t count = o2n_rd32(d+8), parts = o2n_rd32(d+12);
    if (count > O2N_ROMFS_PACK_MAX_ENTRIES || !parts || parts > O2N_ROMFS_PART_MAX ||
        len < 24 + 8*parts)
        return reject(err, errsz, "invalid entry or part count");
    uint64_t total = o2n_rd64(d+16), remaining = total;
    for (uint32_t i = 0; i < parts; ++i) {
        uint64_t size = o2n_rd64(d+24+8*i);
        if (size > remaining || size > UINT32_MAX)
            return reject(err, errsz, "invalid part length");
        ix->sizes[i] = size;
        remaining -= size;
    }
    if (remaining) return reject(err, errsz, "part lengths do not add up");
    ix->taken = 0;
    ix->parts = parts;
    ix->count = count;
    ix->data_size = total;
    ix->next = 24 + 8*parts;
    return 0;
}

int o2n_romfs_pack_next(const uint8_t *d, size_t len, O2nRomfsPackIndex *ix,
                        O2nRomfsPackItem *it, char *err, size_t errsz)
{
    if (ix->taken == ix->count)
        return ix->next == len ? 0 : reject(err, errsz, "unexpected index length");
    size_t pos = O2N_ALIGN_UP(ix->next, 8);
    if (pos < ix->next || pos > len || len-pos < 20)
        return reject(err, errsz, "incomplete packed entry");
    const uint8_t *row = d + pos;
    uint32_t field = o2n_rd32(row+16);
    uint32_t bytes = field >> 16;
    unsigned flags = field & 65535;
    const char *path = (const char *)(row+20);
    if (bytes > len-pos-20 || !valid_path(path, bytes))
        return reject(err, errsz, "invalid packed path");
    uint64_t start = o2n_rd64(row), size = o2n_rd64(row+8);
    if (flags > O2N_ROMFS_PACK_DIR || (flags && (start || size)) ||
        start > ix->data_size || size > ix->data_size-start)
        return reject(err, errsz, "invalid packed file range or flags");
    *it = (O2nRomfsPackItem){start, size, flags != 0, path, bytes};
    ix->next = pos + 20 + bytes;
    ++ix->taken;
    return 1;
}

uint64_t o2n_fnv64(uint64_t h, const void *p, size_t n)
{
    const unsigned char *bytes = p;
    for (size_t i = 0; i < n; ++i)
        h = (h ^ bytes[i]) * UINT64_C(1099511628211);
    return h;
}

int o2n_rovl_parse(const uint8_t *d, size_t n, uint64_t pack_size, O2nRovlEntry *out,
                   uint32_t max, char *err, size_t errsz)
{
    if (n < O2N_ROVL_HEADER || o2n_memcmp(d, O2N_ROVL_MAGIC, 8) ||
        o2n_rd32(d+12) != O2N_ROVL_ENTRY)
        return reject(err, errsz, "invalid overlay header");
    uint32_t count = o2n_rd32(d+8);
    if (count > max || count > O2N_ROVL_MAX ||
        count > (n-O2N_ROVL_HEADER)/O2N_ROVL_ENTRY)
        return reject(err, errsz, "invalid overlay table length");
    size_t floor = O2N_ROVL_HEADER + count*O2N_ROVL_ENTRY;
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t *r = d + O2N_ROVL_HEADER + i*O2N_ROVL_ENTRY;
        O2nRovlEntry *item = out + i;
        size_t chars = o2n_strnlen((const char *)r, O2N_ROVL_PATH);
        if (chars == O2N_ROVL_PATH || !valid_path((const char *)r, chars))
            return reject(err, errsz, "invalid overlay path");
        o2n_memcpy(item->path, r, chars+1);
        item->file_size = o2n_rd64(r+256);
        item->offset = o2n_rd64(r+264);
        item->length = o2n_rd64(r+272);
        item->data = o2n_rd64(r+280);
        item->check = o2n_rd64(r+288);
        if (!item->length || item->offset > item->file_size ||
            item->length > item->file_size-item->offset || item->data < floor ||
            item->data > pack_size || item->length > pack_size-item->data)
            return reject(err, errsz, "overlay extends outside file or pack");
        if (i) {
            O2nRovlEntry *prev = item-1;
            int order = o2n_strcmp(prev->path, item->path);
            if (order > 0 || (!order && prev->offset+prev->length > item->offset))
                return reject(err, errsz, "overlapping or unsorted overlays");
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
            return reject(err, errsz, "invalid relative path");
        slots += entries[i].dir;
        for (; *path; ++path) slots += *path == '/';
    }
    if (slots > UINT32_MAX) return reject(err, errsz, "too many directory paths");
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
    return reject(err, errsz, problem);
}
