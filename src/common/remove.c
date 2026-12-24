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

#include "o2n/gsfold.h"
#include "o2n/nvn_pack.h"
#include "o2n/romfs.h"

#define FOLDER_MAX 64
#define PART_SUFFIX ".part"
#define NSP_SUFFIX ".nsp"

// ---------------------------------------------------------------- names

static const char *const kPartTitles[] = {
    [O2N_RM_ROMFS] = "Game data",    [O2N_RM_CODE] = "Game code",
    [O2N_RM_PACK] = "Shader pack",   [O2N_RM_FIX] = "Shader fix pack",
    [O2N_RM_MOVIES] = "Movie pack",  [O2N_RM_LOGS] = "Logs",
    [O2N_RM_SETTINGS] = "Settings",  [O2N_RM_TITLE] = "Title (NSP)",
    [O2N_RM_GAME] = "Uninstall game",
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

static bool join(char *out, size_t size, const char *a, const char *b, const char *c,
                 const char *d) {
    int n = snprintf(out, size, "%s%s%s%s", a, b, c, d);
    return n >= 0 && (size_t)n < size;
}

bool o2n_remove_allowed(const char *root, const char *folder, const char *title,
                        const char *path) {
    if (!root || !path) return false;
    char want[O2N_PATH_MAX];
    if (o2n_remove_folder_ok(folder) && join(want, sizeof want, root, "/games/", folder, "")) {
        size_t n = strlen(want);
        if (strncmp(path, want, n) == 0) {
            if (path[n] == 0) return true;
            if (path[n] == '/') return clean_parts(path + n + 1);
        }
    }
    if (!title_usable(title)) return false;
    if (!join(want, sizeof want, root, "/install/", title, NSP_SUFFIX)) return false;
    if (strcmp(path, want) == 0) return true;
    size_t n = strlen(want);
    return strncmp(path, want, n) == 0 && strcmp(path + n, PART_SUFFIX) == 0;
}

// ---------------------------------------------------------------- plan

static void say(char *err, size_t errsz, const char *fmt, const char *a, const char *b) {
    if (err && errsz) snprintf(err, errsz, fmt, a, b);
}

typedef struct {
    O2nRemovePlan *out;
    bool full;
} Planner;

// Adds `path` for `part` if it is on the card and not yet in the plan.
static void plan_add(Planner *pl, unsigned part, const char *path) {
    O2nRemovePlan *p = pl->out;
    struct stat info;
    if (pl->full || lstat(path, &info) != 0) return;
    for (const O2nRemoveTarget *t = p->t; t < p->t + p->count; ++t)
        if (!strcmp(t->path, path)) return;

    O2nRemoveTarget add = {.part = (uint8_t)part, .dir = S_ISDIR(info.st_mode)};
    pl->full = p->count == O2N_RM_TARGET_MAX || !join(add.path, sizeof add.path, path, "", "", "");
    if (!pl->full) p->t[p->count++] = add;
}

// `dir`/`name`
static void plan_add_name(Planner *pl, unsigned part, const char *dir, const char *name) {
    char path[O2N_PATH_MAX];
    if (join(path, sizeof path, dir, "/", name, "")) plan_add(pl, part, path);
}

// `dir`/`name` and `dir`/`name`.part
static void plan_add_with_part(Planner *pl, unsigned part, const char *dir, const char *name) {
    char path[O2N_PATH_MAX];
    if (!join(path, sizeof path, dir, "/", name, "")) return;
    plan_add(pl, part, path);
    if (join(path, sizeof path, dir, "/", name, PART_SUFFIX)) plan_add(pl, part, path);
}

static bool is_base_version(const char *name) {
    return strcmp(name, "base") == 0 || strncmp(name, "base.off", 8) == 0;
}

static bool not_dots(const char *name) {
    return strcmp(name, ".") != 0 && strcmp(name, "..") != 0;
}

// Calls fn for each folder in `dir` whose name passes `want`.
typedef void (*VersionFn)(void *ctx, unsigned part, const char *path);

static void each_named(const char *dir, bool (*want)(const char *), VersionFn fn, void *ctx,
                       unsigned part) {
    DIR *open = opendir(dir);
    if (!open) return;
    for (const struct dirent *e; (e = readdir(open));) {
        char path[O2N_PATH_MAX];
        if (want(e->d_name) && join(path, sizeof path, dir, "/", e->d_name, ""))
            fn(ctx, part, path);
    }
    closedir(open);
}

// Calls fn for the game's base folders, then for its update folders.
static void each_version(const char *game, VersionFn fn, void *ctx, unsigned part) {
    char updates[O2N_PATH_MAX];
    each_named(game, is_base_version, fn, ctx, part);
    if (join(updates, sizeof updates, game, "/updates", "", ""))
        each_named(updates, not_dots, fn, ctx, part);
}

static void version_romfs(void *pl, unsigned part, const char *v) {
    plan_add_name(pl, part, v, "romfs");
    plan_add_name(pl, part, v, "romfs" O2N_ROMFS_PACK_SUFFIX);
}

static void version_exefs(void *pl, unsigned part, const char *v) {
    plan_add_name(pl, part, v, "exefs");
}

static void plan_title(Planner *pl, unsigned part, const char *root, const char *title) {
    if (!title_usable(title)) return;
    char dir[O2N_PATH_MAX], name[O2N_PATH_MAX];
    if (!join(dir, sizeof dir, root, "/install", "", "")) return;
    if (!join(name, sizeof name, title, NSP_SUFFIX, "", "")) return;
    plan_add_with_part(pl, part, dir, name);
}

static void plan_pack_files(Planner *pl, unsigned part, const char *game) {
    plan_add_with_part(pl, part, game, O2N_PACK_NAME);
    for (unsigned k = 1; k < O2N_PACK_PARTS; ++k) {
        char name[48];
        snprintf(name, sizeof name, O2N_PACK_PART_FMT, k);
        plan_add_with_part(pl, part, game, name);
    }
    plan_add_with_part(pl, part, game, O2N_PACK_FIX_NAME);
    plan_add_with_part(pl, part, game, O2N_SBUF_NAME);
    plan_add_with_part(pl, part, game, O2N_GSFOLD_NAME);
    plan_add_with_part(pl, part, game, O2N_WARM_NAME);
}

int o2n_remove_plan(const char *root, const char *folder, const char *title, uint32_t parts,
                    O2nRemovePlan *plan, char *err, size_t errsz) {
    plan->count = 0;
    if (!o2n_remove_folder_ok(folder)) {
        say(err, errsz, "\"%s\" is not a game folder name%s", folder ? folder : "", "");
        return -1;
    }
    char game[O2N_PATH_MAX];
    if (!join(game, sizeof game, root, "/games/", folder, "")) {
        say(err, errsz, "%s%s", "the card path is too long", "");
        return -1;
    }
    Planner pl = {plan, false};
    if ((parts >> O2N_RM_GAME) & 1u) {
        plan_title(&pl, O2N_RM_GAME, root, title);
        plan_add(&pl, O2N_RM_GAME, game);
    } else {
        for (unsigned part = 0; part < O2N_RM_GAME; ++part) {
            if (!(parts & O2N_RM_BIT(part))) continue;
            switch (part) {
            case O2N_RM_ROMFS:
                each_version(game, version_romfs, &pl, part);
                break;
            case O2N_RM_CODE:
                each_version(game, version_exefs, &pl, part);
                plan_add_name(&pl, part, game, "modules");
                break;
            case O2N_RM_PACK:
                plan_pack_files(&pl, part, game);
                break;
            case O2N_RM_FIX:
                plan_add_with_part(&pl, part, game, O2N_PACK_FIX_NAME);
                break;
            case O2N_RM_MOVIES:
                plan_add_with_part(&pl, part, game, O2N_ROVL_NAME);
                break;
            case O2N_RM_LOGS:
                plan_add_name(&pl, part, game, "logs");
                plan_add_with_part(&pl, part, game, O2N_DRAWDUMP_NAME);
                break;
            case O2N_RM_SETTINGS:
                plan_add_with_part(&pl, part, game, "settings.ini");
                break;
            case O2N_RM_TITLE:
                plan_title(&pl, part, root, title);
                break;
            }
        }
    }
    if (pl.full) {
        say(err, errsz, "more than %s things to remove%s", "160", "");
        return -1;
    }
    return 0;
}

// ---------------------------------------------------------------- run

typedef struct {
    O2nRemoveProgress on_step;
    void *user;
    uint32_t total;
    char *err;
    size_t errsz;
} Runner;

static int fail(Runner *r, const char *path) {
    say(r->err, r->errsz, "%s: %s", path, strerror(errno));
    return -1;
}

static void step(Runner *r) {
    ++r->total;
    if (r->on_step) r->on_step(r->user, r->total);
}

static int remove_at(Runner *r, const char *path);

// One pass over a folder: deletes everything that is seen in it. How many
// entries that were, or -1.
static int empty_folder(Runner *r, const char *path, DIR *open) {
    int seen = 0;
    for (const struct dirent *e; seen >= 0 && (e = readdir(open));) {
        char child[O2N_PATH_MAX];
        if (!not_dots(e->d_name)) continue;
        if (!join(child, sizeof child, path, "/", e->d_name, "")) {
            errno = ENAMETOOLONG;
            seen = fail(r, path);
        } else {
            seen = remove_at(r, child) == 0 ? seen + 1 : -1;
        }
    }
    return seen;
}

// Deletes what is at `path`: a file or link alone, a folder with all below it.
// Links are never followed. A path that is already gone is done.
static int remove_at(Runner *r, const char *path) {
    struct stat info;
    int rc = lstat(path, &info);
    if (rc == 0 && !S_ISDIR(info.st_mode)) {
        rc = unlink(path);
        if (rc != 0 && errno == ENOENT) rc = 0;  // counted: it was there just now
    } else if (rc == 0) {
        // Names are not kept while the folder is read, so entries may be missed:
        // it is read again until it is empty, as long as a pass finds something.
        int seen;
        do {
            DIR *open = opendir(path);
            if (!open) return errno == ENOENT ? 0 : fail(r, path);
            seen = empty_folder(r, path, open);
            closedir(open);
            if (seen < 0) return -1;
            rc = rmdir(path);
        } while (rc != 0 && seen > 0 && (errno == ENOTEMPTY || errno == EEXIST));
    }
    if (rc != 0) return errno == ENOENT ? 0 : fail(r, path);
    step(r);
    return 0;
}

// rmdir takes only empty folders, so what still holds something stays.
static void drop_if_empty(void *r, unsigned part, const char *path) {
    (void)part;
    if (rmdir(path) == 0) step(r);
}

// Version folders and updates/ that the delete left empty.
static void drop_empty_versions(Runner *r, const char *game) {
    char updates[O2N_PATH_MAX];
    each_version(game, drop_if_empty, r, 0);
    if (join(updates, sizeof updates, game, "/updates", "", "")) drop_if_empty(r, 0, updates);
}

int o2n_remove_run(const char *root, const char *folder, const char *title,
                   const O2nRemovePlan *plan, O2nRemoveProgress progress, void *ctx, char *err,
                   size_t errsz) {
    Runner r = {.on_step = progress, .user = ctx, .err = err, .errsz = errsz};
    bool sweep = false;
    for (uint32_t i = 0; i < plan->count && i < O2N_RM_TARGET_MAX; ++i) {
        const char *path = plan->t[i].path;
        if (!o2n_remove_allowed(root, folder, title, path)) {
            say(err, errsz, "%s: %s", path, "not a file of this game");
            return -1;
        }
        if (remove_at(&r, path) != 0) return -1;
        if (plan->t[i].part == O2N_RM_ROMFS || plan->t[i].part == O2N_RM_CODE) sweep = true;
    }
    char game[O2N_PATH_MAX];
    if (sweep && o2n_remove_folder_ok(folder) &&
        join(game, sizeof game, root, "/games/", folder, ""))
        drop_empty_versions(&r, game);
    return 0;
}
