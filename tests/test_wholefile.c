// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// include/o2n/wholefile.h with a power cut before every single step, on a card that does not
// rename over a file: the old text or the new one is read afterwards, never less.
// Build: cc -std=gnu11 -D_GNU_SOURCE -Wall -Iinclude tests/test_wholefile.c src/common/util.c -o test_wholefile
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static long calls, cut_at, fail_at;
static int step(void)
{
    ++calls;
    if (calls == cut_at)
        _exit(7);
    return calls == fail_at ? (errno = EIO, -1) : 0;
}
static int card_rename(const char *a, const char *b)
{
    if (step())
        return -1;
    if (access(b, F_OK) == 0) {
        errno = EEXIST;
        return -1;
    }
    return rename(a, b);
}
static FILE *card_open(const char *p, const char *m) { return step() ? NULL : fopen(p, m); }
static size_t card_write(const void *d, size_t s, size_t n, FILE *f)
{
    size_t half = fwrite(d, s, n / 2, f);
    fflush(f);
    return step() ? half : half + fwrite((const char *)d + half, s, n - half, f);
}
#define rename card_rename
#define fopen card_open
#define fwrite card_write
#define remove(p) (step() ? -1 : remove(p))
#define fsync(d) (step() ? -1 : fsync(d))
#include "../src/common/wholefile.c"
#undef rename
#undef fopen
#undef fwrite
#undef remove

static int failures;
#define CHECK(e) do { if (!(e)) { fprintf(stderr, "line %d cut %ld fail %ld: %s\n", __LINE__, cut_at, fail_at, #e); ++failures; } } while (0)
static const char OLD[] = "the old settings\n", NEW[] = "the new settings, longer than the old ones\n";

static void setup(void)
{
    remove("s.ini.new");
    FILE *f = fopen("s.ini", "w");
    fputs(OLD, f);
    fclose(f);
}

static int reads(const char *want)
{
    char text[200] = "";
    cut_at = fail_at = 0;
    FILE *f = o2n_file_open("s.ini");
    if (!f)
        return 0;
    text[fread(text, 1, sizeof text - 1, f)] = 0;
    fclose(f);
    return !strcmp(text, want);
}

int main(void)
{
    char dir[] = "/tmp/o2n-whole-XXXXXX";
    if (!mkdtemp(dir) || chdir(dir))
        return 2;
    CHECK(!o2n_file_open("s.ini") && errno == ENOENT);
    CHECK(o2n_file_replace("s.ini", OLD, strlen(OLD)) && reads(OLD));
    for (int kind = 0; kind < 2; ++kind) {
        int cuts = 0;
        for (long at = 1; at < 20; ++at) {
            setup();
            fflush(NULL);
            const pid_t child = fork();
            if (!child) {
                calls = 0;
                *(kind ? &fail_at : &cut_at) = at;
                const bool ok = o2n_file_replace("s.ini", NEW, strlen(NEW));
                fflush(NULL);
                _exit(calls < at ? 1 : ok ? 2 : 3);
            }
            int how = 0;
            waitpid(child, &how, 0);
            const int code = WEXITSTATUS(how);
            if (code == 1)
                break;
            ++cuts;
            const int is_new = reads(NEW);
            CHECK(is_new || reads(OLD));
            if (code == 2)
                CHECK(is_new);
            /* and the next save works, whatever is left */
            CHECK(o2n_file_replace("s.ini", OLD, strlen(OLD)) && reads(OLD));
        }
        CHECK(cuts >= 5);
    }
    /* Removed is removed, also with half of a cut save beside it: the old text or none is read. */
    for (int kind = 0; kind < 2; ++kind) {
        for (long at = 1; at < 4; ++at) {
            setup();
            FILE *f = fopen("s.ini.new", "w");
            fputs("half of", f);
            fclose(f);
            const pid_t child = fork();
            if (!child) {
                calls = 0;
                *(kind ? &fail_at : &cut_at) = at;
                _exit(o2n_file_remove("s.ini") ? 2 : 3);
            }
            int how = 0;
            waitpid(child, &how, 0);
            CHECK(WEXITSTATUS(how) == (at == 3 ? 2 : kind ? 3 : 7));
            f = o2n_file_open("s.ini");
            CHECK(!f == (at == 3));
            if (f) {
                fclose(f);
                CHECK(reads(OLD));
            }
        }
    }
    CHECK(o2n_file_remove("s.ini"));
    remove("s.ini");
    remove("s.ini.new");
    if (chdir("/") || rmdir(dir))
        ++failures;
    puts(failures ? "FAILED" : "ok");
    return failures != 0;
}
