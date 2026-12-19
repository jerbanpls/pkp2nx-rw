/*
 * Mystery Gift store (include/o2n/gift.h). No libc: game threads call the
 * lookups, and the host test builds this file as it is.
 *
 * MD5 follows RFC 1321 (the algorithm, written here from its description).
 */

#include "o2n/gift.h"

static O2nGiftCache g_gifts;

O2nGiftCache *o2n_gift_cache(void)
{
    return &g_gifts;
}

static bool name_char(char ch)
{
    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') ||
           ch == '_' || ch == '-' || ch == '.';
}

bool o2n_gift_name_ok(const char *s)
{
    if (!s || (s[0] == '.' && !s[1])) {
        return false; /* "." names the folder itself */
    }
    int n = 0;
    for (; s[n]; n++) {
        if (n >= O2N_GIFT_NAME - 1 || !name_char(s[n])) {
            return false;
        }
        if (s[n] == '.' && s[n + 1] == '.') {
            return false;
        }
    }
    return n >= 1;
}

bool o2n_gift_field_ok(const char name[O2N_GIFT_NAME])
{
    if (!name) {
        return false;
    }
    for (int i = 0; i < O2N_GIFT_NAME; i++) {
        if (!name[i]) {
            return o2n_gift_name_ok(name);
        }
    }
    return false;
}

static int name_cmp(const char *a, const char *b)
{
    for (int i = 0;; i++) {
        unsigned char x = (unsigned char)a[i], y = (unsigned char)b[i];
        if (x != y) {
            return x < y ? -1 : 1;
        }
        if (!x) {
            return 0;
        }
    }
}

static void name_copy(char dst[O2N_GIFT_NAME], const char *src)
{
    int i = 0;
    for (; src[i] && i < O2N_GIFT_NAME - 1; i++) {
        dst[i] = src[i];
    }
    for (; i < O2N_GIFT_NAME; i++) {
        dst[i] = 0;
    }
}

/* --- MD5 (RFC 1321) ------------------------------------------------------------ */

static const uint32_t k_md5_k[64] = {
    0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613,
    0xfd469501, 0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193,
    0xa679438e, 0x49b40821, 0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d,
    0x02441453, 0xd8a1e681, 0xe7d3fbc8, 0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed,
    0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a, 0xfffa3942, 0x8771f681, 0x6d9d6122,
    0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70, 0x289b7ec6, 0xeaa127fa,
    0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665, 0xf4292244,
    0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
    0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb,
    0xeb86d391};
static const uint8_t k_md5_s[64] = {7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
                                    5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20,
                                    4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
                                    6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21};

static void md5_block(uint32_t h[4], const uint8_t *p)
{
    uint32_t m[16];
    for (int i = 0; i < 16; i++) {
        m[i] = (uint32_t)p[i * 4] | (uint32_t)p[i * 4 + 1] << 8 | (uint32_t)p[i * 4 + 2] << 16 |
               (uint32_t)p[i * 4 + 3] << 24;
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
    for (int i = 0; i < 64; i++) {
        uint32_t f;
        int g;
        if (i < 16) {
            f = (b & c) | (~b & d);
            g = i;
        } else if (i < 32) {
            f = (d & b) | (~d & c);
            g = (5 * i + 1) & 15;
        } else if (i < 48) {
            f = b ^ c ^ d;
            g = (3 * i + 5) & 15;
        } else {
            f = c ^ (b | ~d);
            g = (7 * i) & 15;
        }
        uint32_t t = d;
        d = c;
        c = b;
        uint32_t x = a + f + k_md5_k[i] + m[g];
        b = b + ((x << k_md5_s[i]) | (x >> (32 - k_md5_s[i])));
        a = t;
    }
    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
}

void o2n_gift_md5(const uint8_t *data, size_t n, uint8_t out[16])
{
    uint32_t h[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
    size_t done = 0;
    for (; n - done >= 64; done += 64) {
        md5_block(h, data + done);
    }
    uint8_t tail[128];
    size_t rest = n - done;
    for (size_t i = 0; i < sizeof(tail); i++) {
        tail[i] = i < rest ? data[done + i] : 0;
    }
    tail[rest] = 0x80;
    size_t len = rest + 1 + 8 <= 64 ? 64 : 128;
    uint64_t bits = (uint64_t)n * 8;
    for (int i = 0; i < 8; i++) {
        tail[len - 8 + i] = (uint8_t)(bits >> (8 * i));
    }
    md5_block(h, tail);
    if (len == 128) {
        md5_block(h, tail + 64);
    }
    for (int i = 0; i < 16; i++) {
        out[i] = (uint8_t)(h[i / 4] >> (8 * (i % 4)));
    }
}

/* --- the store ----------------------------------------------------------------- */

static O2nGiftDir *find_dir(const O2nGiftCache *c, const char *name)
{
    for (int i = 0; i < c->dirs; i++) {
        if (name_cmp(c->dir[i].name, name) == 0) {
            return (O2nGiftDir *)&c->dir[i];
        }
    }
    return 0;
}

int o2n_gift_add(O2nGiftCache *c, const char *dir, const char *file, const uint8_t *data,
                 uint64_t size)
{
    if (!c || !o2n_gift_name_ok(dir) || !o2n_gift_name_ok(file) || (size && !data) ||
        size > O2N_GIFT_MAX_FILE || c->bytes + size > O2N_GIFT_MAX_TOTAL) {
        return -1;
    }
    O2nGiftDir *d = find_dir(c, dir);
    if (!d) {
        if (c->dirs >= O2N_GIFT_MAX_DIRS) {
            return -1;
        }
        d = &c->dir[c->dirs++];
        name_copy(d->name, dir);
        d->count = 0;
    }
    if (d->count >= O2N_GIFT_MAX_FILES) {
        return -1;
    }
    /* Where it goes in name order; a duplicate is refused. */
    int at = 0;
    for (; at < d->count; at++) {
        int r = name_cmp(d->file[d->order[at]].entry.name, file);
        if (r == 0) {
            return -1;
        }
        if (r > 0) {
            break;
        }
    }
    int idx = d->count;
    O2nGiftFile *f = &d->file[idx];
    name_copy(f->entry.name, file);
    f->entry.size = (int64_t)size;
    o2n_gift_md5(data, (size_t)size, f->entry.digest);
    f->data = size ? data : 0;
    for (int i = d->count; i > at; i--) {
        d->order[i] = d->order[i - 1];
    }
    d->order[at] = (uint8_t)idx;
    d->count++;
    c->files++;
    c->bytes += size;
    return 0;
}

const O2nGiftDir *o2n_gift_dir(const O2nGiftCache *c, const char *name)
{
    if (!c || !o2n_gift_name_ok(name)) {
        return 0;
    }
    return find_dir(c, name);
}

const O2nGiftFile *o2n_gift_file(const O2nGiftCache *c, const char *dir, const char *file)
{
    const O2nGiftDir *d = o2n_gift_dir(c, dir);
    if (!d || !o2n_gift_name_ok(file)) {
        return 0;
    }
    for (int i = 0; i < d->count; i++) {
        if (name_cmp(d->file[i].entry.name, file) == 0) {
            return &d->file[i];
        }
    }
    return 0;
}

bool o2n_gift_split(const char *path, char dir[O2N_GIFT_NAME], char file[O2N_GIFT_NAME])
{
    if (!path) {
        return false;
    }
    int slash = -1, n = 0;
    for (; path[n]; n++) {
        if (n > 2 * O2N_GIFT_NAME) {
            return false;
        }
        if (path[n] == '/') {
            if (slash >= 0) {
                return false; /* one slash only */
            }
            slash = n;
        }
    }
    if (slash < 1 || slash >= O2N_GIFT_NAME || n - slash - 1 >= O2N_GIFT_NAME) {
        return false;
    }
    for (int i = 0; i < O2N_GIFT_NAME; i++) {
        dir[i] = i < slash ? path[i] : 0;
        file[i] = i < n - slash - 1 ? path[slash + 1 + i] : 0;
    }
    return o2n_gift_name_ok(dir) && o2n_gift_name_ok(file);
}

int o2n_gift_list(const O2nGiftDir *d, O2nGiftEntry *out, int max)
{
    if (!d || !out || max <= 0) {
        return 0;
    }
    int n = d->count < max ? d->count : max;
    for (int i = 0; i < n; i++) {
        const O2nGiftEntry *e = &d->file[d->order[i]].entry;
        uint8_t *dst = (uint8_t *)&out[i];
        const uint8_t *src = (const uint8_t *)e;
        for (size_t b = 0; b < sizeof(*e); b++) {
            dst[b] = src[b];
        }
    }
    return n;
}

uint64_t o2n_gift_read(const O2nGiftFile *f, int64_t offset, void *buf, uint64_t size)
{
    if (!f || !buf || offset < 0 || offset >= f->entry.size) {
        return 0;
    }
    uint64_t left = (uint64_t)(f->entry.size - offset);
    uint64_t n = size < left ? size : left;
    uint8_t *dst = buf;
    for (uint64_t i = 0; i < n; i++) {
        dst[i] = f->data[offset + i];
    }
    return n;
}
