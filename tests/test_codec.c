// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
/* Contract test for o2n/codec.h (LZ4 blocks and SHA-256).
   Written from the header, the LZ4 block format description and FIPS 180-4
   test vectors, not from codec.c.

   Build: cc -std=c11 -O2 -Wall -Iinclude tests/test_codec.c src/common/codec.c -o test_codec
   Run:   ./test_codec              self-test, prints CODEC_PASS
          ./test_codec sha FILE     prints the SHA-256 of FILE (streamed in odd pieces)
          ./test_codec pack IN OUT  one raw LZ4 block of IN (at most 64 KiB) into OUT
          ./test_codec unpack IN SIZE OUT   decodes the raw block IN (SIZE bytes out)
   tests/test_codec.py drives the last three against hashlib and the lz4 tool. */
#include <o2n/codec.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail;
#define CHECK(c)                                                         \
    do {                                                                 \
        if (!(c)) {                                                      \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); \
            g_fail++;                                                    \
        }                                                                \
    } while (0)

static void hex(const uint8_t *d, size_t n, char *out)
{
    static const char k[] = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) {
        out[2 * i] = k[d[i] >> 4];
        out[2 * i + 1] = k[d[i] & 15];
    }
    out[2 * n] = 0;
}

static uint32_t g_rng = 12345;
static uint32_t rnd(void)
{
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 17;
    g_rng ^= g_rng << 5;
    return g_rng;
}

/* ---- SHA-256 ---- */

static void sha_stream(const uint8_t *d, size_t n, uint8_t out[32], int odd)
{
    O2nSha256 c;
    o2n_sha256_init(&c);
    size_t at = 0;
    while (at < n) {
        size_t k = odd ? 1 + rnd() % 97 : n - at;
        if (k > n - at) k = n - at;
        o2n_sha256_update(&c, d + at, k);
        at += k;
    }
    o2n_sha256_update(&c, d, 0);
    o2n_sha256_final(&c, out);
}

static void check_vec(const char *msg, size_t n, const char *want)
{
    uint8_t a[32], b[32], c[32];
    char h[65];
    o2n_sha256(msg, n, a);
    sha_stream((const uint8_t *)msg, n, b, 0);
    sha_stream((const uint8_t *)msg, n, c, 1);
    hex(a, 32, h);
    if (strcmp(h, want)) fprintf(stderr, "sha(%zu bytes) = %s, want %s\n", n, h, want);
    CHECK(!strcmp(h, want));
    CHECK(!memcmp(a, b, 32));
    CHECK(!memcmp(a, c, 32));
}

static void test_sha(void)
{
    /* FIPS 180-4 / NIST examples. */
    check_vec("", 0, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    check_vec("abc", 3, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    const char *m448 = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    check_vec(m448, strlen(m448), "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    const char *m896 = "abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmno"
                       "ijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu";
    check_vec(m896, strlen(m896), "cf5b16a778af8380036ce59e7b0492370b249b11e8f07a51afac45037afee9d1");

    size_t n = 1000000;
    char *a = malloc(n);
    memset(a, 'a', n);
    check_vec(a, n, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    free(a);

    /* Every length around the block and padding edges: one-shot, whole
       update and odd pieces agree. Values are checked against hashlib by
       tests/test_codec.py. */
    uint8_t buf[300], x[32], y[32], z[32];
    for (size_t i = 0; i < sizeof(buf); i++) buf[i] = (uint8_t)(i * 7 + 3);
    for (size_t len = 0; len <= sizeof(buf); len++) {
        o2n_sha256(buf, len, x);
        sha_stream(buf, len, y, 0);
        sha_stream(buf, len, z, 1);
        CHECK(!memcmp(x, y, 32));
        CHECK(!memcmp(x, z, 32));
    }
    /* The state can be reused after init. */
    O2nSha256 c;
    o2n_sha256_init(&c);
    o2n_sha256_update(&c, "junk", 4);
    o2n_sha256_final(&c, x);
    check_vec("abc", 3, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

/* ---- LZ4 decode, hand-made blocks from the format description ---- */

static long dec(const uint8_t *src, size_t n, uint8_t *dst, size_t cap)
{
    return o2n_lz4_decompress(src, n, dst, cap);
}

static void test_lz4_decode(void)
{
    uint8_t out[1024];

    /* Literals only. */
    static const uint8_t lit[] = {0x50, 'h', 'e', 'l', 'l', 'o'};
    CHECK(dec(lit, sizeof(lit), out, sizeof(out)) == 5);
    CHECK(!memcmp(out, "hello", 5));
    CHECK(dec(lit, sizeof(lit), out, 5) == 5);   /* exact fit */
    CHECK(dec(lit, sizeof(lit), out, 4) == -1);  /* would overflow */
    CHECK(dec(lit, 4, out, sizeof(out)) == -1);  /* literals cut short */

    /* Literals, an overlapping match (offset 4, length 4 + 4), last literals. */
    static const uint8_t ovl[] = {0x44, 'a', 'b', 'c', 'd', 0x04, 0x00, 0x10, 'e'};
    CHECK(dec(ovl, sizeof(ovl), out, sizeof(out)) == 13);
    CHECK(!memcmp(out, "abcdabcdabcde", 13));
    CHECK(dec(ovl, sizeof(ovl), out, 12) == -1);

    /* Offset 1 run (byte repeat). */
    static const uint8_t run[] = {0x1F, 'z', 0x01, 0x00, 0x05, 0x10, '!'};
    /* match length 4 + 15 + 5 = 24 */
    CHECK(dec(run, sizeof(run), out, sizeof(out)) == 1 + 24 + 1);
    for (int i = 0; i < 25; i++) CHECK(out[i] == 'z');
    CHECK(out[25] == '!');

    /* Long literal run: 15 + 255 + 10 = 280 bytes. */
    uint8_t big[2 + 280 + 1];
    big[0] = 0xF0;
    big[1] = 255;
    big[2] = 10;
    for (int i = 0; i < 280; i++) big[3 + i] = (uint8_t)i;
    CHECK(dec(big, 3 + 280, out, sizeof(out)) == 280);
    CHECK(!memcmp(out, big + 3, 280));

    /* Long match: literals "xy", offset 2, length 4 + 15 + 255 + 1 = 275. */
    static const uint8_t lm[] = {0x2F, 'x', 'y', 0x02, 0x00, 255, 1, 0x10, '.'};
    CHECK(dec(lm, sizeof(lm), out, sizeof(out)) == 2 + 275 + 1);
    for (int i = 0; i < 277; i++) CHECK(out[i] == (i & 1 ? 'y' : 'x'));

    /* Malformed: offset reaching before the start of the output. */
    static const uint8_t far[] = {0x20, 'a', 'b', 0x03, 0x00, 0x10, 'c'};
    CHECK(dec(far, sizeof(far), out, sizeof(out)) == -1);
    /* Malformed: offset 0. */
    static const uint8_t zero[] = {0x10, 'a', 0x00, 0x00, 0x10, 'c'};
    CHECK(dec(zero, sizeof(zero), out, sizeof(out)) == -1);
    /* Malformed: offset cut short, length extension cut short. */
    static const uint8_t cut1[] = {0x10, 'a', 0x01};
    CHECK(dec(cut1, sizeof(cut1), out, sizeof(out)) == -1);
    static const uint8_t cut2[] = {0xF0, 255};
    CHECK(dec(cut2, sizeof(cut2), out, sizeof(out)) == -1);
    static const uint8_t cut3[] = {0x1F, 'a', 0x01, 0x00, 255};
    CHECK(dec(cut3, sizeof(cut3), out, sizeof(out)) == -1);
    /* Match running past the output end. */
    CHECK(dec(run, sizeof(run), out, 20) == -1);

    /* Lenient cases callers may rely on (behaviour of the first codec.c):
       an empty input is an empty block, and a block may end right after a
       match without a last literals-only sequence. */
    CHECK(dec(lit, 0, out, sizeof(out)) == 0);
    static const uint8_t tok0[] = {0x00};
    CHECK(dec(tok0, 1, out, sizeof(out)) == 0);
    static const uint8_t endm[] = {0x44, 'a', 'b', 'c', 'd', 0x04, 0x00};
    CHECK(dec(endm, sizeof(endm), out, sizeof(out)) == 12);
    CHECK(!memcmp(out, "abcdabcdabcd", 12));
}

/* ---- LZ4 encode: round trips, size limits ---- */

static uint16_t g_tab[1u << O2N_LZ4_HASH_LOG];

static void roundtrip(const uint8_t *src, size_t n, size_t *packed)
{
    size_t cap = n + n / 255 + 16;
    uint8_t *enc = malloc(cap + 64), *back = malloc(n + 64);
    memset(enc, 0xA5, cap + 64);
    size_t m = o2n_lz4_compress(src, n, enc, cap, g_tab);
    CHECK(m > 0 || n == 0);
    CHECK(m <= cap);
    for (size_t i = cap; i < cap + 64; i++) CHECK(enc[i] == 0xA5);
    if (m) {
        long r = o2n_lz4_decompress(enc, m, back, n);
        CHECK(r == (long)n);
        CHECK(r < 0 || !memcmp(back, src, n));
    }
    /* A cap one byte short of the block refuses without writing past it. */
    if (m > 1) {
        memset(enc, 0xA5, cap + 64);
        CHECK(o2n_lz4_compress(src, n, enc, m - 1, g_tab) == 0);
        for (size_t i = m - 1; i < cap + 64; i++) CHECK(enc[i] == 0xA5);
    }
    if (packed) *packed = m;
    free(enc);
    free(back);
}

static void test_lz4_encode(void)
{
    static uint8_t buf[O2N_LZ4_MAX_IN + 1];
    size_t m;
    uint8_t small[8];

    /* An empty input is one empty sequence; no room means 0; more than
       O2N_LZ4_MAX_IN is refused. */
    CHECK(o2n_lz4_compress(buf, 0, small, sizeof(small), g_tab) == 1);
    CHECK(small[0] == 0);
    CHECK(o2n_lz4_compress(buf, 0, small, 0, g_tab) == 0);
    {
        uint8_t *big = malloc(O2N_LZ4_MAX_IN * 2);
        CHECK(o2n_lz4_compress(buf, O2N_LZ4_MAX_IN + 1, big, O2N_LZ4_MAX_IN * 2, g_tab) == 0);
        free(big);
    }
    size_t sizes[] = {1, 2, 5, 12, 13, 64, 100, 1000, 4096, 4097, 30000, O2N_LZ4_MAX_IN};

    for (size_t s = 0; s < sizeof(sizes) / sizeof(sizes[0]); s++) {
        size_t n = sizes[s];
        memset(buf, 0, n);
        roundtrip(buf, n, &m);
        if (n >= 4096) CHECK(m < n / 50);  /* zeros pack very small */
        for (size_t i = 0; i < n; i++) buf[i] = (uint8_t)rnd();
        roundtrip(buf, n, &m);
        if (n >= 4096) {  /* random data does not fit in 3/4 of its size */
            uint8_t *enc = malloc(n);
            CHECK(o2n_lz4_compress(buf, n, enc, n * 3 / 4, g_tab) == 0);
            free(enc);
        }
        for (size_t i = 0; i < n; i++) buf[i] = "the quick brown fox "[(i * 3 + i / 50) % 20];
        roundtrip(buf, n, &m);
        if (n >= 4096) CHECK(m < n / 2);
        /* Mostly zero memory pages with a few words set, as zram sees them. */
        memset(buf, 0, n);
        for (size_t i = 0; i + 8 <= n; i += 1 + rnd() % 300) memcpy(buf + i, &g_rng, 4), rnd();
        roundtrip(buf, n, &m);
        if (n >= 4096) CHECK(m < n * 3 / 4);
    }
}

/* ---- file modes for tests/test_codec.py ---- */

static uint8_t *slurp(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *d = malloc(len ? (size_t)len : 1);
    *n = fread(d, 1, (size_t)len, f);
    fclose(f);
    return d;
}

static int spit(const char *path, const void *d, size_t n)
{
    FILE *f = fopen(path, "wb");
    if (!f) return 1;
    fwrite(d, 1, n, f);
    return fclose(f) != 0;
}

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "sha")) {
        size_t n;
        uint8_t *d = slurp(argv[2], &n), h[32];
        char s[65];
        if (!d) return 2;
        sha_stream(d, n, h, 1);
        hex(h, 32, s);
        printf("%s\n", s);
        return 0;
    }
    if (argc == 4 && !strcmp(argv[1], "pack")) {
        size_t n;
        uint8_t *d = slurp(argv[2], &n);
        if (!d || n > O2N_LZ4_MAX_IN) return 2;
        size_t cap = n + n / 255 + 16;
        uint8_t *o = malloc(cap);
        size_t m = o2n_lz4_compress(d, n, o, cap, g_tab);
        if (!m && n) return 3;
        return spit(argv[3], o, m);
    }
    if (argc == 5 && !strcmp(argv[1], "unpack")) {
        size_t n, want = strtoul(argv[3], NULL, 0);
        uint8_t *d = slurp(argv[2], &n);
        uint8_t *o = malloc(want + 1);
        if (!d) return 2;
        long r = o2n_lz4_decompress(d, n, o, want);
        if (r != (long)want) return 3;
        return spit(argv[4], o, want);
    }

    test_sha();
    test_lz4_decode();
    test_lz4_encode();
    if (g_fail) {
        printf("CODEC_FAIL (%d)\n", g_fail);
        return 1;
    }
    printf("CODEC_PASS\n");
    return 0;
}
