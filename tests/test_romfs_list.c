// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

/* Which files of a language pack are used (src/runtime/romfs_list.c): all of a
   whole pack, none of one whose copy stopped part way.
   cc -Iinclude -Isrc/runtime tests/test_romfs_list.c src/runtime/romfs_list.c
      src/common/{romfs,util,log}.c */
#include "romfs_list.h"
#include <o2n/util.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d failed %s\n", __LINE__, #expr); \
    ++failures; \
} } while (0)

static void put(const char *path, const void *data, size_t size)
{
    FILE *fp = fopen(path, "wb");
    if (!fp || fwrite(data, 1, size, fp) != size || fclose(fp)) exit(2);
}

/* Two entries: one stored as it is, one compressed. The data ends at `end`. */
static void put_index(const char *path, uint64_t end)
{
    uint8_t index[64] = {0};
    o2n_wr64(index + 8, 100);
    o2n_wr64(index + 16, 100);
    o2n_wr64(index + 32, 128);
    o2n_wr64(index + 40, 5000);
    o2n_wr64(index + 48, end - 128);
    o2n_wr64(index + 56, 1);
    put(path, index, sizeof index);
}

/* How many of the pack's files are used over the game's. */
static uint32_t used(void)
{
    O2nRomfsList list = {0};
    if (!romfs_list_folder(&list, "game")) exit(2);
    const uint32_t n = romfs_list_langpack(&list, "pack");
    uint32_t marked = 0;
    for (uint32_t i = 0; i < list.n; ++i) marked += list.stored[i] == ROMFS_LANGPACK;
    CHECK(marked == n);
    romfs_list_free(&list);
    return n;
}

int main(void)
{
    static const uint8_t zero[1000];
    char root[1024];
    snprintf(root, sizeof root, "%s/langpack-XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    if (!mkdtemp(root) || chdir(root)) return 2;
    if (mkdir("game", 0700) || mkdir("game/sub", 0700) || mkdir("pack", 0700) ||
        mkdir("pack/sub", 0700)) return 2;
    put_index("game/sub/LI_C0_R.IDX", 400);
    put("game/sub/LD_C0_R.BIN", zero, 400);
    put("game/font.bin", zero, 10);
    put("game/other.idx", zero, 7);

    CHECK(used() == 0); /* an empty pack */
    put("pack/font.bin", zero, 20);
    put("pack/other.idx", zero, 7); /* an index of a kind we do not know */
    CHECK(used() == 2);

    put_index("pack/sub/LI_C0_R.IDX", 700);
    CHECK(used() == 0); /* the index without its data */
    put("pack/sub/LD_C0_R.BIN", zero, 699);
    CHECK(used() == 0); /* cut short */
    put("pack/sub/LD_C0_R.BIN", zero, 700);
    CHECK(used() == 4);
    remove("pack/sub/LI_C0_R.IDX");
    CHECK(used() == 0); /* the data without its index */
    put("pack/sub/LD_C0_R.BIN", zero, 400);
    CHECK(used() == 3); /* changed in place: the game's index fits */
    put("pack/sub/LI_C0_R.IDX", zero, 96);
    CHECK(used() == 0); /* for another version */
    return failures != 0;
}
