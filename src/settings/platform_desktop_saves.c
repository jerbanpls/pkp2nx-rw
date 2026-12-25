// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include "platform.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define make_folder(path) _mkdir(path)
#define remove_folder(path) _rmdir(path)
#else
#include <unistd.h>
#define make_folder(path) mkdir(path, 0777)
#define remove_folder(path) rmdir(path)
#endif

/*
 * The made-up console's saves: folders at $O2N_UI_SAVES/<title ID>/<player>. An
 * open save is a copy beside them, and a commit puts the copy in the save's
 * place, so that what was not committed is lost, and what was written between
 * two commits is measured, as on the console. More answers:
 *   O2N_UI_SAVE_SIZE, O2N_UI_SAVE_JOURNAL   bytes, for all saves (Pokopia's own)
 *   O2N_UI_SAVE_GROW=no                     a save cannot be made larger
 *   O2N_UI_SAVE_COMMIT_FAILS=N              the Nth commit from now on fails
 *   O2N_UI_CARD_ROOM                        free bytes on the card
 */

#define PATH 1024
#define BLOCK 16384ull /* what a file takes is counted in these */
#define FILES 4096
enum { NOT_FOUND = 0x7d402, LOCKED = 0xe02, FULL = 0x7802, FAULT = 0x2ee202 };

static struct {
    char save[PATH], copy[PATH];
    bool open, write;
    struct { ino_t file; off_t size; } known[FILES]; /* what the last commit had */
    unsigned count;
} now;

static uint64_t number(const char *name, uint64_t otherwise)
{
    const char *value = getenv(name);
    return value && value[0] ? strtoull(value, NULL, 10) : otherwise;
}

static bool title_folder(char *out, uint64_t tid)
{
    const char *all = getenv("O2N_UI_SAVES");
    return all && all[0] && snprintf(out, PATH, "%s/%016llX", all, (unsigned long long)tid) < PATH;
}

/* The next name in a folder that is not a dot entry, as a whole path. */
static bool next_in(DIR *open, const char *folder, char *path)
{
    for (const struct dirent *e; (e = readdir(open));)
        if (strcmp(e->d_name, ".") && strcmp(e->d_name, ".."))
            return snprintf(path, PATH, "%s/%s", folder, e->d_name) < PATH;
    return false;
}

static bool is_folder(const char *path)
{
    struct stat info;
    return !stat(path, &info) && S_ISDIR(info.st_mode);
}

static void remove_all(const char *path)
{
    DIR *open = is_folder(path) ? opendir(path) : NULL;
    if (!open) {
        remove(path);
        return;
    }
    for (char below[PATH]; next_in(open, path, below);)
        remove_all(below);
    closedir(open);
    remove_folder(path);
}

static bool copy_file(const char *from, const char *to)
{
    FILE *in = fopen(from, "rb"), *out = fopen(to, "wb");
    char piece[65536];
    bool good = in && out;
    for (size_t n; good && (n = fread(piece, 1, sizeof piece, in)) > 0;)
        good = fwrite(piece, 1, n, out) == n;
    if (in)
        fclose(in);
    return (!out || fclose(out) == 0) && good;
}

static bool copy_all(const char *from, const char *to)
{
    if (!is_folder(from))
        return copy_file(from, to);
    DIR *open = opendir(from);
    bool good = open && !make_folder(to);
    for (char below[PATH], there[PATH]; good && next_in(open, from, below);)
        good = snprintf(there, PATH, "%s%s", to, below + strlen(from)) < PATH &&
               copy_all(below, there);
    if (open)
        closedir(open);
    return good;
}

typedef struct { uint64_t used, fresh; bool learn; } Count;

/* Adds up what the open copy takes, and what of that was written since the last commit: a file
   that was only renamed was not. */
static void measure(const char *path, Count *sum)
{
    struct stat info;
    if (stat(path, &info))
        return;
    if (S_ISDIR(info.st_mode)) {
        DIR *open = opendir(path);
        for (char below[PATH]; open && next_in(open, path, below);)
            measure(below, sum);
        if (open)
            closedir(open);
        return;
    }
    const uint64_t blocks = (info.st_size + BLOCK - 1) / BLOCK * BLOCK;
    sum->used += blocks;
    unsigned i = 0;
    while (i < now.count && now.known[i].file != info.st_ino)
        ++i;
    sum->fresh += i == now.count ? blocks : (uint64_t)(info.st_size - now.known[i].size);
    if (sum->learn && i < FILES) {
        now.known[i].file = info.st_ino;
        now.known[i].size = info.st_size;
        now.count += i == now.count;
    }
}

uint32_t o2n_ui_save_players(uint64_t tid, O2nUiPlayer *players, uint32_t most, uint32_t *count)
{
    char folder[PATH], path[PATH];
    *count = 0;
    DIR *open = title_folder(folder, tid) ? opendir(folder) : NULL;
    while (open && *count < most && next_in(open, folder, path)) {
        const char *name = path + strlen(folder) + 1;
        if (name[0] == '.')
            continue;
        O2nUiPlayer *const player = &players[(*count)++];
        memset(player, 0, sizeof *player);
        snprintf(player->name, sizeof player->name, "%s", name);
        memcpy(player->id, player->name, sizeof player->id);
    }
    if (open)
        closedir(open);
    return 0;
}

O2nUiSave o2n_ui_save_open(uint64_t tid, const O2nUiPlayer *player, bool write)
{
    char folder[PATH];
    O2nUiSave save = { .rc = NOT_FOUND, .path = now.copy };
    const O2nUiApp app = o2n_ui_running_app();
    if (now.open || (app.pid && app.tid == tid)) {
        save.rc = LOCKED;
        return save;
    }
    if (!title_folder(folder, tid) ||
        snprintf(now.save, PATH, "%s/%s", folder, player->name) >= PATH ||
        snprintf(now.copy, PATH, "%s/.open", folder) >= PATH || !is_folder(now.save))
        return save;
    remove_all(now.copy);
    if (!copy_all(now.save, now.copy)) {
        save.rc = FAULT;
        return save;
    }
    now.open = true;
    now.write = write;
    now.count = 0;
    Count sum = { .learn = true };
    measure(now.copy, &sum);
    const uint64_t size = number("O2N_UI_SAVE_SIZE", 0xc600000);
    save.rc = 0;
    save.room = size > sum.used ? size - sum.used : 0;
    save.journal = number("O2N_UI_SAVE_JOURNAL", 0x6300000);
    return save;
}

uint32_t o2n_ui_save_commit(void)
{
    static uint64_t commits;
    if (!now.open || !now.write || ++commits == number("O2N_UI_SAVE_COMMIT_FAILS", 0))
        return FAULT;
    Count sum = { .learn = false };
    measure(now.copy, &sum);
    if (sum.fresh > number("O2N_UI_SAVE_JOURNAL", 0x6300000) ||
        sum.used > number("O2N_UI_SAVE_SIZE", 0xc600000))
        return FULL;
    /* The open copy keeps its files, as they are known by their numbers. */
    char fresh[PATH + 8];
    snprintf(fresh, sizeof fresh, "%s.new", now.copy);
    remove_all(fresh);
    if (!copy_all(now.copy, fresh))
        return FAULT;
    remove_all(now.save);
    if (rename(fresh, now.save))
        return FAULT;
    now.count = 0;
    sum.learn = true;
    measure(now.copy, &sum);
    return 0;
}

void o2n_ui_save_close(void)
{
    if (now.open)
        remove_all(now.copy);
    now.open = false;
}

uint32_t o2n_ui_save_grow(uint64_t tid, const O2nUiPlayer *player, uint64_t more)
{
    (void)tid;
    (void)player;
    const char *may = getenv("O2N_UI_SAVE_GROW");
    if (now.open || (may && !strcmp(may, "no")))
        return FULL;
    char size[24];
    snprintf(size, sizeof size, "%llu",
             (unsigned long long)(number("O2N_UI_SAVE_SIZE", 0xc600000) + more));
#ifdef _WIN32
    _putenv_s("O2N_UI_SAVE_SIZE", size);
#else
    setenv("O2N_UI_SAVE_SIZE", size, 1);
#endif
    return 0;
}

uint64_t o2n_ui_card_room(void)
{
    return number("O2N_UI_CARD_ROOM", 8ull << 30);
}

void o2n_ui_card_flush(void)
{
}
