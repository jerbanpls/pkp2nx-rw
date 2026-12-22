// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// The loading screen's logic (src/common/loading.c):
//   cc -Iinclude tests/test_loading.c src/common/loading.c src/common/codec.c -o t
//   ./t src/runtime/pictures/loading_light.bin src/runtime/pictures/loading_dark.bin [folder for previews]
#include <o2n/loading.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d failed %s\n", __LINE__, #expr); \
    ++failures; \
} } while (0)

static uint32_t back[O2N_LOADING_PIXELS], bar[O2N_LOADING_BAR_W * O2N_LOADING_BAR_H];

static void picture(const char *path, bool dark, const char *out)
{
    static uint8_t data[1 << 20];
    FILE *f = fopen(path, "rb");
    size_t n = f ? fread(data, 1, sizeof data, f) : 0;
    if (f) fclose(f);
    CHECK(n > 5000 && n < 200000);
    CHECK(o2n_loading_unpack(data, n, back));
    uint32_t opaque = 0;
    for (uint32_t i = 0; i < O2N_LOADING_PIXELS; i++) opaque += back[i] >> 24 == 255;
    CHECK(opaque == O2N_LOADING_PIXELS);
    o2n_loading_bar(bar, back + O2N_LOADING_BAR_Y * O2N_LOADING_W, dark, 640, 1234);
    CHECK(bar[0] == back[O2N_LOADING_BAR_Y * O2N_LOADING_W + O2N_LOADING_BAR_X]);
    CHECK(memcmp(bar, back + O2N_LOADING_BAR_Y * O2N_LOADING_W + O2N_LOADING_BAR_X, 4 * O2N_LOADING_BAR_W) == 0);
    if (out) {
        char name[512];
        for (uint32_t y = 0; y < O2N_LOADING_BAR_H; y++)
            memcpy(back + (O2N_LOADING_BAR_Y + y) * O2N_LOADING_W + O2N_LOADING_BAR_X,
                   bar + y * O2N_LOADING_BAR_W, 4 * O2N_LOADING_BAR_W);
        snprintf(name, sizeof name, "%s/%s.ppm", out, dark ? "dark" : "light");
        f = fopen(name, "wb");
        fprintf(f, "P6\n%u %u\n255\n", O2N_LOADING_W, O2N_LOADING_H);
        for (uint32_t i = 0; i < O2N_LOADING_PIXELS; i++) fwrite(&back[i], 1, 3, f);
        fclose(f);
    }
    o2n_loading_bar(bar, back + O2N_LOADING_BAR_Y * O2N_LOADING_W, dark, 0, 0);
    o2n_loading_bar(bar, back + O2N_LOADING_BAR_Y * O2N_LOADING_W, dark, 5000, UINT64_MAX);
    data[0] = 'x';
    CHECK(!o2n_loading_unpack(data, n, back));
    data[0] = 'P';
    CHECK(!o2n_loading_unpack(data, n / 2, back));
    CHECK(!o2n_loading_unpack(data, 100, back));
}

int main(int argc, char **argv)
{
    if (argc < 3) return 2;
    picture(argv[1], false, argc > 3 ? argv[3] : NULL);
    picture(argv[2], true, argc > 3 ? argv[3] : NULL);

    uint32_t counted = 0;
    for (uint32_t i = 0; i < O2N_LOADING_GRID; i++) counted += o2n_loading_counts(i);
    CHECK(counted == O2N_LOADING_GRID - 4 * 5);
    CHECK(o2n_loading_counts(0) && !o2n_loading_counts(O2N_LOADING_GRID - 1));

    O2nLoading l;
    o2n_loading_start(&l, 0); /* the usual start: black, then the title */
    CHECK(l.up && !l.over);
    for (uint64_t ms = 0; ms < 90000; ms += 133) o2n_loading_look(&l, false, ms);
    CHECK(l.up && !l.over);
    o2n_loading_look(&l, true, 90000);
    CHECK(l.up); /* one look is not enough */
    o2n_loading_look(&l, true, 90133);
    CHECK(!l.up && !l.over);
    o2n_loading_look(&l, true, 95000);
    CHECK(l.over);
    o2n_loading_look(&l, false, 99000);
    o2n_loading_look(&l, false, 109000);
    CHECK(!l.up); /* never again in play */

    o2n_loading_start(&l, 0); /* a logo for two seconds, then black again */
    o2n_loading_look(&l, true, 1000);
    o2n_loading_look(&l, true, 3000);
    CHECK(!l.up);
    o2n_loading_look(&l, false, 3100);
    CHECK(!l.up);
    o2n_loading_look(&l, false, 3600);
    CHECK(l.up && !l.over);

    o2n_loading_start(&l, 1000000); /* the bar with a last start to go by */
    CHECK(o2n_loading_progress(&l, 0, 0) == 0);
    CHECK(o2n_loading_progress(&l, 500000, 10) == 500);
    CHECK(o2n_loading_progress(&l, 400000, 20) == 500);
    CHECK(o2n_loading_progress(&l, 9000000, 30) == 970);
    CHECK(l.up);
    o2n_loading_progress(&l, 0, 180000);
    CHECK(l.over && !l.up);
    o2n_loading_start(&l, 0); /* and without */
    CHECK(o2n_loading_progress(&l, 0, 35000) == 500);
    CHECK(o2n_loading_progress(&l, 0, 170000) < 970);
    if (failures) return 1;
    puts("LOADING_PASS");
    return 0;
}
