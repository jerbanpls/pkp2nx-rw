// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
/* Contract test for o2n/nso.h. Written from the header and the public NSO0
   layout, with edge cases pinned to what the first nso.c answered (found by
   feeding it inputs, not by reading it). All inputs are made here.

   Build: cc -std=c11 -O2 -Wall -Iinclude tests/test_nso.c src/common/nso.c src/common/codec.c \
             src/common/util.c -o test_nso
   Run:   ./test_nso              self-test, prints NSO_PASS
          ./test_nso info FILE    prints the parsed header and the loaded image's SHA-256,
                                  to compare two builds on a real module (never committed). */
#include <o2n/codec.h>
#include <o2n/nso.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail;
#define CHECK(c)                                                                          \
    do {                                                                                  \
        if (!(c)) {                                                                       \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c);         \
            g_fail++;                                                                     \
        }                                                                                 \
    } while (0)

static void w32(uint8_t *p, uint32_t v)
{
    memcpy(p, &v, 4);
}

enum { MAXF = 0x40000 };
static uint8_t g_file[MAXF], g_dst[0x80000];
static uint16_t g_tab[1u << O2N_LZ4_HASH_LOG];
static uint8_t g_seg[3][0x4000];

typedef struct {
    uint32_t size[3], mem[3], bss, flags;
    uint32_t dyn[4]; /* dynstr off/size, dynsym off/size */
} Spec;

static void fill_segments(void)
{
    for (int s = 0; s < 3; s++)
        for (int i = 0; i < 0x4000; i++) g_seg[s][i] = (uint8_t)((i % 97) * (s + 3) + (i >> 9));
}

/* Lays out an NSO0 from spec: segments stored one after another after the
   header, compressed with LZ4 when the flag bit says so. Returns its size. */
static size_t build(const Spec *sp)
{
    memset(g_file, 0, 0x100);
    memcpy(g_file, "NSO0", 4);
    w32(g_file + 0xC, sp->flags);
    uint32_t off = 0x100;
    for (int s = 0; s < 3; s++) {
        uint8_t *h = g_file + 0x10 + 0x10 * s;
        uint32_t stored = sp->size[s];
        if (sp->flags >> s & 1) {
            stored = (uint32_t)o2n_lz4_compress(g_seg[s], sp->size[s], g_file + off, MAXF - off, g_tab);
        } else {
            memcpy(g_file + off, g_seg[s], sp->size[s]);
        }
        w32(h, off);
        w32(h + 4, sp->mem[s]);
        w32(h + 8, sp->size[s]);
        w32(g_file + 0x60 + 4 * s, stored);
        o2n_sha256(g_seg[s], sp->size[s], g_file + 0xA0 + 0x20 * s);
        off += stored;
    }
    w32(g_file + 0x3C, sp->bss);
    for (int i = 0; i < 32; i++) g_file[0x40 + i] = (uint8_t)(0xC0 + i);
    for (int i = 0; i < 4; i++) w32(g_file + 0x90 + 4 * i, sp->dyn[i]);
    return off;
}

static const Spec BASE = {{0x1000, 0x800, 0x400}, {0, 0x1000, 0x2000}, 0x123, 0, {0x10, 0x20, 0x40, 0x30}};

static int parse(size_t n, O2nNsoHeader *h)
{
    char err[128] = "";
    int rc = o2n_nso_parse(g_file, 0x100, n, h, err, sizeof(err));
    CHECK(rc == 0 || err[0]); /* a refusal says why */
    return rc;
}

static int load(const O2nNsoHeader *h, size_t n, size_t cap)
{
    char err[128] = "";
    memset(g_dst, 0, sizeof(g_dst));
    int rc = o2n_nso_load(h, g_file, n, g_dst, cap, err, sizeof(err));
    CHECK(rc == 0 || err[0]);
    return rc;
}

static void loaded_ok(const Spec *sp)
{
    for (int s = 0; s < 3; s++) CHECK(!memcmp(g_dst + sp->mem[s], g_seg[s], sp->size[s]));
}

static void test_parse(void)
{
    O2nNsoHeader h;
    Spec sp = BASE;
    size_t n = build(&sp);

    CHECK(parse(n, &h) == 0);
    CHECK(h.flags == 0);
    for (int s = 0; s < 3; s++) {
        CHECK(h.seg[s].mem_off == sp.mem[s]);
        CHECK(h.seg[s].size == sp.size[s]);
        CHECK(h.seg[s].file_size == sp.size[s]);
        CHECK(!h.seg[s].compressed && !h.seg[s].hashed);
    }
    CHECK(h.seg[0].file_off == 0x100 && h.seg[1].file_off == 0x1100 && h.seg[2].file_off == 0x1900);
    CHECK(h.bss_size == 0x123);
    CHECK(h.dynstr_off == 0x10 && h.dynstr_size == 0x20 && h.dynsym_off == 0x40 && h.dynsym_size == 0x30);
    for (int i = 0; i < 32; i++) CHECK(h.module_id[i] == 0xC0 + i);
    CHECK(o2n_nso_image_size(&h) == 0x3000); /* 0x2400 + 0x123, up to a page */

    char hex[33];
    o2n_build_id_hex(h.module_id, hex);
    CHECK(!strcmp(hex, "c0c1c2c3c4c5c6c7c8c9cacbcccdcecf"));

    /* Flags: bits 0-2 compressed, 3-5 hashed; anything else refused. */
    sp.flags = 0x3F;
    n = build(&sp);
    CHECK(parse(n, &h) == 0);
    for (int s = 0; s < 3; s++) CHECK(h.seg[s].compressed && h.seg[s].hashed);
    CHECK(h.seg[0].file_size < h.seg[0].size);
    sp.flags = 0x40;
    n = build(&sp);
    CHECK(parse(n, &h) != 0);
    sp.flags = 0x80000000u;
    n = build(&sp);
    CHECK(parse(n, &h) != 0);

    /* Header checks. */
    sp = BASE;
    n = build(&sp);
    char err[128];
    CHECK(o2n_nso_parse(g_file, 0xFF, n, &h, err, sizeof(err)) != 0);
    w32(g_file + 4, 7); /* the version field is not checked */
    CHECK(parse(n, &h) == 0);
    memcpy(g_file, "NSO1", 4);
    CHECK(parse(n, &h) != 0);

    /* Segments must lie in the file. */
    n = build(&sp);
    CHECK(parse(n - 1, &h) != 0);
    w32(g_file + 0x10, 0xFFFFFF00u);
    CHECK(parse(n, &h) != 0);
    n = build(&sp);
    w32(g_file + 0x10, 0x80); /* starting inside the header is allowed */
    CHECK(parse(n, &h) == 0);

    /* A plain segment is stored at exactly its size. */
    n = build(&sp);
    w32(g_file + 0x64, 0x700);
    CHECK(parse(n, &h) != 0);

    /* Memory layout: text at 0, every segment page aligned, in order, no overlap. */
    Spec m = BASE;
    m.mem[0] = 0x1000, m.mem[1] = 0x2000, m.mem[2] = 0x3000;
    n = build(&m);
    CHECK(parse(n, &h) != 0);
    m = BASE;
    m.mem[1] = 0x800;
    n = build(&m);
    CHECK(parse(n, &h) != 0);
    m = BASE;
    m.size[0] = 0x1001;
    n = build(&m);
    CHECK(parse(n, &h) != 0); /* text runs into ro */
    m.mem[1] = 0x2000, m.mem[2] = 0x3000;
    n = build(&m);
    CHECK(parse(n, &h) == 0);
    CHECK(o2n_nso_image_size(&h) == 0x4000);
    m = BASE;
    m.mem[2] = 0x1000;
    n = build(&m);
    CHECK(parse(n, &h) != 0); /* data on top of ro */
    m = BASE;
    m.size[1] = 0x400, m.mem[1] = 0x2000, m.mem[2] = 0x1000;
    n = build(&m);
    CHECK(parse(n, &h) != 0); /* ro after data */
    m = BASE;
    m.mem[2] = 0x5000, m.bss = 0x10;
    n = build(&m);
    CHECK(parse(n, &h) == 0); /* gaps are fine */
    CHECK(o2n_nso_image_size(&h) == 0x6000);
    m = BASE;
    m.size[2] = 0x1000, m.bss = 0x1000;
    n = build(&m);
    CHECK(parse(n, &h) == 0);
    CHECK(o2n_nso_image_size(&h) == 0x4000);
    m = BASE;
    m.bss = 0xFFFFFFF0u;
    n = build(&m);
    CHECK(parse(n, &h) != 0); /* larger than 2 GiB */

    /* Dynamic tables must lie inside the ro segment. */
    m = BASE;
    m.dyn[0] = 0x7F0, m.dyn[1] = 0x10;
    n = build(&m);
    CHECK(parse(n, &h) == 0);
    m.dyn[1] = 0x11;
    n = build(&m);
    CHECK(parse(n, &h) != 0);
    m = BASE;
    m.dyn[2] = 0x800, m.dyn[3] = 0;
    n = build(&m);
    CHECK(parse(n, &h) == 0);
    m = BASE;
    m.size[1] = 0;
    memset(m.dyn, 0, sizeof(m.dyn));
    n = build(&m);
    CHECK(parse(n, &h) == 0);
    m.dyn[0] = 0x11;
    n = build(&m);
    CHECK(parse(n, &h) != 0);
}

static void test_load(void)
{
    O2nNsoHeader h;
    Spec sp = BASE;
    size_t n = build(&sp);
    CHECK(parse(n, &h) == 0);
    CHECK(load(&h, n, sizeof(g_dst)) == 0);
    loaded_ok(&sp);
    CHECK(load(&h, n, 0x3000) == 0);
    CHECK(load(&h, n, 0x2FFF) != 0); /* the whole image must fit, BSS included */
    CHECK(load(&h, n, 0x2400) != 0);
    CHECK(load(&h, n - 1, sizeof(g_dst)) != 0);

    /* Compressed and hashed, every combination. */
    for (uint32_t f = 0; f < 0x40; f++) {
        sp = BASE;
        sp.flags = f;
        n = build(&sp);
        CHECK(parse(n, &h) == 0);
        CHECK(load(&h, n, sizeof(g_dst)) == 0);
        loaded_ok(&sp);
    }

    /* A hash that does not match is refused; without the hash flag, it is not checked. */
    sp = BASE;
    sp.flags = 0x38;
    n = build(&sp);
    CHECK(parse(n, &h) == 0);
    g_file[0x100 + 5] ^= 1;
    CHECK(load(&h, n, sizeof(g_dst)) != 0);
    sp.flags = 0;
    n = build(&sp);
    CHECK(parse(n, &h) == 0);
    g_file[0x100 + 5] ^= 1;
    CHECK(load(&h, n, sizeof(g_dst)) == 0);
    /* Hash of a compressed segment covers the decoded bytes. */
    sp.flags = 0x09;
    n = build(&sp);
    CHECK(parse(n, &h) == 0);
    CHECK(load(&h, n, sizeof(g_dst)) == 0);
    g_file[0x100 + 3] ^= 0x5A;
    CHECK(load(&h, n, sizeof(g_dst)) != 0);

    /* A compressed segment must decode to exactly its size. */
    sp = BASE;
    sp.flags = 1;
    n = build(&sp);
    w32(g_file + 0x18, 0xFFC); /* claims less than it decodes to */
    CHECK(parse(n, &h) == 0);
    CHECK(load(&h, n, sizeof(g_dst)) != 0);
    sp = BASE;
    n = build(&sp);
    w32(g_file + 0xC, 1); /* plain bytes flagged as compressed */
    CHECK(parse(n, &h) == 0);
    CHECK(load(&h, n, sizeof(g_dst)) != 0);
    sp = BASE;
    sp.flags = 1;
    n = build(&sp);
    w32(g_file + 0x60, 0); /* stored size 0: parse lets it by, load refuses */
    CHECK(parse(n, &h) == 0);
    CHECK(load(&h, n, sizeof(g_dst)) != 0);
}

static int info(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 2;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *d = malloc((size_t)len);
    if (fread(d, 1, (size_t)len, f) != (size_t)len) return 2;
    fclose(f);
    O2nNsoHeader h;
    char err[128] = "";
    int rc = o2n_nso_parse(d, (size_t)len, (uint64_t)len, &h, err, sizeof(err));
    printf("parse %d %s\n", rc, rc ? err : "");
    if (rc) return 0;
    char hex[33];
    o2n_build_id_hex(h.module_id, hex);
    printf("flags %x bss %x build %s dynstr %x+%x dynsym %x+%x image %llx\n", h.flags, h.bss_size, hex,
           h.dynstr_off, h.dynstr_size, h.dynsym_off, h.dynsym_size,
           (unsigned long long)o2n_nso_image_size(&h));
    for (int s = 0; s < 3; s++)
        printf("seg%d file %x+%x mem %x+%x c%d h%d\n", s, h.seg[s].file_off, h.seg[s].file_size,
               h.seg[s].mem_off, h.seg[s].size, h.seg[s].compressed, h.seg[s].hashed);
    uint64_t sz = o2n_nso_image_size(&h);
    uint8_t *img = calloc(1, sz);
    rc = o2n_nso_load(&h, d, (size_t)len, img, sz, err, sizeof(err));
    uint8_t dig[32];
    o2n_sha256(img, sz, dig);
    printf("load %d %s image sha256 ", rc, rc ? err : "");
    for (int i = 0; i < 32; i++) printf("%02x", dig[i]);
    printf("\n");
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "info")) return info(argv[2]);
    fill_segments();
    test_parse();
    test_load();
    if (g_fail) {
        printf("NSO_FAIL (%d)\n", g_fail);
        return 1;
    }
    printf("NSO_PASS\n");
    return 0;
}
