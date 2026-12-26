// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// Remove: working out and doing the deletion of a game's parts on the SD
// card. See include/o2n/remove.h for the rules; scripts/sdftp.py rm-game
// follows the same table of parts.
#include "o2n/remove.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "o2n/nvn_pack.h"
#include "o2n/romfs.h"
#include "o2n/romfs_expect.h"
#include "o2n/util.h"

/* A list the shader build can write next to the pack. The runtime does not
   read it, as Pokopia has no shader for it; it is known here so that removing
   a game removes the file too. */
#define GSFOLD_FILE "shaders.gsfold"

#define FOLDER_MAX 64
#define PART_SUFFIX ".part"
static const char *const kTitleFiles[] = {".nsp", O2N_RECEIPT_SUFFIX};

// ---------------------------------------------------------------- names

static const char *const kPartTitles[] = {
    [O2N_RM_ROMFS] = "Game Data",    [O2N_RM_CODE] = "Game Code",
    [O2N_RM_PACK] = "Shader Pack",   [O2N_RM_FIX] = "Shader Fix Pack",
    [O2N_RM_MOVIES] = "Movie Pack",  [O2N_RM_LOGS] = "Logs",
    [O2N_RM_SETTINGS] = "Settings",  [O2N_RM_TITLE] = "Title (NSP)",
    [O2N_RM_GAME] = "Uninstall Game",
};

const char *o2n_remove_title(unsigned part) {
    return part < sizeof kPartTitles / sizeof kPartTitles[0] ? kPartTitles[part] : "";
}

static bool is_alnum(char c) {
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

static bool title_char(char c) {
    return is_alnum(c) || c == ' ' || c == '.' || c == '_' || c == '(' || c == ')' || c == '-';
}

static bool folder_char(char c) {
    return is_alnum(c) || c == '.' || c == '_' || c == '-';
}

static void copy_cut(char *out, size_t size, const char *s, size_t n) {
    if (n > size - 1) n = size - 1;
    memcpy(out, s, n);
    out[n] = 0;
}

void o2n_title_file_name(const char *name, const char *folder, char *out, size_t size) {
    if (size == 0) return;
    // The letters that stay run from the first one that is not a space to
    // the last one that is not a space; characters in between that are not
    // allowed are dropped.
    size_t kept = 0, end = 0;
    bool started = false;
    char *w = out;
    size_t room = size - 1;
    for (const char *p = name; p && *p; ++p) {
        if (!title_char(*p)) continue;
        if (!started && *p == ' ') continue;
        started = true;
        ++kept;
        if (*p != ' ') end = kept;
        if (kept <= room) *w++ = *p;
    }
    if (end > 0) {
        out[end < room ? end : room] = 0;
        return;
    }
    const char *f = folder ? folder : "";
    copy_cut(out, size, f, strlen(f));
}

bool o2n_remove_folder_ok(const char *folder) {
    if (!folder) return false;
    size_t n = strlen(folder);
    if (n == 0 || n > FOLDER_MAX) return false;
    for (size_t i = 0; i < n; ++i)
        if (!folder_char(folder[i])) return false;
    return strcmp(folder, ".") != 0 && strcmp(folder, "..") != 0;
}

// A title name that can be a file name under install/.
static bool title_usable(const char *title) {
    if (!title || !*title) return false;
    for (const char *p = title; *p; ++p)
        if (!title_char(*p)) return false;
    return strcmp(title, ".") != 0 && strcmp(title, "..") != 0;
}

// ---------------------------------------------------------------- guard

// "a/b/c" with no empty, "." or ".." part.
static bool clean_parts(const char *rel) {
    while (true) {
        size_t n = strcspn(rel, "/");
        if (n == 0 || (n == 1 && rel[0] == '.') || (n == 2 && rel[0] == '.' && rel[1] == '.'))
            return false;
        if (rel[n] == 0) return true;
        rel += n + 1;
    }
}

// A path that is built up piece by piece and cut back to a length it had. A
// piece that does not fit leaves it as it was.
typedef struct {
    char text[O2N_PATH_MAX];
    size_t length;
} Path;

static bool path_add(Path *p, const char *piece) {
    const size_t more = strlen(piece);
    if (more >= sizeof p->text - p->length) return false;
    memcpy(p->text + p->length, piece, more + 1);
    p->length += more;
    return true;
}

static void path_cut(Path *p, size_t length) {
    p->text[length] = 0;
    p->length = length;
}

static bool path_enter(Path *p, const char *name) {
    const size_t before = p->length;
    if (path_add(p, "/") && path_add(p, name)) return true;
    path_cut(p, before);
    return false;
}

static bool path_start(Path *p, const char *text) {
    path_cut(p, 0);
    return path_add(p, text);
}

// <root>/games/<folder>
static bool game_folder(const O2nRemoveGame *game, Path *p) {
    return o2n_remove_folder_ok(game->folder) && path_start(p, game->root) &&
           path_add(p, "/games/") && path_add(p, game->folder);
}

// <root>/install/<title><ending>, one of kTitleFiles
static bool title_file(const O2nRemoveGame *game, const char *ending, Path *p) {
    return title_usable(game->title) && path_start(p, game->root) && path_add(p, "/install/") &&
           path_add(p, game->title) && path_add(p, ending);
}

bool o2n_remove_allowed(const O2nRemoveGame *game, const char *path) {
    if (!game->root || !path) return false;
    Path own;
    if (game_folder(game, &own) && !strncmp(path, own.text, own.length)) {
        const char *below = path + own.length;
        if (!*below) return true;
        if (*below == '/') return clean_parts(below + 1);
    }
    for (size_t i = 0; i < O2N_ARRAY_SIZE(kTitleFiles); ++i) {
        if (!title_file(game, kTitleFiles[i], &own) || strncmp(path, own.text, own.length)) continue;
        const char *ending = path + own.length;
        if (!*ending || !strcmp(ending, PART_SUFFIX)) return true;
    }
    return false;
}

// ---------------------------------------------------------------- version folders

static bool is_base_version(const char *name) {
    return strcmp(name, "base") == 0 || strncmp(name, "base.off", 8) == 0;
}

static bool not_dots(const char *name) {
    return strcmp(name, ".") != 0 && strcmp(name, "..") != 0;
}

typedef void (*VersionFn)(void *ctx, unsigned part, Path *version);

// Calls fn for what `at` holds whose name passes `want`.
static void each_named(Path *at, bool (*want)(const char *), VersionFn fn, void *ctx,
                       unsigned part) {
    DIR *open = opendir(at->text);
    if (!open) return;
    const size_t folder = at->length;
    for (const struct dirent *e; (e = readdir(open));) {
        if (!want(e->d_name) || !path_enter(at, e->d_name)) continue;
        fn(ctx, part, at);
        path_cut(at, folder);
    }
    closedir(open);
}

// Calls fn for the game's base folders, then for its update folders.
static void each_version(Path *game, VersionFn fn, void *ctx, unsigned part) {
    each_named(game, is_base_version, fn, ctx, part);
    const size_t folder = game->length;
    if (!path_enter(game, "updates")) return;
    each_named(game, not_dots, fn, ctx, part);
    path_cut(game, folder);
}

// ---------------------------------------------------------------- plan

// Adds `path` for `part` if it is on the card and not yet in the plan.
static void plan_add(O2nRemovePlan *plan, unsigned part, const Path *path) {
    struct stat info;
    if (plan->full || lstat(path->text, &info) != 0) return;
    for (const O2nRemoveTarget *t = plan->t; t < plan->t + plan->count; ++t)
        if (!strcmp(t->path, path->text)) return;
    if (plan->count == O2N_RM_TARGET_MAX) {
        plan->full = true;
        return;
    }
    O2nRemoveTarget *add = &plan->t[plan->count++];
    memcpy(add->path, path->text, path->length + 1);
    add->part = (uint8_t)part;
    add->dir = S_ISDIR(info.st_mode);
}

// `path`, and what an upload of it that was cut off left: `path`.part
static void plan_file(O2nRemovePlan *plan, unsigned part, Path *path) {
    const size_t whole = path->length;
    plan_add(plan, part, path);
    if (path_add(path, PART_SUFFIX)) plan_add(plan, part, path);
    path_cut(path, whole);
}

// The same two for a name in the folder `at`.
static void plan_file_in(O2nRemovePlan *plan, unsigned part, Path *at, const char *name) {
    const size_t folder = at->length;
    if (!path_enter(at, name)) return;
    plan_file(plan, part, at);
    path_cut(at, folder);
}

// Only the name itself, a folder or a file.
static void plan_name_in(O2nRemovePlan *plan, unsigned part, Path *at, const char *name) {
    const size_t folder = at->length;
    if (!path_enter(at, name)) return;
    plan_add(plan, part, at);
    path_cut(at, folder);
}

static void version_romfs(void *plan, unsigned part, Path *version) {
    plan_name_in(plan, part, version, "romfs");
    plan_name_in(plan, part, version, "romfs" O2N_ROMFS_PACK_SUFFIX);
    // Last: as long as it is there, a half removed RomFS is known to be one.
    plan_file_in(plan, part, version, "romfs" O2N_ROMFS_EXPECT_SUFFIX);
}

static void version_exefs(void *plan, unsigned part, Path *version) {
    plan_name_in(plan, part, version, "exefs");
}

static void plan_title(O2nRemovePlan *plan, unsigned part, const O2nRemoveGame *game) {
    Path title;
    for (size_t i = 0; i < O2N_ARRAY_SIZE(kTitleFiles); ++i)
        if (title_file(game, kTitleFiles[i], &title)) plan_file(plan, part, &title);
}

static void plan_pack_files(O2nRemovePlan *plan, unsigned part, Path *game) {
    plan_file_in(plan, part, game, O2N_PACK_NAME);
    for (unsigned k = 1; k < O2N_PACK_PARTS; ++k) {
        char name[48];
        snprintf(name, sizeof name, O2N_PACK_PART_FMT, k);
        plan_file_in(plan, part, game, name);
    }
    plan_file_in(plan, part, game, O2N_PACK_FIX_NAME);
    plan_file_in(plan, part, game, O2N_SBUF_NAME);
    plan_file_in(plan, part, game, GSFOLD_FILE);
    plan_file_in(plan, part, game, O2N_WARM_NAME);
}

static void plan_part(O2nRemovePlan *plan, unsigned part, const O2nRemoveGame *game, Path *folder) {
    switch (part) {
    case O2N_RM_ROMFS:
        each_version(folder, version_romfs, plan, part);
        plan_name_in(plan, part, folder, "aoc");
        break;
    case O2N_RM_CODE:
        each_version(folder, version_exefs, plan, part);
        plan_name_in(plan, part, folder, "modules");
        break;
    case O2N_RM_PACK:
        plan_pack_files(plan, part, folder);
        break;
    case O2N_RM_FIX:
        plan_file_in(plan, part, folder, O2N_PACK_FIX_NAME);
        break;
    case O2N_RM_MOVIES:
        plan_file_in(plan, part, folder, O2N_ROVL_NAME);
        break;
    case O2N_RM_LOGS:
        plan_name_in(plan, part, folder, "logs");
        plan_file_in(plan, part, folder, O2N_DRAWDUMP_NAME);
        break;
    case O2N_RM_SETTINGS:
        // First: alone, what a cut save left would pass for the settings (o2n/wholefile.h).
        plan_name_in(plan, part, folder, "settings.ini.new");
        plan_file_in(plan, part, folder, "settings.ini");
        break;
    case O2N_RM_TITLE:
        plan_title(plan, part, game);
        break;
    }
}

int o2n_remove_plan(const O2nRemoveGame *game, uint32_t parts, O2nRemovePlan *plan, char *err,
                    size_t errsz) {
    plan->count = 0;
    plan->full = false;
    const char *name = game->folder ? game->folder : "";
    if (!game->root || !o2n_remove_folder_ok(name))
        return o2n_refuse(err, errsz, "\"%s\" is not a game folder name", name);
    Path folder;
    if (!game_folder(game, &folder))
        return o2n_refuse(err, errsz, "the card path is too long");
    // All of the game is its title and its folder; the parts add nothing to that.
    const bool all = parts >> O2N_RM_GAME & 1;
    if (all) {
        plan_title(plan, O2N_RM_GAME, game);
        plan_add(plan, O2N_RM_GAME, &folder);
    }
    for (unsigned part = 0; part < O2N_RM_PARTS && !all; ++part)
        if (parts & O2N_RM_BIT(part)) plan_part(plan, part, game, &folder);
    if (!plan->full) return 0;
    return o2n_refuse(err, errsz, "more than %u things to remove", (unsigned)O2N_RM_TARGET_MAX);
}

// ---------------------------------------------------------------- run

// One run of o2n_remove_run.
typedef struct {
    const O2nRemoveGame *game;
    O2nRemoveProgress progress;
    void *ctx;
    uint32_t removed;  // files and folders so far
    Path at;  // what is being removed just now
    char *err;
    size_t errsz;
} Removal;

static int failed(Removal *r, const char *why) {
    return o2n_refuse(r->err, r->errsz, "%s: %s", r->at.text, why);
}

// After a call that failed: what is no longer there needs no removing.
static int gone_or_failed(Removal *r) {
    return errno == ENOENT ? 0 : failed(r, strerror(errno));
}

static int counted(Removal *r) {
    ++r->removed;
    if (r->progress) r->progress(r->ctx, r->removed);
    return 0;
}

static int remove_here(Removal *r);

// Removes all that one reading of the folder at r->at shows. How much that
// was, or -1.
static int empty_here(Removal *r, DIR *open) {
    const size_t folder = r->at.length;
    int found = 0;
    for (const struct dirent *e; (e = readdir(open));) {
        if (!not_dots(e->d_name)) continue;
        if (!path_enter(&r->at, e->d_name)) return failed(r, strerror(ENAMETOOLONG));
        if (remove_here(r) < 0) return -1;
        path_cut(&r->at, folder);
        ++found;
    }
    return found;
}

// A folder may not show everything while it changes: it is read again until it
// can be removed, as long as a reading still finds something.
static int remove_folder(Removal *r) {
    while (true) {
        DIR *open = opendir(r->at.text);
        if (!open) return gone_or_failed(r);
        const int found = empty_here(r, open);
        closedir(open);
        if (found < 0) return -1;
        if (rmdir(r->at.text) == 0) return counted(r);
        const bool not_empty = errno == ENOTEMPTY || errno == EEXIST;
        if (!found || !not_empty) return gone_or_failed(r);
    }
}

// Removes what is at r->at: a file or link alone, a folder with all below it.
// Links are never followed, and the guard is asked about every single path.
static int remove_here(Removal *r) {
    if (!o2n_remove_allowed(r->game, r->at.text)) return failed(r, "not a file of this game");
    struct stat info;
    if (lstat(r->at.text, &info) != 0) return gone_or_failed(r);
    if (S_ISDIR(info.st_mode)) return remove_folder(r);
    // One that went away by itself since then counts too.
    return unlink(r->at.text) == 0 || errno == ENOENT ? counted(r) : gone_or_failed(r);
}

// rmdir takes only empty folders, so what still holds something stays.
static void drop_if_empty(void *ctx, unsigned part, Path *path) {
    Removal *r = ctx;
    (void)part;
    if (o2n_remove_allowed(r->game, path->text) && rmdir(path->text) == 0) counted(r);
}

// Version folders and updates/ that the delete left empty.
static void drop_empty_versions(Removal *r) {
    Path folder;
    if (!game_folder(r->game, &folder)) return;
    each_version(&folder, drop_if_empty, r, 0);
    if (path_enter(&folder, "updates")) drop_if_empty(r, 0, &folder);
}

int o2n_remove_run(const O2nRemoveGame *game, const O2nRemovePlan *plan,
                   O2nRemoveProgress progress, void *ctx, char *err, size_t errsz) {
    Removal r = {.game = game, .progress = progress, .ctx = ctx, .err = err, .errsz = errsz};
    uint32_t parts = 0;
    for (uint32_t i = 0; i < plan->count && i < O2N_RM_TARGET_MAX; ++i) {
        path_start(&r.at, plan->t[i].path);
        if (remove_here(&r) < 0) return -1;
        parts |= O2N_RM_BIT(plan->t[i].part);
    }
    if (parts & (O2N_RM_BIT(O2N_RM_ROMFS) | O2N_RM_BIT(O2N_RM_CODE))) drop_empty_versions(&r);
    return 0;
}
