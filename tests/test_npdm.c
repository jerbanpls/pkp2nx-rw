// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
/* Contract test for o2n/npdm.h. Written from the header and the public
   META / ACI0 / ACID layout and kernel capability encoding, with edge cases
   pinned to what the first npdm.c answered (found by feeding it inputs, not
   by reading it). All inputs are made here.

   Build: cc -std=c11 -O2 -Wall -Iinclude tests/test_npdm.c src/common/npdm.c src/common/util.c \
             -o test_npdm
   Run:   ./test_npdm             self-test, prints NPDM_PASS
          ./test_npdm info FILE   prints every parsed field, to compare two builds on a
                                  real main.npdm (never committed). */
#include <o2n/npdm.h>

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

static uint8_t g[0x1000];

static void w32(uint8_t *p, uint32_t v)
{
    memcpy(p, &v, 4);
}
static void w64(uint8_t *p, uint64_t v)
{
    memcpy(p, &v, 8);
}

/* Kernel capability words (the low bits give the type: n ones, then a zero). */
static uint32_t cap_thread(unsigned lo, unsigned hi, unsigned cmin, unsigned cmax)
{
    return 0x7u | lo << 4 | hi << 10 | cmin << 16 | (uint32_t)cmax << 24;
}
static uint32_t cap_svcs(unsigned idx, uint32_t mask24)
{
    return 0xFu | mask24 << 5 | (uint32_t)idx << 29;
}
static uint32_t cap_kver(uint32_t v)
{
    return 0x3FFFu | v << 15;
}

/* META at 0, ACI0 at 0x80 with the capabilities, ACID after it with its
   magic after a signature area of sig bytes. Returns the file size. */
static size_t build(uint32_t sig, const uint32_t *caps, int ncaps)
{
    memset(g, 0, sizeof(g));
    memcpy(g, "META", 4);
    g[0xC] = 0x07; /* 64-bit, address space 3 (39-bit) */
    g[0xE] = 44;
    g[0xF] = 1;
    w32(g + 0x10, 0x55);
    w32(g + 0x14, 0x1000);
    w32(g + 0x18, 0x30000);
    w32(g + 0x1C, 0x100000);
    memcpy(g + 0x20, "TestName", 8);
    uint32_t aci = 0x80, acisz = 0x40 + 4 * (uint32_t)ncaps;
    memcpy(g + aci, "ACI0", 4);
    w64(g + aci + 0x10, 0x0100123412340000ull);
    w32(g + aci + 0x30, 0x40);
    w32(g + aci + 0x34, 4 * (uint32_t)ncaps);
    for (int i = 0; i < ncaps; i++) w32(g + aci + 0x40 + 4 * i, caps[i]);
    uint32_t acid = (aci + acisz + 15) & ~15u, acidsz = sig + 0x40;
    memcpy(g + acid + sig, "ACID", 4);
    w32(g + 0x70, aci);
    w32(g + 0x74, acisz);
    w32(g + 0x78, acid);
    w32(g + 0x7C, acidsz);
    return acid + acidsz;
}

static int parse(size_t n, O2nNpdm *x)
{
    char err[128] = "";
    memset(x, 0xEE, sizeof(*x));
    int rc = o2n_npdm_parse(g, n, x, err, sizeof(err));
    CHECK(rc == 0 || err[0]);
    return rc;
}

static int svc_list(const O2nNpdm *x, unsigned *out)
{
    int k = 0;
    for (unsigned s = 0; s < 0xC0; s++)
        if (o2n_npdm_has_svc(x, s)) out[k++] = s;
    return k;
}

static const uint32_t CAPS[] = {0, 0, 0, 0, 0x1Fu | 0x12345u << 6 /* a type not read */};

static void test_fields(void)
{
    uint32_t caps[5];
    memcpy(caps, CAPS, sizeof(caps));
    caps[0] = cap_thread(59, 28, 0, 2);
    caps[1] = cap_svcs(0, 0x000003);
    caps[2] = cap_svcs(1, 0x800001);
    caps[3] = cap_kver(0x10);
    O2nNpdm x;
    unsigned s[0xC0];

    for (int sw2 = 0; sw2 < 2; sw2++) {
        size_t n = build(sw2 ? 0x300 : 0x200, caps, 5);
        CHECK(parse(n, &x) == 0);
        CHECK(x.flags == 0x07 && x.is_64bit && x.address_space == 3);
        CHECK(x.main_priority == 44 && x.main_core == 1);
        CHECK(x.meta_unknown10 == 0x55 && x.system_resource == 0x1000 && x.version == 0x30000);
        CHECK(x.main_stack_size == 0x100000);
        CHECK(!strcmp(x.name, "TestName"));
        CHECK(x.program_id == 0x0100123412340000ull);
        CHECK(x.switch2 == sw2 && x.acid_sig_area == (sw2 ? 0x300u : 0x200u));
        CHECK(x.has_thread_info && x.lowest_priority == 59 && x.highest_priority == 28);
        CHECK(x.min_core == 0 && x.max_core == 2);
        CHECK(x.kernel_version == 0x10); /* the bits above the type */
        int k = svc_list(&x, s);
        CHECK(k == 4 && s[0] == 0 && s[1] == 1 && s[2] == 0x18 && s[3] == 0x2F);
    }

    /* Flags byte: bit 0 is 64-bit, bits 1-3 the address space; kept whole. */
    size_t n = build(0x200, caps, 5);
    g[0xC] = 0x0A;
    CHECK(parse(n, &x) == 0 && !x.is_64bit && x.address_space == 5 && x.flags == 0x0A);
    g[0xC] = 0xF1;
    CHECK(parse(n, &x) == 0 && x.is_64bit && x.address_space == 0 && x.flags == 0xF1);

    /* A name of all 16 bytes still ends in a NUL. */
    memcpy(g + 0x20, "ABCDEFGHIJKLMNOP", 16);
    CHECK(parse(n, &x) == 0 && !strcmp(x.name, "ABCDEFGHIJKLMNOP"));
}

static void test_caps(void)
{
    O2nNpdm x;
    unsigned s[0xC0];

    uint32_t only_thread[] = {cap_thread(59, 28, 0, 2)};
    CHECK(parse(build(0x200, only_thread, 1), &x) == 0);
    CHECK(x.has_thread_info && x.kernel_version == 0 && svc_list(&x, s) == 0);

    uint32_t no_thread[] = {cap_svcs(0, 3)};
    CHECK(parse(build(0x200, no_thread, 1), &x) == 0);
    CHECK(!x.has_thread_info && x.lowest_priority == 0 && x.highest_priority == 0);
    CHECK(x.min_core == 0 && x.max_core == 0);
    CHECK(svc_list(&x, s) == 2);

    uint32_t two[] = {cap_thread(1, 2, 3, 3), cap_thread(50, 20, 0, 3)};
    CHECK(parse(build(0x200, two, 2), &x) == 0);
    CHECK(x.lowest_priority == 50 && x.highest_priority == 20 && x.max_core == 3); /* the last wins */

    uint32_t top[] = {cap_svcs(7, 0xFFFFFF)}; /* SVCs 0xA8..0xBF */
    CHECK(parse(build(0x200, top, 1), &x) == 0);
    int k = svc_list(&x, s);
    CHECK(k == 24 && s[0] == 0xA8 && s[23] == 0xBF);

    uint32_t junk[] = {0xFFFFFFFFu, 0};
    CHECK(parse(build(0x200, junk, 2), &x) == 0);
    CHECK(!x.has_thread_info && x.kernel_version == 0 && svc_list(&x, s) == 0);

    /* A capability list running past the ACI0 is left out, not refused. */
    uint32_t caps[] = {cap_thread(59, 28, 0, 2), cap_kver(0x10)};
    size_t n = build(0x200, caps, 2);
    w32(g + 0x80 + 0x34, 0x1000);
    CHECK(parse(n, &x) == 0 && !x.has_thread_info && x.kernel_version == 0);
    /* A size that is not a whole number of words reads the whole words. */
    n = build(0x200, caps, 2);
    w32(g + 0x80 + 0x34, 6);
    CHECK(parse(n, &x) == 0 && x.has_thread_info && x.kernel_version == 0);
}

static void test_refusals(void)
{
    O2nNpdm x;
    uint32_t caps[] = {cap_thread(59, 28, 0, 2)};
    size_t n = build(0x200, caps, 1);

    CHECK(parse(0x7F, &x) != 0);
    CHECK(parse(n - 1, &x) != 0); /* ACID cut short */
    memcpy(g, "MATE", 4);
    CHECK(parse(n, &x) != 0);

    n = build(0x200, caps, 1);
    memcpy(g + 0x80, "ACIX", 4);
    CHECK(parse(n, &x) != 0);
    n = build(0x200, caps, 1);
    w32(g + 0x74, 0x20); /* smaller than an ACI0 header */
    CHECK(parse(n, &x) != 0);
    n = build(0x200, caps, 1);
    w32(g + 0x70, 0xF00); /* past the file */
    CHECK(parse(n, &x) != 0);

    n = build(0x200, caps, 1);
    uint32_t acid;
    memcpy(&acid, g + 0x78, 4);
    memcpy(g + acid + 0x200, "XXXX", 4);
    CHECK(parse(n, &x) != 0);
    n = build(0x200, caps, 1);
    w32(g + 0x7C, 0x100); /* too small to hold the magic */
    CHECK(parse(n, &x) != 0);

    /* Magic at both places: the Switch 1 place wins. */
    n = build(0x300, caps, 1);
    memcpy(&acid, g + 0x78, 4);
    memcpy(g + acid + 0x200, "ACID", 4);
    CHECK(parse(n, &x) == 0 && !x.switch2 && x.acid_sig_area == 0x200);
}

static int info(const char *path)
{
    static uint8_t buf[0x10000];
    FILE *f = fopen(path, "rb");
    if (!f) return 2;
    size_t n = fread(buf, 1, sizeof(buf), f);
    fclose(f);
    O2nNpdm x;
    char err[128] = "";
    memset(&x, 0, sizeof(x));
    int rc = o2n_npdm_parse(buf, n, &x, err, sizeof(err));
    printf("parse %d %s\n", rc, rc ? err : "");
    if (rc) return 0;
    printf("flags %02x 64 %d as %u prio %u core %u u10 %x res %x ver %x stack %x name %s\n", x.flags,
           x.is_64bit, x.address_space, x.main_priority, x.main_core, x.meta_unknown10,
           x.system_resource, x.version, x.main_stack_size, x.name);
    printf("program %016llx sig %x s2 %d thread %d %u..%u cores %u..%u kver %x\nsvcs",
           (unsigned long long)x.program_id, x.acid_sig_area, x.switch2, x.has_thread_info,
           x.highest_priority, x.lowest_priority, x.min_core, x.max_core, x.kernel_version);
    for (unsigned s = 0; s < 0xC0; s++)
        if (o2n_npdm_has_svc(&x, s)) printf(" %x", s);
    printf("\n");
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "info")) return info(argv[2]);
    test_fields();
    test_caps();
    test_refusals();
    if (g_fail) {
        printf("NPDM_FAIL (%d)\n", g_fail);
        return 1;
    }
    printf("NPDM_PASS\n");
    return 0;
}
