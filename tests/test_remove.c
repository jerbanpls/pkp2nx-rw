// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// Contract test for include/o2n/remove.h, written from the header and the
// parts table in scripts/sdftp.py (rm-game). Where the header is silent the
// answer was found by feeding the first implementation inputs (black box);
// those cases say so.
//
// Build: cc -std=gnu11 -Wall -Iinclude tests/test_remove.c src/common/remove.c -o test_remove
// SAFETY: every file this test creates or deletes lives inside one folder made
// by mkdtemp() under $TMPDIR (or /tmp). Nothing else is ever touched: the
// cleanup refuses any path that is not inside that folder.
#include <o2n/remove.h>

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int failures;
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d failed %s\n", __LINE__, #expr); \
    ++failures; \
} } while (0)

static char base[400];  // the temp folder this test owns
static char root[420];  // base/PKP2NX, the "card" root given to the functions

// ---- temp folder helpers: nothing outside `base` is ever created or deleted

static int inside_base(const char *p) {
    size_t n = strlen(base);
    return strncmp(p, base, n) == 0 && p[n] == '/' && !strstr(p, "/../");
}

static void mkdirs(const char *path) {
    char t[700];
    snprintf(t, sizeof t, "%s", path);
    if (!inside_base(t)) { fprintf(stderr, "refusing mkdir %s\n", t); exit(2); }
    for (char *c = t + strlen(base) + 1; *c; ++c) {
        if (*c == '/') { *c = 0; mkdir(t, 0777); *c = '/'; }
    }
    mkdir(t, 0777);
}

// relative to `base`, e.g. "PKP2NX/games/g/settings.ini"
static void put(const char *rel, const char *text) {
    char p[700];
    snprintf(p, sizeof p, "%s/%s", base, rel);
    char d[700];
    snprintf(d, sizeof d, "%s", p);
    char *s = strrchr(d, '/');
    *s = 0;
    mkdirs(d);
    FILE *f = fopen(p, "w");
    if (!f) { fprintf(stderr, "cannot create %s\n", p); exit(2); }
    fputs(text, f);
    fclose(f);
}

static void dir(const char *rel) {
    char p[700];
    snprintf(p, sizeof p, "%s/%s", base, rel);
    mkdirs(p);
}

static void link_to(const char *target_rel, const char *link_rel) {
    char t[700], l[700];
    snprintf(t, sizeof t, "%s/%s", base, target_rel);
    snprintf(l, sizeof l, "%s/%s", base, link_rel);
    if (symlink(t, l) != 0) { perror("symlink"); exit(2); }
}

static int kind(const char *rel) {  // 0 absent, 1 file, 2 dir, 3 symlink
    char p[700];
    snprintf(p, sizeof p, "%s/%s", base, rel);
    struct stat st;
    if (lstat(p, &st) != 0) return 0;
    if (S_ISLNK(st.st_mode)) return 3;
    return S_ISDIR(st.st_mode) ? 2 : 1;
}

static void mode(const char *rel, mode_t m) {
    char p[700];
    snprintf(p, sizeof p, "%s/%s", base, rel);
    chmod(p, m);
}

static void wipe(const char *p) {  // never follows links, never leaves base
    if (strcmp(p, base) != 0 && !inside_base(p)) { fprintf(stderr, "refusing to delete %s\n", p); exit(2); }
    struct stat st;
    if (lstat(p, &st) != 0) return;
    if (S_ISDIR(st.st_mode)) {
        chmod(p, 0755);
        DIR *d = opendir(p);
        if (d) {
            struct dirent *e;
            while ((e = readdir(d))) {
                if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
                char c[800];
                snprintf(c, sizeof c, "%s/%s", p, e->d_name);
                wipe(c);
            }
            closedir(d);
        }
        rmdir(p);
    } else {
        unlink(p);
    }
}

static unsigned count_entries(const char *p) {  // the path itself and all below
    struct stat st;
    if (lstat(p, &st) != 0) return 0;
    unsigned n = 1;
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(p);
        struct dirent *e;
        while (d && (e = readdir(d))) {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            char c[800];
            snprintf(c, sizeof c, "%s/%s", p, e->d_name);
            n += count_entries(c);
        }
        if (d) closedir(d);
    }
    return n;
}

static void fresh(void) {  // empty card root, plus a bystander folder outside it
    char p[700];
    snprintf(p, sizeof p, "%s/PKP2NX", base);
    wipe(p);
    snprintf(p, sizeof p, "%s/outside", base);
    wipe(p);
    dir("PKP2NX");
    put("outside/keep.txt", "keep");
}

// ---- plan helpers

static int cmp_str(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}

// "part:dir:path-below-root" of every target, sorted, one per line.
static char dumped[40000];
static int plan_dump(const O2nRemovePlan *pl) {
    char *lines[O2N_RM_TARGET_MAX];
    static char store[O2N_RM_TARGET_MAX][O2N_PATH_MAX + 16];
    size_t rl = strlen(root);
    for (uint32_t i = 0; i < pl->count; ++i) {
        const char *p = pl->t[i].path;
        if (strncmp(p, root, rl) != 0) return -1;
        snprintf(store[i], sizeof store[i], "%u:%d:%s", (unsigned)pl->t[i].part,
                 pl->t[i].dir ? 1 : 0, p + rl);
        lines[i] = store[i];
    }
    qsort(lines, pl->count, sizeof lines[0], cmp_str);
    dumped[0] = 0;
    for (uint32_t i = 0; i < pl->count; ++i) {
        strcat(dumped, lines[i]);
        strcat(dumped, "\n");
    }
    return 0;
}

static int do_plan(const char *folder, const char *title, uint32_t parts, O2nRemovePlan *pl) {
    char err[200] = "";
    memset(pl, 0, sizeof *pl);
    int r = o2n_remove_plan(&(O2nRemoveGame){root, folder, title}, parts, pl, err, sizeof err);
    return r;
}

static int plan_is(const char *folder, const char *title, uint32_t parts, const char *expect) {
    static O2nRemovePlan pl;
    if (do_plan(folder, title, parts, &pl) != 0) return 0;
    if (plan_dump(&pl) != 0) return 0;
    if (strcmp(dumped, expect) != 0) {
        fprintf(stderr, "plan %x gave:\n%swanted:\n%s", parts, dumped, expect);
        return 0;
    }
    // the parts go in order: never a smaller part after a larger one
    for (uint32_t i = 1; i < pl.count; ++i)
        if (pl.t[i].part < pl.t[i - 1].part) return 0;
    return 1;
}

#define R O2N_RM_BIT(O2N_RM_ROMFS)
#define C O2N_RM_BIT(O2N_RM_CODE)
#define P O2N_RM_BIT(O2N_RM_PACK)
#define F O2N_RM_BIT(O2N_RM_FIX)
#define M O2N_RM_BIT(O2N_RM_MOVIES)
#define L O2N_RM_BIT(O2N_RM_LOGS)
#define S O2N_RM_BIT(O2N_RM_SETTINGS)
#define T O2N_RM_BIT(O2N_RM_TITLE)
#define ALL O2N_RM_BIT(O2N_RM_GAME)

// a card with one fully loaded game "g" (title "T"), a neighbour "h", and
// the files that must never go
static void full_card(void) {
    fresh();
    const char *files[] = {
        "PKP2NX/games/g/base/romfs/a/b.bin", "PKP2NX/games/g/base/exefs/main",
        "PKP2NX/games/g/base.off1/romfs/x", "PKP2NX/games/g/base.off1/exefs/m",
        "PKP2NX/games/g/updates/u1/romfs/z", "PKP2NX/games/g/updates/u1/exefs/m",
        "PKP2NX/games/g/updates/u2/romfs.o2n-pack/index", "PKP2NX/games/g/modules/m.nro",
        "PKP2NX/games/g/updates/u2/romfs.o2n-expect", "PKP2NX/games/g/aoc/0100000000000001/romfs/d",
        "PKP2NX/games/g/shaders.pack", "PKP2NX/games/g/shaders.pack.part",
        "PKP2NX/games/g/shaders.1.pack", "PKP2NX/games/g/shaders.fix.pack",
        "PKP2NX/games/g/shaders.sbuf", "PKP2NX/games/g/shaders.gsfold",
        "PKP2NX/games/g/shaders-warm.txt", "PKP2NX/games/g/movies.pack",
        "PKP2NX/games/g/logs/l1", "PKP2NX/games/g/logs/sub/l2", "PKP2NX/games/g/drawdump.txt",
        "PKP2NX/games/g/settings.ini", "PKP2NX/games/g/game.ini",
        "PKP2NX/install/T.nsp", "PKP2NX/install/T.nsp.part", "PKP2NX/install/Other.nsp",
        "PKP2NX/install/T.install.ini", "PKP2NX/install/Other.install.ini",
        "PKP2NX/games/h/settings.ini", "PKP2NX/games/h/base/romfs/q",
        "PKP2NX/card-id", "PKP2NX/PKP2NX.nro", "PKP2NX/logs/shared.log",
    };
    for (size_t i = 0; i < sizeof files / sizeof *files; ++i) put(files[i], "x");
}

static int untouched_bystanders(void) {
    return kind("PKP2NX/games/h/settings.ini") == 1 && kind("PKP2NX/games/h/base/romfs/q") == 1 &&
           kind("PKP2NX/card-id") == 1 && kind("PKP2NX/PKP2NX.nro") == 1 &&
           kind("PKP2NX/logs/shared.log") == 1 && kind("PKP2NX/install/Other.nsp") == 1 &&
           kind("PKP2NX/install/Other.install.ini") == 1 &&
           kind("PKP2NX/games") == 2 && kind("PKP2NX/install") == 2 && kind("outside/keep.txt") == 1;
}

// ---- progress helper

typedef struct { uint32_t last; int steps_ok; } Prog;
static void on_progress(void *ctx, uint32_t removed) {
    Prog *p = ctx;
    if (removed == p->last + 1) ++p->steps_ok;
    p->last = removed;
}

static int run_plan(const char *folder, const char *title, const O2nRemovePlan *pl, Prog *pr,
                    char *err, size_t errsz) {
    return o2n_remove_run(&(O2nRemoveGame){root, folder, title}, pl, pr ? on_progress : NULL, pr, err, errsz);
}

// ---- tests

static void test_titles(void) {
    CHECK(!strcmp(o2n_remove_title(O2N_RM_ROMFS), "Game data"));
    CHECK(!strcmp(o2n_remove_title(O2N_RM_CODE), "Game code"));
    CHECK(!strcmp(o2n_remove_title(O2N_RM_PACK), "Shader pack"));
    CHECK(!strcmp(o2n_remove_title(O2N_RM_FIX), "Shader fix pack"));
    CHECK(!strcmp(o2n_remove_title(O2N_RM_MOVIES), "Movie pack"));
    CHECK(!strcmp(o2n_remove_title(O2N_RM_LOGS), "Logs"));
    CHECK(!strcmp(o2n_remove_title(O2N_RM_SETTINGS), "Settings"));
    CHECK(!strcmp(o2n_remove_title(O2N_RM_TITLE), "Title (NSP)"));
    CHECK(!strcmp(o2n_remove_title(O2N_RM_GAME), "Uninstall game"));
    CHECK(o2n_remove_title(O2N_RM_GAME + 5) != NULL);  // unknown part: some string, never NULL
    CHECK(O2N_RM_GAME == O2N_RM_PARTS && O2N_RM_PARTS == 8);
}

static void test_title_file_name(void) {
    char o[64];
    o2n_title_file_name("Plain Name", "fold", o, sizeof o);
    CHECK(!strcmp(o, "Plain Name"));
    o2n_title_file_name("Mix 09_a.b-c(d)", "fold", o, sizeof o);
    CHECK(!strcmp(o, "Mix 09_a.b-c(d)"));
    o2n_title_file_name("A:B/C\\D*E?F\"G<H>I|J", "fold", o, sizeof o);  // forbidden characters go
    CHECK(!strcmp(o, "ABCDEFGHIJ"));
    o2n_title_file_name("Pok\xc3\xa9mon X", "fold", o, sizeof o);  // non-ASCII bytes go
    CHECK(!strcmp(o, "Pokmon X"));
    o2n_title_file_name("  padded  ", "fold", o, sizeof o);
    CHECK(!strcmp(o, "padded"));
    o2n_title_file_name("\xc3\xa9 a \xc3\xa9", "fold", o, sizeof o);  // trimmed after the cleaning
    CHECK(!strcmp(o, "a"));
    o2n_title_file_name("", "fold", o, sizeof o);
    CHECK(!strcmp(o, "fold"));
    o2n_title_file_name("   ", "fold", o, sizeof o);
    CHECK(!strcmp(o, "fold"));
    o2n_title_file_name("\xe2\x84\xa2\xe2\x84\xa2", "fold", o, sizeof o);  // nothing left
    CHECK(!strcmp(o, "fold"));
    o2n_title_file_name("a\tb", "fold", o, sizeof o);  // a tab is not a space
    CHECK(!strcmp(o, "ab"));
    o2n_title_file_name(NULL, "fold", o, sizeof o);  // black box: NULL name, the folder
    CHECK(!strcmp(o, "fold"));
    // sizes: cut to size-1 and NUL-terminated
    o2n_title_file_name("abcdefgh", "fold", o, 6);
    CHECK(!strcmp(o, "abcde"));
    o2n_title_file_name("abcde", "fold", o, 6);  // exact fit
    CHECK(!strcmp(o, "abcde"));
    o2n_title_file_name("abcdefgh", "fold", o, 1);
    CHECK(o[0] == 0);
    o2n_title_file_name("", "foldername", o, 5);  // the folder is cut too
    CHECK(!strcmp(o, "fold"));
    char guard[4] = {'z', 'z', 'z', 'z'};
    o2n_title_file_name("abc", "fold", guard, 0);  // size 0: nothing written
    CHECK(guard[0] == 'z' && guard[3] == 'z');
}

static void test_folder_ok(void) {
    CHECK(o2n_remove_folder_ok("a"));
    CHECK(o2n_remove_folder_ok("Game_1.2-b"));
    CHECK(o2n_remove_folder_ok("...") && o2n_remove_folder_ok(".hidden") && o2n_remove_folder_ok("a.."));
    CHECK(!o2n_remove_folder_ok(""));
    CHECK(!o2n_remove_folder_ok("."));
    CHECK(!o2n_remove_folder_ok(".."));
    CHECK(!o2n_remove_folder_ok("a b"));
    CHECK(!o2n_remove_folder_ok("a/b"));
    CHECK(!o2n_remove_folder_ok("a\\b"));
    CHECK(!o2n_remove_folder_ok("a\n"));
    CHECK(!o2n_remove_folder_ok("\xc3\xa9"));
    char n[80];
    memset(n, 'a', 64);
    n[64] = 0;
    CHECK(o2n_remove_folder_ok(n));  // 64 is the longest
    n[64] = 'a';
    n[65] = 0;
    CHECK(!o2n_remove_folder_ok(n));
}

static int allowed(const char *folder, const char *title, const char *rel) {
    char p[700];
    snprintf(p, sizeof p, "%s/%s", root, rel);
    return o2n_remove_allowed(&(O2nRemoveGame){root, folder, title}, p);
}

static void test_allowed(void) {
    CHECK(allowed("g", "T", "games/g"));  // the game's own folder
    CHECK(allowed("g", "T", "games/g/a"));
    CHECK(allowed("g", "T", "games/g/a/b/c.bin"));
    CHECK(allowed("g", "T", "games/g/.hidden"));
    CHECK(!allowed("g", "T", "games/g/"));  // black box: a trailing slash is an empty part
    CHECK(!allowed("g", "T", "games/g//a"));
    CHECK(!allowed("g", "T", "games/g/./a"));
    CHECK(!allowed("g", "T", "games/g/../h"));
    CHECK(!allowed("g", "T", "games/g/a/.."));
    CHECK(!allowed("g", "T", "games/g/a/"));
    CHECK(!allowed("g", "T", "games/gg"));  // a longer folder name is another game
    CHECK(!allowed("g", "T", "games/gg/a"));
    CHECK(!allowed("g", "T", "games/h"));
    CHECK(!allowed("g", "T", "games/h/a"));
    CHECK(!allowed("g", "T", "games"));
    CHECK(!allowed("g", "T", "install"));
    CHECK(!allowed("g", "T", "card-id"));
    CHECK(!allowed("g", "T", "PKP2NX.nro"));
    CHECK(!allowed("g", "T", "logs/x"));
    CHECK(!allowed("g", "T", ""));
    CHECK(allowed("g", "T", "install/T.nsp"));
    CHECK(allowed("g", "T", "install/T.nsp.part"));
    CHECK(allowed("g", "T U", "install/T U.nsp"));
    CHECK(allowed("g", "A(b)_1.2-c", "install/A(b)_1.2-c.nsp"));
    CHECK(allowed("g", "T", "install/T.install.ini"));
    CHECK(allowed("g", "T", "install/T.install.ini.part"));
    CHECK(!allowed("g", "T", "install/T.ini"));
    CHECK(!allowed("g", "T", "install/U.install.ini"));
    CHECK(!allowed("g", "T", "install/T.nsp.x"));
    CHECK(!allowed("g", "T", "install/T.nspx"));
    CHECK(!allowed("g", "T", "install/T.NSP"));
    CHECK(!allowed("g", "T", "install/U.nsp"));
    CHECK(!allowed("g", "T", "install/T/x.nsp"));
    CHECK(!allowed("g", "T", "install/T.nsp/x"));
    CHECK(!allowed("g", NULL, "install/T.nsp"));  // no title known: no title file
    CHECK(!allowed("g", "", "install/.nsp"));
    CHECK(!allowed("g", "..", "install/...nsp"));
    CHECK(!allowed("g", ".", "install/..nsp"));
    CHECK(!allowed("g", "a/b", "install/a/b.nsp"));
    CHECK(!allowed("g", "T@", "install/T@.nsp"));
    CHECK(!allowed("..", "T", "games/../x"));
    CHECK(!allowed(".", "T", "games/./x"));
    CHECK(!allowed("", "T", "games//x"));
    CHECK(!allowed("a b", "T", "games/a b"));
    CHECK(!allowed("g/h", "T", "games/g/h"));
    // a different root, or the path in another place
    char p[700];
    snprintf(p, sizeof p, "%s/games/g/a", base);
    CHECK(!o2n_remove_allowed(&(O2nRemoveGame){root, "g", "T"}, p));
    snprintf(p, sizeof p, "%s/games/g/a", root);
    CHECK(o2n_remove_allowed(&(O2nRemoveGame){root, "g", "T"}, p));
    CHECK(!o2n_remove_allowed(&(O2nRemoveGame){"/elsewhere", "g", "T"}, p));
}

static void test_plan_parts(void) {
    full_card();
    CHECK(plan_is("g", "T", R,
        "0:0:/games/g/updates/u2/romfs.o2n-expect\n0:1:/games/g/aoc\n"
        "0:1:/games/g/base.off1/romfs\n0:1:/games/g/base/romfs\n"
        "0:1:/games/g/updates/u1/romfs\n0:1:/games/g/updates/u2/romfs.o2n-pack\n"));
    CHECK(plan_is("g", "T", C,
        "1:1:/games/g/base.off1/exefs\n1:1:/games/g/base/exefs\n"
        "1:1:/games/g/modules\n1:1:/games/g/updates/u1/exefs\n"));
    CHECK(plan_is("g", "T", P,
        "2:0:/games/g/shaders-warm.txt\n2:0:/games/g/shaders.1.pack\n2:0:/games/g/shaders.fix.pack\n"
        "2:0:/games/g/shaders.gsfold\n2:0:/games/g/shaders.pack\n2:0:/games/g/shaders.pack.part\n"
        "2:0:/games/g/shaders.sbuf\n"));
    CHECK(plan_is("g", "T", F, "3:0:/games/g/shaders.fix.pack\n"));
    CHECK(plan_is("g", "T", M, "4:0:/games/g/movies.pack\n"));
    CHECK(plan_is("g", "T", L, "5:0:/games/g/drawdump.txt\n5:1:/games/g/logs\n"));
    CHECK(plan_is("g", "T", S, "6:0:/games/g/settings.ini\n"));
    CHECK(plan_is("g", "T", T, "7:0:/install/T.install.ini\n7:0:/install/T.nsp\n7:0:/install/T.nsp.part\n"));
    CHECK(plan_is("g", "T", ALL, "8:0:/install/T.install.ini\n8:0:/install/T.nsp\n8:0:/install/T.nsp.part\n8:1:/games/g\n"));
    CHECK(plan_is("g", "T", 0, ""));
    // the order of parts goes by part, whatever order the bits are given in
    CHECK(plan_is("g", "T", S | M | F,
        "3:0:/games/g/shaders.fix.pack\n4:0:/games/g/movies.pack\n6:0:/games/g/settings.ini\n"));
    // a file two parts name is planned once (the fix pack is in the shader pack too)
    CHECK(plan_is("g", "T", P | F,
        "2:0:/games/g/shaders-warm.txt\n2:0:/games/g/shaders.1.pack\n2:0:/games/g/shaders.fix.pack\n"
        "2:0:/games/g/shaders.gsfold\n2:0:/games/g/shaders.pack\n2:0:/games/g/shaders.pack.part\n"
        "2:0:/games/g/shaders.sbuf\n"));
    // the title's name unknown, or not a usable file name: no title targets, no error
    CHECK(plan_is("g", NULL, T, ""));
    CHECK(plan_is("g", "", T, ""));
    CHECK(plan_is("g", "T/U", T, ""));
    CHECK(plan_is("g", "..", T, ""));
    CHECK(plan_is("g", NULL, ALL, "8:1:/games/g\n"));
    // only what exists
    CHECK(plan_is("nogame", "T", R | C | P | F | M | L | S, ""));
    CHECK(plan_is("h", "T", R | C | P | F | M | L | S, "0:1:/games/h/base/romfs\n6:0:/games/h/settings.ini\n"));
    CHECK(plan_is("h", "Missing", T | ALL, "8:1:/games/h\n"));
}

static void test_plan_versions(void) {
    fresh();
    put("PKP2NX/games/g/base/romfs/a", "x");
    put("PKP2NX/games/g/base.off/romfs/a", "x");
    put("PKP2NX/games/g/base.off7/exefs/a", "x");
    put("PKP2NX/games/g/base.x/romfs/a", "x");       // not a version folder
    put("PKP2NX/games/g/basement/romfs/a", "x");     // not a version folder
    put("PKP2NX/games/g/other/romfs/a", "x");        // not a version folder
    put("PKP2NX/games/g/updates/u1/romfs/a", "x");
    put("PKP2NX/games/g/updates/u1/other/a", "x");
    put("PKP2NX/games/g/updates/u2/exefs/a", "x");
    put("PKP2NX/games/g/updates/stray.txt", "x");
    put("PKP2NX/games/g/updates/u3/exefs.o2n-pack/a", "x");
    CHECK(plan_is("g", "T", R,
        "0:1:/games/g/base.off/romfs\n0:1:/games/g/base/romfs\n0:1:/games/g/updates/u1/romfs\n"));
    CHECK(plan_is("g", "T", C, "1:1:/games/g/base.off7/exefs\n1:1:/games/g/updates/u2/exefs\n"));
    // the part files' ".part" twin is covered for the packed files
    fresh();
    put("PKP2NX/games/g/settings.ini.part", "x");
    put("PKP2NX/games/g/settings.ini.new", "x");
    put("PKP2NX/games/g/movies.pack.part", "x");
    put("PKP2NX/games/g/shaders.pack.part", "x");
    CHECK(plan_is("g", "T", S, "6:0:/games/g/settings.ini.new\n6:0:/games/g/settings.ini.part\n"));
    CHECK(plan_is("g", "T", M, "4:0:/games/g/movies.pack.part\n"));
    CHECK(plan_is("g", "T", P, "2:0:/games/g/shaders.pack.part\n"));
}

static void test_plan_errors(void) {
    full_card();
    O2nRemovePlan pl;
    char err[200];
    memset(err, 0, sizeof err);
    CHECK(o2n_remove_plan(&(O2nRemoveGame){root, "..", "T"}, ALL, &pl, err, sizeof err) == -1);
    CHECK(err[0] != 0);
    memset(err, 0, sizeof err);
    CHECK(o2n_remove_plan(&(O2nRemoveGame){root, "a b", "T"}, ALL, &pl, err, sizeof err) == -1);
    CHECK(strstr(err, "a b") != NULL);  // black box: the message names the folder
    CHECK(o2n_remove_plan(&(O2nRemoveGame){root, "", "T"}, ALL, &pl, err, sizeof err) == -1);
    CHECK(o2n_remove_plan(&(O2nRemoveGame){root, "x/y", "T"}, ALL, &pl, err, sizeof err) == -1);
    // a small message buffer: cut and terminated
    char small[6];
    memset(small, 'z', sizeof small);
    CHECK(o2n_remove_plan(&(O2nRemoveGame){root, "..", "T"}, ALL, &pl, small, 5) == -1);
    CHECK(memchr(small, 0, 5) != NULL && small[5] == 'z');
    // no card at all: nothing to do, not an error
    CHECK(o2n_remove_plan(&(O2nRemoveGame){"/nonexistent-o2n-test-root", "g", "T"}, ALL, &pl, err, sizeof err) == 0);
    CHECK(pl.count == 0);
    // too many targets: 100 version folders, each with romfs, a packed romfs and exefs
    fresh();
    for (int i = 1; i <= 100; ++i) {
        char p[200];
        snprintf(p, sizeof p, "PKP2NX/games/big/updates/u%d/romfs/f", i);
        put(p, "x");
        snprintf(p, sizeof p, "PKP2NX/games/big/updates/u%d/romfs.o2n-pack/f", i);
        put(p, "x");
        snprintf(p, sizeof p, "PKP2NX/games/big/updates/u%d/exefs/f", i);
        put(p, "x");
    }
    memset(err, 0, sizeof err);
    CHECK(o2n_remove_plan(&(O2nRemoveGame){root, "big", "T"}, R | C, &pl, err, sizeof err) == -1);
    CHECK(err[0] != 0);
    // the whole game is one folder: always fits
    CHECK(o2n_remove_plan(&(O2nRemoveGame){root, "big", "T"}, ALL, &pl, err, sizeof err) == 0 && pl.count == 1);
    // a plan within the limit is whole
    CHECK(o2n_remove_plan(&(O2nRemoveGame){root, "big", "T"}, C, &pl, err, sizeof err) == 0 && pl.count > 0 &&
          pl.count <= O2N_RM_TARGET_MAX);
}

static void test_run_parts(void) {
    full_card();
    O2nRemovePlan pl;
    char err[300];
    Prog pr = {0, 0};
    // Game data: romfs of every version; folders left empty go, the others stay
    CHECK(do_plan("g", "T", R, &pl) == 0 && pl.count == 6);
    CHECK(run_plan("g", "T", &pl, &pr, err, sizeof err) == 0);
    CHECK(pr.last >= 4 && (uint32_t)pr.steps_ok == pr.last);  // 1, 2, 3 ... without gaps
    CHECK(kind("PKP2NX/games/g/base/romfs") == 0);
    CHECK(kind("PKP2NX/games/g/base/exefs/main") == 1);      // base still holds code
    CHECK(kind("PKP2NX/games/g/base.off1/romfs") == 0);
    CHECK(kind("PKP2NX/games/g/base.off1/exefs/m") == 1);
    CHECK(kind("PKP2NX/games/g/updates/u1/romfs") == 0);
    CHECK(kind("PKP2NX/games/g/updates/u1/exefs/m") == 1);
    CHECK(kind("PKP2NX/games/g/updates/u2") == 0);           // left empty: gone
    CHECK(kind("PKP2NX/games/g/aoc") == 0);                  // the add-ons
    CHECK(kind("PKP2NX/games/g/updates") == 2);              // u1 still there
    CHECK(kind("PKP2NX/games/g/settings.ini") == 1 && kind("PKP2NX/games/g/modules/m.nro") == 1);
    CHECK(untouched_bystanders());
    // Game code: the rest; now the version folders and updates/ are empty and go
    CHECK(do_plan("g", "T", C, &pl) == 0 && pl.count == 4);
    CHECK(run_plan("g", "T", &pl, NULL, err, sizeof err) == 0);  // no progress function is fine
    CHECK(kind("PKP2NX/games/g/base") == 0 && kind("PKP2NX/games/g/base.off1") == 0);
    CHECK(kind("PKP2NX/games/g/updates") == 0 && kind("PKP2NX/games/g/modules") == 0);
    CHECK(kind("PKP2NX/games/g/game.ini") == 1 && kind("PKP2NX/games/g/shaders.pack") == 1);
    CHECK(untouched_bystanders());
    // the other parts
    CHECK(do_plan("g", "T", P | M | L | S | T, &pl) == 0 && pl.count > 0);
    CHECK(run_plan("g", "T", &pl, &pr, err, sizeof err) == 0);
    CHECK(kind("PKP2NX/games/g/shaders.pack") == 0 && kind("PKP2NX/games/g/shaders.sbuf") == 0);
    CHECK(kind("PKP2NX/games/g/shaders.fix.pack") == 0 && kind("PKP2NX/games/g/shaders-warm.txt") == 0);
    CHECK(kind("PKP2NX/games/g/movies.pack") == 0 && kind("PKP2NX/games/g/logs") == 0);
    CHECK(kind("PKP2NX/games/g/drawdump.txt") == 0 && kind("PKP2NX/games/g/settings.ini") == 0);
    CHECK(kind("PKP2NX/install/T.nsp") == 0 && kind("PKP2NX/install/T.nsp.part") == 0);
    CHECK(kind("PKP2NX/games/g/game.ini") == 1);  // the folder and game.ini stay
    CHECK(untouched_bystanders());
}

static void test_run_game(void) {
    full_card();
    O2nRemovePlan pl;
    char err[300];
    unsigned expect = 0;
    char p[700];
    snprintf(p, sizeof p, "%s/PKP2NX/games/g", base);
    expect += count_entries(p);
    snprintf(p, sizeof p, "%s/PKP2NX/install/T.nsp", base);
    expect += count_entries(p);
    snprintf(p, sizeof p, "%s/PKP2NX/install/T.nsp.part", base);
    expect += count_entries(p);
    snprintf(p, sizeof p, "%s/PKP2NX/install/T.install.ini", base);
    expect += count_entries(p);
    CHECK(do_plan("g", "T", ALL, &pl) == 0 && pl.count == 4);
    Prog pr = {0, 0};
    CHECK(run_plan("g", "T", &pl, &pr, err, sizeof err) == 0);
    CHECK(kind("PKP2NX/games/g") == 0);
    CHECK(kind("PKP2NX/install/T.nsp") == 0 && kind("PKP2NX/install/T.nsp.part") == 0);
    CHECK(pr.last == expect);  // black box: one step per file and folder removed
    CHECK((uint32_t)pr.steps_ok == pr.last);
    CHECK(untouched_bystanders());
    // run again: everything already gone counts as done
    pr = (Prog){0, 0};
    CHECK(run_plan("g", "T", &pl, &pr, err, sizeof err) == 0);
    CHECK(pr.last == 0);
    CHECK(untouched_bystanders());
    // an empty plan does nothing
    O2nRemovePlan none;
    memset(&none, 0, sizeof none);
    CHECK(run_plan("g", "T", &none, NULL, err, sizeof err) == 0);
    CHECK(untouched_bystanders());
}

static void test_run_links(void) {
    full_card();
    O2nRemovePlan pl;
    char err[300];
    // links inside what goes are deleted, never followed
    put("outside/deep/keep2.txt", "keep");
    link_to("outside/keep.txt", "PKP2NX/games/g/logs/to-file");
    link_to("outside/deep", "PKP2NX/games/g/logs/to-dir");
    link_to("outside/missing", "PKP2NX/games/g/logs/dangling");
    link_to("outside", "PKP2NX/games/g/base/romfs/up");
    CHECK(do_plan("g", "T", L | R, &pl) == 0);
    CHECK(run_plan("g", "T", &pl, NULL, err, sizeof err) == 0);
    CHECK(kind("PKP2NX/games/g/logs") == 0);
    CHECK(kind("PKP2NX/games/g/base/romfs") == 0);
    CHECK(kind("outside/keep.txt") == 1 && kind("outside/deep/keep2.txt") == 1);
    CHECK(untouched_bystanders());
    // a link that is itself a target goes alone
    full_card();
    put("outside/deep/keep2.txt", "keep");
    char p[700];
    snprintf(p, sizeof p, "%s/PKP2NX/games/g/logs", base);
    wipe(p);
    link_to("outside/deep", "PKP2NX/games/g/logs");
    CHECK(do_plan("g", "T", L, &pl) == 0 && pl.count >= 1);
    CHECK(run_plan("g", "T", &pl, NULL, err, sizeof err) == 0);
    CHECK(kind("PKP2NX/games/g/logs") == 0);
    CHECK(kind("outside/deep/keep2.txt") == 1);
    // the whole game with a link inside it
    full_card();
    put("outside/deep/keep2.txt", "keep");
    link_to("outside/deep", "PKP2NX/games/g/linkdir");
    link_to("outside/keep.txt", "PKP2NX/games/g/linkfile");
    CHECK(do_plan("g", "T", ALL, &pl) == 0);
    CHECK(run_plan("g", "T", &pl, NULL, err, sizeof err) == 0);
    CHECK(kind("PKP2NX/games/g") == 0);
    CHECK(kind("outside/deep/keep2.txt") == 1 && kind("outside/keep.txt") == 1);
    CHECK(untouched_bystanders());
}

static void test_run_guard(void) {
    full_card();
    O2nRemovePlan pl;
    char err[300];
    char want[800];
    memset(&pl, 0, sizeof pl);
    pl.count = 1;
    pl.t[0].part = O2N_RM_SETTINGS;
    // a file of another game
    snprintf(pl.t[0].path, sizeof pl.t[0].path, "%s/games/h/settings.ini", root);
    snprintf(want, sizeof want, "%s: ", pl.t[0].path);
    err[0] = 0;
    CHECK(run_plan("g", "T", &pl, NULL, err, sizeof err) == -1);
    CHECK(strncmp(err, want, strlen(want)) == 0 && strlen(err) > strlen(want));  // "<path>: <reason>"
    CHECK(kind("PKP2NX/games/h/settings.ini") == 1);
    // dot-dot out of the game
    snprintf(pl.t[0].path, sizeof pl.t[0].path, "%s/games/g/../h/settings.ini", root);
    CHECK(run_plan("g", "T", &pl, NULL, err, sizeof err) == -1);
    CHECK(kind("PKP2NX/games/h/settings.ini") == 1);
    // a folder whose name starts like the game's
    put("PKP2NX/games/gg/x", "x");
    snprintf(pl.t[0].path, sizeof pl.t[0].path, "%s/games/gg/x", root);
    CHECK(run_plan("g", "T", &pl, NULL, err, sizeof err) == -1);
    CHECK(kind("PKP2NX/games/gg/x") == 1);
    // the games folder, the install folder, the settings app, the card id, shared logs, outside
    const char *never[] = {"games", "install", "PKP2NX.nro", "card-id", "logs/shared.log", "logs",
                           "install/Other.nsp", ""};
    for (size_t i = 0; i < sizeof never / sizeof *never; ++i) {
        snprintf(pl.t[0].path, sizeof pl.t[0].path, "%s%s%s", root, *never[i] ? "/" : "", never[i]);
        pl.t[0].dir = (i < 2 || !strcmp(never[i], "logs") || !*never[i]);
        CHECK(run_plan("g", "T", &pl, NULL, err, sizeof err) == -1);
    }
    snprintf(pl.t[0].path, sizeof pl.t[0].path, "%s/outside/keep.txt", base);
    CHECK(run_plan("g", "T", &pl, NULL, err, sizeof err) == -1);
    CHECK(untouched_bystanders());
    // the title file of the title given, not of another one
    snprintf(pl.t[0].path, sizeof pl.t[0].path, "%s/install/Other.nsp", root);
    CHECK(run_plan("g", "T", &pl, NULL, err, sizeof err) == -1);
    CHECK(run_plan("g", NULL, &pl, NULL, err, sizeof err) == -1);
    CHECK(kind("PKP2NX/install/Other.nsp") == 1);
    CHECK(kind("PKP2NX/games/g/settings.ini") == 1);
    // and the allowed ones do go
    snprintf(pl.t[0].path, sizeof pl.t[0].path, "%s/install/T.nsp", root);
    CHECK(run_plan("g", "T", &pl, NULL, err, sizeof err) == 0);
    CHECK(kind("PKP2NX/install/T.nsp") == 0);
    // a bad entry stops the run there; the bad file stays
    memset(&pl, 0, sizeof pl);
    pl.count = 2;
    snprintf(pl.t[0].path, sizeof pl.t[0].path, "%s/games/g/settings.ini", root);
    snprintf(pl.t[1].path, sizeof pl.t[1].path, "%s/games/h/settings.ini", root);
    CHECK(run_plan("g", "T", &pl, NULL, err, sizeof err) == -1);
    CHECK(kind("PKP2NX/games/h/settings.ini") == 1);
    CHECK(untouched_bystanders() == 1);
}

static void test_run_stop_and_resume(void) {
    if (geteuid() == 0) {
        fprintf(stderr, "skipping the read-only checks: running as root\n");
        return;
    }
    full_card();
    O2nRemovePlan pl;
    char err[300];
    put("PKP2NX/games/g/logs/sub/f2", "x");
    put("PKP2NX/games/g/logs/sub/f3", "x");
    CHECK(do_plan("g", "T", P | L | S, &pl) == 0);
    mode("PKP2NX/games/g/logs/sub", 0555);  // its files cannot be deleted
    Prog pr = {0, 0};
    err[0] = 0;
    CHECK(run_plan("g", "T", &pl, &pr, err, sizeof err) == -1);
    char want[800];
    snprintf(want, sizeof want, "%s/games/g/logs/sub/f", root);
    CHECK(strncmp(err, want, strlen(want)) == 0);  // "<path of the file that stayed>: <reason>"
    CHECK(strstr(err, ": ") != NULL && strstr(err, ": ")[2] != 0);
    CHECK(kind("PKP2NX/games/g/logs/sub/f2") == 1);
    CHECK(kind("PKP2NX/games/g/shaders.pack") == 0);       // earlier targets are done
    CHECK(kind("PKP2NX/games/g/settings.ini") == 1);       // later ones are not started
    CHECK(untouched_bystanders());
    // the same plan again while still stuck: same error, nothing else lost
    CHECK(run_plan("g", "T", &pl, NULL, err, sizeof err) == -1);
    CHECK(kind("PKP2NX/games/g/settings.ini") == 1);
    // fixed: it goes on from there and finishes
    mode("PKP2NX/games/g/logs/sub", 0755);
    pr = (Prog){0, 0};
    CHECK(run_plan("g", "T", &pl, &pr, err, sizeof err) == 0);
    CHECK(kind("PKP2NX/games/g/logs") == 0 && kind("PKP2NX/games/g/settings.ini") == 0);
    CHECK(kind("PKP2NX/games/g/game.ini") == 1);
    CHECK(untouched_bystanders());
    // a read-only file in a writable folder goes (as on FAT: the folder decides)
    full_card();
    mode("PKP2NX/games/g/settings.ini", 0444);
    CHECK(do_plan("g", "T", S, &pl) == 0);
    CHECK(run_plan("g", "T", &pl, NULL, err, sizeof err) == 0);
    CHECK(kind("PKP2NX/games/g/settings.ini") == 0);
    // a message buffer too small: cut, terminated, still -1
    full_card();
    put("PKP2NX/games/g/logs/sub/f2", "x");
    CHECK(do_plan("g", "T", L, &pl) == 0);
    mode("PKP2NX/games/g/logs/sub", 0555);
    char small[8];
    memset(small, 'z', sizeof small);
    CHECK(run_plan("g", "T", &pl, NULL, small, 7) == -1);
    CHECK(memchr(small, 0, 7) != NULL && small[7] == 'z');
    mode("PKP2NX/games/g/logs/sub", 0755);
}

static void test_progress_context(void) {
    full_card();
    O2nRemovePlan pl;
    char err[100];
    Prog pr = {0, 0};  // handed back as `ctx` by the run
    CHECK(do_plan("g", "T", S | M, &pl) == 0 && pl.count == 2);
    CHECK(run_plan("g", "T", &pl, &pr, err, sizeof err) == 0);
    CHECK(pr.last == 2 && pr.steps_ok == 2);  // two files: two calls, counts 1 and 2
}

int main(void) {
    const char *tmp = getenv("TMPDIR");
    snprintf(base, sizeof base, "%s/o2n_rm_test_XXXXXX", tmp && *tmp ? tmp : "/tmp");
    if (!mkdtemp(base)) { perror("mkdtemp"); return 2; }
    snprintf(root, sizeof root, "%s/PKP2NX", base);
    fresh();

    test_titles();
    test_title_file_name();
    test_folder_ok();
    test_allowed();
    test_plan_parts();
    test_plan_versions();
    test_plan_errors();
    test_run_parts();
    test_run_game();
    test_run_links();
    test_run_guard();
    test_run_stop_and_resume();
    test_progress_context();

    wipe(base);
    if (failures) {
        fprintf(stderr, "REMOVE_FAIL %d\n", failures);
        return 1;
    }
    puts("REMOVE_PASS");
    return 0;
}
