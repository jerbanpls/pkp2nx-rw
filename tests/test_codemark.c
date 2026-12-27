// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/codemark.h>
#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d failed %s\n", __LINE__, #expr); \
    ++failures; \
} } while (0)

#define CHUNK 0x10000u
static uint8_t pool[4 * CHUNK + 0x4000];

/* A shader's code, different for each `which`. */
static void load(uint64_t off, uint64_t size, uint32_t which)
{
    for (uint64_t i = 0; i < size; i++) {
        which = which * 1664525u + 1013904223u;
        pool[off + i] = (uint8_t)(which >> 24);
    }
}

int main(void)
{
    O2nCodeMarks m;
    CHECK(o2n_code_marks_make(&m, sizeof(pool)));
    CHECK(m.groups == 5);
    load(0, sizeof(pool), 1);

    /* A chunk that starts inside a group, as pools are 16 KiB off a chunk. */
    const uint64_t at = 0x4000;
    CHECK(!o2n_code_all_marked(&m, pool, at, CHUNK));
    o2n_code_mark(&m, pool, at, 0x7600);
    o2n_code_mark(&m, pool, at + 0x7600, 0x7900);
    CHECK(!o2n_code_all_marked(&m, pool, at, CHUNK));
    o2n_code_mark(&m, pool, at + 0xEF00, 0xF01); /* a size is rounded up, */
    CHECK(!o2n_code_all_marked(&m, pool, at, CHUNK));
    o2n_code_mark(&m, pool, at + 0xFF00, 0x0F1); /* also at the end */
    CHECK(o2n_code_all_marked(&m, pool, at, CHUNK));
    CHECK(o2n_code_times_given(&m, at) == 0);
    o2n_code_given(&m, at, CHUNK);
    CHECK(o2n_code_times_given(&m, at) == 1 && o2n_code_times_given(&m, at + CHUNK - 1) == 1);
    CHECK(o2n_code_times_given(&m, 3 * CHUNK) == 0);
    CHECK(!o2n_code_all_marked(&m, pool, at, CHUNK));
    CHECK(!m.stale);

    /* Two shaders are freed and others take their place before the last one of
       the chunk is keyed: the chunk has to stay until the new ones are. */
    const uint64_t two = CHUNK;
    o2n_code_mark(&m, pool, two, 0x7600);
    o2n_code_mark(&m, pool, two + 0x7600, 0x7900);
    load(two, 0x7600, 2);
    load(two + 0x7600, 0x7900, 3);
    o2n_code_mark(&m, pool, two + 0xEF00, 0x1100);
    CHECK(!o2n_code_all_marked(&m, pool, two, CHUNK));
    CHECK(m.stale > 0xE0 && m.stale <= 0xEF);
    o2n_code_mark(&m, pool, two, 0x7600);
    CHECK(!o2n_code_all_marked(&m, pool, two, CHUNK));
    o2n_code_mark(&m, pool, two + 0x7600, 0x7900);
    CHECK(o2n_code_all_marked(&m, pool, two, CHUNK));

    /* The same code loaded there again is what was keyed. */
    const uint64_t stale = m.stale;
    memset(pool + two, 0, 0x7600);
    load(two, 0x7600, 2);
    CHECK(o2n_code_all_marked(&m, pool, two, CHUNK) && m.stale == stale);

    /* All of a chunk replaced, so its group loses every mark. */
    load(two, CHUNK, 9);
    CHECK(!o2n_code_all_marked(&m, pool, two, CHUNK));
    CHECK(!o2n_code_all_marked(&m, pool, two, CHUNK));

    /* Past the end: nothing. */
    CHECK(!o2n_code_all_marked(&m, pool, 5 * CHUNK, CHUNK));
    CHECK(o2n_code_times_given(&m, 1ull << 40) == 0);
    o2n_code_given(&m, 5 * CHUNK, CHUNK);
    o2n_code_marks_end(&m);
    CHECK(!m.group && !m.groups);

    if (failures) {
        return 1;
    }
    puts("CODEMARK_PASS");
    return 0;
}
