/* The missing game files check (o2n/romfs_expect.h) on real folders.
   Build: cc -std=c11 -Wall -Iinclude tests/test_romfs_expect.c src/common/romfs_expect.c
          src/common/romfs.c src/common/util.c
   Run with an empty scratch folder as the only argument, or as
   --check <romfs folder> (tests/test_romfs_expect_push.py). */
#include <o2n/romfs_expect.h>

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static char g_root[600];

static const char *at(const char *rel)
{
    static char p[2][900];
    static int k;
    k ^= 1;
    snprintf(p[k], sizeof(p[k]), "%s/%s", g_root, rel);
    return p[k];
}

static void put(const char *rel, size_t n)
{
    FILE *f = fopen(at(rel), "wb");
    assert(f);
    for (size_t i = 0; i < n; i++) {
        fputc((int)(i & 0xff), f);
    }
    fclose(f);
}

static void put_text(const char *rel, const char *text)
{
    FILE *f = fopen(at(rel), "wb");
    assert(f);
    fputs(text, f);
    fclose(f);
}

int main(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "--check") == 0) {
        /* For tests/test_romfs_expect_push.py: the check on a folder the PC script wrote. */
        char m[200];
        bool ok = o2n_romfs_expect_check(argv[2], m, sizeof(m));
        printf("%s%s\n", ok ? "OK" : "STOP: ", m);
        return ok ? 0 : 1;
    }
    assert(argc == 2);
    snprintf(g_root, sizeof(g_root), "%s", argv[1]);
    uint32_t files;
    uint64_t bytes;

    /* Parsing. */
    const char *good = "# PKP2NX\nfiles 45\r\nbytes 8213955556\n";
    assert(o2n_romfs_expect_parse(good, strlen(good), &files, &bytes) == 0);
    assert(files == 45 && bytes == 8213955556ull);
    const char *half = "files 3\n";
    assert(o2n_romfs_expect_parse(half, strlen(half), &files, &bytes) == -1);
    const char *junk = "files 3x\nbytes 9\n";
    assert(o2n_romfs_expect_parse(junk, strlen(junk), &files, &bytes) == -1);
    const char *big = "files 99999999999\nbytes 1\n";
    assert(o2n_romfs_expect_parse(big, strlen(big), &files, &bytes) == -1);

    /* A folder: 2 files at the top, 1 in a subfolder, 1 split in 2 parts, 1 empty folder. */
    assert(mkdir(at("romfs"), 0777) == 0);
    assert(mkdir(at("romfs/sub"), 0777) == 0);
    assert(mkdir(at("romfs/empty"), 0777) == 0);
    assert(mkdir(at("romfs/sub/big.bin.o2n-parts"), 0777) == 0);
    put("romfs/a.bin", 100);
    put("romfs/b.bin", 0);
    put("romfs/sub/c.bin", 50);
    put("romfs/sub/big.bin.o2n-parts/0", 300);
    put("romfs/sub/big.bin.o2n-parts/1", 7);
    assert(o2n_romfs_tally(at("romfs"), &files, &bytes) == 0);
    assert(files == 4 && bytes == 457);

    char msg[200];
    /* No list beside the folder: nothing to check. */
    assert(o2n_romfs_expect_check(at("romfs"), msg, sizeof(msg)) && msg[0] == 0);
    /* The same as the list. */
    put_text("romfs.o2n-expect", "files 4\nbytes 457\n");
    assert(o2n_romfs_expect_check(at("romfs"), msg, sizeof(msg)));
    /* More on the card than listed (an extra file) still starts. */
    put_text("romfs.o2n-expect", "files 3\nbytes 400\n");
    assert(o2n_romfs_expect_check(at("romfs"), msg, sizeof(msg)));
    /* A file missing. */
    put_text("romfs.o2n-expect", "files 45\nbytes 8213955556\n");
    assert(!o2n_romfs_expect_check(at("romfs"), msg, sizeof(msg)));
    printf("message: %s\n", msg);
    assert(strstr(msg, "4 of 45 files") && strstr(msg, "0.0 of 8.2 GB") &&
           strstr(msg, "Copy to the Console"));
    /* All files there, one cut short. */
    put_text("romfs.o2n-expect", "files 4\nbytes 458\n");
    assert(!o2n_romfs_expect_check(at("romfs"), msg, sizeof(msg)));
    assert(strstr(msg, "4 of 4 files"));
    /* A list we cannot read never blocks the game. */
    put_text("romfs.o2n-expect", "garbage\n");
    assert(o2n_romfs_expect_check(at("romfs"), msg, sizeof(msg)));
    /* The packed form is not checked here (its index guards it). */
    put_text("romfs.o2n-expect", "files 45\nbytes 9\n");
    assert(mkdir(at("romfs.o2n-pack"), 0777) == 0);
    put("romfs.o2n-pack/index", 8);
    assert(o2n_romfs_expect_check(at("romfs"), msg, sizeof(msg)));
    /* A list but no folder at all: the copy stopped before the first file. */
    put_text("gone.o2n-expect", "files 45\nbytes 8213955556\n");
    assert(!o2n_romfs_expect_check(at("gone"), msg, sizeof(msg)));
    printf("message: %s\n", msg);
    assert(strstr(msg, "missing") && strstr(msg, "45 files"));
    /* No path: nothing to check. */
    assert(o2n_romfs_expect_check("", msg, sizeof(msg)));
    puts("romfs_expect: all checks passed");
    return 0;
}
