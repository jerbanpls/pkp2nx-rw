// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/dump.h>
#include <o2n/util.h>
#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static bool exists(const char *path, bool directory)
{
    struct stat info;
    if (stat(path, &info)) return false;
    return directory ? S_ISDIR(info.st_mode) : S_ISREG(info.st_mode);
}

static bool contains(const char *root, const char *name, bool directory)
{
    char path[O2N_PATH_MAX];
    return o2n_path_join(path, sizeof path, root, name) && exists(path, directory);
}

static int by_name(const void *left, const void *right)
{
    return strcmp(left, right);
}

int o2n_dump_list(const char *games_dir, char names[][O2N_NAME_MAX], int cap)
{
    if (cap <= 0) return 0;
    DIR *stream = opendir(games_dir);
    if (!stream) return 0;
    int used = 0;
    while (used < cap) {
        struct dirent *item = readdir(stream);
        if (!item) break;
        const char *name = item->d_name;
        if (*name == '.' || !contains(games_dir, name, true)) continue;
        if (o2n_strlcpy(names[used], name, O2N_NAME_MAX) < O2N_NAME_MAX) ++used;
    }
    closedir(stream);
    qsort(names, used, sizeof *names, by_name);
    return used;
}

static bool parse_version(const char *text, uint32_t *out)
{
    if (!*text) return false;
    uint32_t result = 0;
    while (*text) {
        unsigned digit = (unsigned)(*text++ - '0');
        if (digit > 9 || result > (UINT32_MAX-digit)/10) return false;
        result = 10*result + digit;
    }
    *out = result;
    return true;
}

/* A packed folder represents the unadorned RomFS path to the runtime. */
static bool find_data(const char *root, char *path)
{
    return o2n_path_join(path, O2N_PATH_MAX, root, "romfs") &&
           (exists(path, true) || contains(root, "romfs.o2n-pack", true));
}

static void updates(O2nDump *game)
{
    char root[O2N_PATH_MAX];
    if (!o2n_path_join(root, sizeof root, game->dir, "updates")) return;
    DIR *stream = opendir(root);
    if (!stream) return;
    struct dirent *item;
    while ((item = readdir(stream))) {
        uint32_t v;
        char version[O2N_PATH_MAX], path[O2N_PATH_MAX];
        if (!parse_version(item->d_name, &v) ||
            !o2n_path_join(version, sizeof version, root, item->d_name)) continue;
        if ((!game->exefs[0] || v > game->exefs_version) &&
            o2n_path_join(path, sizeof path, version, "exefs") && contains(path,"main",false)) {
            o2n_strlcpy(game->exefs, path, sizeof game->exefs);
            game->exefs_version = v;
        }
        if ((!game->romfs[0] || v > game->romfs_version) && find_data(version, path)) {
            o2n_strlcpy(game->romfs, path, sizeof game->romfs);
            game->romfs_version = v;
        }
    }
    closedir(stream);
}

static void fallback(O2nDump *game, const char *root)
{
    char path[O2N_PATH_MAX];
    if (!game->exefs[0] && o2n_path_join(path, sizeof path, root, "exefs") && exists(path,true))
        o2n_strlcpy(game->exefs, path, sizeof game->exefs);
    if (!game->romfs[0] && find_data(root, path))
        o2n_strlcpy(game->romfs, path, sizeof game->romfs);
}

/* How much of a path is the folder it is in. */
static size_t folder_length(const char *path)
{
    const char *slash = strrchr(path, '/');
    return slash ? (size_t)(slash - path) : 0;
}

bool o2n_dump_mixed(const O2nDump *game)
{
    const size_t data = folder_length(game->romfs), program = folder_length(game->exefs);
    char root[O2N_PATH_MAX];
    if (!data || !o2n_path_join(root, sizeof root, game->dir, "updates")) return false;
    const bool of_update = data > strlen(root) && !strncmp(game->romfs, root, strlen(root));
    return of_update && (data != program || strncmp(game->romfs, game->exefs, data));
}

static int missing(char *err, size_t cap, const char *path, const char *what)
{
    if (err && cap) o2n_snprintf(err, cap, "%s: %s", path, what);
    return -1;
}

int o2n_dump_discover(const char *game_dir, O2nDump *dump, char *err, size_t errsz)
{
    static const char *const order[] = {
        "rtld", "main", "subsdk0", "subsdk1", "subsdk2", "subsdk3", "subsdk4",
        "subsdk5", "subsdk6", "subsdk7", "subsdk8", "subsdk9", "sdk"
    };
    *dump = (O2nDump){0};
    const char *slash = strrchr(game_dir, '/');
    o2n_strlcpy(dump->name, slash ? slash+1 : game_dir, sizeof dump->name);
    if (o2n_strlcpy(dump->dir, game_dir, sizeof dump->dir) >= sizeof dump->dir)
        return missing(err, errsz, game_dir, "game directory path too long");
    updates(dump);
    if (!dump->exefs[0] || !dump->romfs[0]) {
        char base[O2N_PATH_MAX];
        if (o2n_path_join(base, sizeof base, game_dir, "base")) fallback(dump, base);
        fallback(dump, game_dir);
    }
    if (!dump->exefs[0] || !contains(dump->exefs, "main", false))
        return missing(err, errsz, game_dir, "missing exefs/main");
    for (size_t i = 0; i < O2N_ARRAY_SIZE(order); ++i) {
        if (i != 1 && !contains(dump->exefs, order[i], false)) continue;
        o2n_strlcpy(dump->modules[dump->module_count++], order[i], sizeof dump->modules[0]);
    }
    dump->has_npdm = contains(dump->exefs, "main.npdm", false);
    if (!dump->has_npdm) return missing(err, errsz, dump->exefs, "missing main.npdm");
    if (strcmp(dump->modules[0], "rtld"))
        return missing(err, errsz, dump->exefs, "missing rtld startup module");
    return 0;
}
