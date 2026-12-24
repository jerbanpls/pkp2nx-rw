// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// The recording of the game's own loading strip (src/common/strip.c), with a drawn one:
//   cc -Iinclude tests/test_strip.c src/common/strip.c src/common/codec.c -o t && ./t
#include <o2n/strip.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d failed %s\n", __LINE__, #expr); \
    ++failures; \
} } while (0)

#define PICTURES 200u
static uint32_t px[O2N_STRIP_PIXELS], shown[2][O2N_STRIP_PIXELS];
static uint8_t file[O2N_STRIP_FILE_MAX], broken[O2N_STRIP_FILE_MAX], work[O2N_STRIP_BAND_MAX];
static O2nStripPacker packer;

/* A sky, blocks that drift and a figure that goes across; light of 256. */
static void draw(uint32_t n, uint32_t light)
{
    for (uint32_t y = 0; y < O2N_STRIP_H; y++) {
        for (uint32_t x = 0; x < O2N_LOADING_W; x++) {
            uint32_t r = 62, g = 66 + y / 16, b = 130 + y / 8;
            if ((x + n / 2) / 100 % 3 == 1 && y > 100) r = 75, g = 100, b = 165;
            const uint32_t at = n * 6;
            if (x >= at && x < at + 80 && y > 150 && y < 240) r = 185, g = 160, b = 255;
            const bool in = y >= 4 && y < O2N_STRIP_H - 3;
            px[y * O2N_LOADING_W + x] = in ? 0xff000000u | (b * light >> 8) << 16 |
                                             (g * light >> 8) << 8 | (r * light >> 8) : 0x12000000u;
        }
    }
}

static uint32_t light_of(uint32_t n)
{
    return n < 10 ? 60 + n * 19 : n > PICTURES - 10 ? (PICTURES - n) * 25 : 256;
}

static bool same(const uint32_t *a)
{
    for (uint32_t i = 0; i < O2N_STRIP_PIXELS; i++) {
        for (uint32_t s = 0; s < 24; s += 8)
            if (abs((int)(a[i] >> s & 255u) - (int)(px[i] >> s & 255u)) > 2) return false;
        if (a[i] >> 24 != 255) return false;
    }
    return true;
}

int main(void)
{
    bool lit[O2N_LOADING_GRID];
    for (uint32_t i = 0; i < O2N_LOADING_GRID; i++) lit[i] = i / 16 >= 2 && i / 16 <= 4;
    CHECK(o2n_strip_grid(lit));
    lit[7 * 16 + 8] = true; /* the text */
    CHECK(o2n_strip_grid(lit));
    lit[7 * 16 + 15] = true; /* the small figure of the start */
    CHECK(!o2n_strip_grid(lit));
    lit[7 * 16 + 15] = false;
    lit[0] = true;
    CHECK(!o2n_strip_grid(lit));
    memset(lit, 1, sizeof lit);
    CHECK(!o2n_strip_grid(lit));
    memset(lit, 0, sizeof lit);
    CHECK(!o2n_strip_grid(lit));

    draw(50, 256);
    CHECK(o2n_strip_there(px));
    px[5] = 0xffffffffu;
    CHECK(!o2n_strip_there(px));
    draw(50, 0);
    CHECK(!o2n_strip_there(px));

    O2nStripHead h = {{'P', 'K', 'D', '1'}, O2N_LOADING_W, O2N_STRIP_Y, O2N_STRIP_H, O2N_STRIP_BANDS,
                      PICTURES, PICTURES * O2N_STRIP_STEP_MS, 0};
    size_t size = sizeof h;
    for (uint32_t n = 0; n < PICTURES; n++) {
        draw(n, light_of(n));
        const size_t k = o2n_strip_pack(&packer, px, n * O2N_STRIP_STEP_MS);
        CHECK(k <= sizeof packer.out && size + k < sizeof file);
        memcpy(file + size, packer.out, k);
        size += k;
        if (n == 100) CHECK(!o2n_strip_dark(&packer));
    }
    CHECK(o2n_strip_dark(&packer));
    h.bytes = (uint32_t)(size - sizeof h);
    memcpy(file, &h, sizeof h);
    printf("%u pictures, %zu bytes\n", PICTURES, size);

    O2nStrip s;
    CHECK(o2n_strip_open(&s, file, size));
    O2nStripPlace place[2] = {{0}, {0}};
    /* Two pictures in turn, as on the console, twice through and into the gap. */
    for (uint32_t k = 0; k < 2 * PICTURES; k++) {
        const uint32_t n = k % PICTURES;
        const uint64_t ms = (uint64_t)(k / PICTURES) * (h.ms + O2N_STRIP_GAP_MS) + n * O2N_STRIP_STEP_MS + 5;
        CHECK(o2n_strip_show(&s, &place[k & 1], shown[k & 1], work, ms) == O2N_STRIP_CHANGED);
        CHECK(o2n_strip_show(&s, &place[k & 1], shown[k & 1], work, ms) == O2N_STRIP_SAME);
        if (n % 9 == 0) {
            draw(n, light_of(n));
            CHECK(same(shown[k & 1]));
        }
    }
    CHECK(o2n_strip_show(&s, &place[0], shown[0], work, h.ms + 10) == O2N_STRIP_CHANGED);
    CHECK(shown[0][O2N_STRIP_PIXELS / 2] == 0xff000000u);
    CHECK(o2n_strip_show(&s, &place[0], shown[0], work, h.ms + 20) == O2N_STRIP_SAME);
    /* After a long wait it catches up within some calls. */
    place[0] = (O2nStripPlace){0};
    for (int i = 0; i < 20; i++) o2n_strip_show(&s, &place[0], shown[0], work, 150 * O2N_STRIP_STEP_MS);
    draw(150, 256);
    CHECK(same(shown[0]));

    /* Noise: the largest a picture gets. Then the fade. */
    memset(&packer, 0, sizeof packer);
    for (uint32_t i = 0; i < O2N_STRIP_PIXELS; i++) px[i] = (uint32_t)rand() * 2654435761u;
    CHECK(o2n_strip_pack(&packer, px, 0) <= sizeof packer.out);
    memset(&packer, 0, sizeof packer);
    for (uint32_t i = 0; i < O2N_STRIP_PIXELS; i++) px[i] = i % 9 ? 0 : (uint32_t)rand() * 2654435761u;
    CHECK(o2n_strip_pack(&packer, px, 0) <= sizeof packer.out);
    for (uint32_t k = 10; k; k--) o2n_strip_pack_dim(&packer, k - 1, k, 0);
    CHECK(o2n_strip_dark(&packer));

    /* Damaged files: refused, or at worst wrong colours. */
    CHECK(!o2n_strip_open(&s, file, size - 1));
    CHECK(!o2n_strip_open(&s, file, 10));
    srand(4);
    uint32_t refused = 0;
    for (int k = 0; k < 60; k++) {
        memcpy(broken, file, size);
        for (int i = 0; i < 40; i++) broken[(size_t)rand() % size] ^= (uint8_t)(1 + rand() % 255);
        if (!o2n_strip_open(&s, broken, size)) { refused++; continue; }
        place[0] = (O2nStripPlace){0};
        for (uint32_t n = 0; n < 40; n++)
            if (o2n_strip_show(&s, &place[0], shown[0], work, n * 300) == O2N_STRIP_BAD) { refused++; break; }
    }
    CHECK(refused > 20);
    printf(failures ? "failed\n" : "ok\n");
    return failures != 0;
}
