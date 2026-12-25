// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/util.h>
#include <o2n/spin.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int failures;
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d failed %s\n", __LINE__, #expr); \
    ++failures; \
} } while (0)

/* Benchmark a runtime-style message followed by a bounded copy and comparison. */
static void bench(void)
{
    char a[128], b[128];
    unsigned sum = 0;
    clock_t start = clock();
    for (unsigned i = 0; i < 2000000; ++i) {
        sum += o2n_snprintf(a, sizeof a, "%s+0x%08x: %u %lu", "main", i, i%100, (long unsigned)i);
        sum += o2n_strlcpy(b, a, sizeof b);
        sum += o2n_strcmp(a, b);
    }
    printf("%.2f M/s sum=%u\n", 2.0*CLOCKS_PER_SEC/(clock()-start), sum);
}

static void compare(const char *format, ...)
{
    char ref[192], got[192];
    for (size_t cap = 0; cap <= sizeof got; ++cap) {
        va_list args;
        va_start(args, format);
        memset(ref, '@', sizeof ref);
        memset(got, '@', sizeof got);
        int len = vsnprintf(ref, cap, format, args);
        va_end(args);
        va_start(args, format);
        CHECK(o2n_vsnprintf(got, cap, format, args) == len);
        va_end(args);
        CHECK(!memcmp(ref, got, sizeof ref));
    }
}

/* Every address but the number 7 that a wrong format would take for a text. */
static bool not_seven(uint64_t addr, uint64_t size) { return size && addr != 7; }

static int checked(char *to, size_t size, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    const int len = o2n_vsnprintf_checked(to, size, format, args, not_seven);
    va_end(args);
    return len;
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "bench")) { bench(); return 0; }
    char a[100], b[100];
    for (size_t n = 0; n <= 80; ++n) {
        memset(a, 0, sizeof a);
        memset(b, 0, sizeof b);
        o2n_memset(a+1, 0x1fe, n);
        memset(b+1, 0xfe, n);
        CHECK(!memcmp(a, b, sizeof a));
        CHECK(!o2n_memcmp(a+1, b+1, n));
        if (n) CHECK(o2n_memcmp(a+1, b, n) > 0);
        o2n_memcpy(b+3, a+1, n);
        CHECK(!memcmp(a+1, b+3, n) && !b[n+3]);
    }
    CHECK(o2n_strlen("hello") == 5 && !o2n_strlen(""));
    CHECK(o2n_strcmp("\xff", "x") > 0 && !o2n_strcmp("ok", "ok"));
    CHECK(o2n_strcmp("a","aa") < 0 && o2n_strncmp("aa","ab",2) < 0);
    for (size_t n = 0; n <= 8; ++n) {
        CHECK(o2n_strnlen("hello", n) == (n < 5 ? n : 5));
        CHECK((o2n_strncmp("abc", "abd", n) == 0) == (n <= 2));
        memset(a, '@', sizeof a);
        CHECK(o2n_strlcpy(a, "abc", n) == 3);
        CHECK(a[n] == '@' && (!n || (!strncmp(a,"abc",n-1) && !a[n<4?n-1:3])));
        strcpy(a,"xy");
        CHECK(o2n_strlcat(a, "abc", n) == (n < 2 ? n : 2)+3);
        CHECK(n <= 2 ? !strcmp(a,"xy") : (!strncmp(a,"xyabc",n-1) && !a[n<6?n-1:5]));
    }
    compare("%-9s:%.*s:%c:%%:%i", "test", 3, "abcd", 'X', -17);
    compare("%08d %10u %x %X %06x", -15, UINT_MAX, 42, 0xbeef, 0);
    compare("%ld %lld %zu %zx %llu %lx %llX", LONG_MIN, LLONG_MIN, (size_t)99,
            (size_t)66, ULLONG_MAX, 17ul, 123ull);
    compare("%d %.*s %.*s", INT_MIN, 0, "abc", -1, "def");
    compare("%#x %#X %#x %#010x|%-#8x|%s", 0xabcu, 0xabcu, 0u, 0x12u, 0x3u, "after");
    compare("% d % d %+d % 6d %s", 5, -5, 5, 42, "after");
    compare("%hd %hhd %hu %hhu %hx %s", 70000, 300, 70000, 300, 0x12345, "after");
    compare("%jd %ju %td %jx %s", INTMAX_MIN, UINTMAX_MAX, (ptrdiff_t)-3, (uintmax_t)255, "after");
    CHECK(checked(a, sizeof a, "%s|%s|%.2s", "text", (const char *)7, "abc") == 20);
    CHECK(!strcmp(a, "text|(unreadable)|ab"));
    CHECK(o2n_snprintf(NULL, 0, "%s", "abc") == 3);
    /* Black-box conventions: null pointers print 0x0, short joins leave dst intact. */
    CHECK(o2n_snprintf(a, sizeof a, "%p %p", (void *)123, (void *)0) == 8);
    CHECK(!strcmp(a,"0x7b 0x0"));
    strcpy(a, "kept");
    CHECK(!o2n_path_join(a, 3, "a","b") && !strcmp(a,"kept"));
    CHECK(o2n_path_join(a, 4, "a//","/b") && !strcmp(a,"a/b"));
    CHECK(o2n_path_join(a, 4, "","b") && !strcmp(a,"/b"));
    o2n_wr64(a+1, UINT64_C(0x1122334455667788));
    CHECK(o2n_rd32(a+1) == 0x55667788 && o2n_rd64(a+1) == UINT64_C(0x1122334455667788));
    /* The published FNV-1a value of "foobar", also when it comes in two parts. */
    CHECK(o2n_fnv64(o2n_fnv64(O2N_FNV64_INIT, "foo", 3), "bar", 3) == UINT64_C(0x85944171f73967e8));
    /* What a waiting lock calls between its tries: it must come back. */
    o2n_spin_yield();
    if (failures) return 1;
    puts("UTIL_PASS");
}
