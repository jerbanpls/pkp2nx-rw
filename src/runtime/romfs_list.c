/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include "romfs_list.h"

#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "o2n/log.h"
#include "o2n/util.h"

/* A folder's files are listed into a table of this size; an index says how
   many it has. */
#define FOLDER_ENTRIES 32768u

#define UL(x) ((unsigned long)(x))

static bool list_room(O2nRomfsList *list, uint32_t entries) {
    entries += entries == 0u; /* calloc(0) may give NULL */
    list->e = calloc(entries, sizeof(*list->e));
    list->stored = calloc(entries, sizeof(*list->stored));
    return list->e && list->stored;
}

/* Takes path, which may be NULL for want of memory. */
static bool list_add(O2nRomfsList *list, char *path, uint64_t size, bool dir, uint32_t parts) {
    list->stored[list->n] = (uint8_t)parts;
    list->e[list->n++] = (O2nRomfsEntry){.path = path, .size = size, .dir = dir};
    list->parts += parts;
    return path != NULL;
}

void romfs_list_free(O2nRomfsList *list) {
    while (list->n)
        free((void *)(uintptr_t)list->e[--list->n].path);
    free(list->e);
    free(list->stored);
    free(list->base);
    list->e = NULL;
    list->stored = NULL;
    list->base = NULL;
}

/* Whether the game is not to see path. all: it is a folder, told from inside
   it or from itself. */
static bool list_hides(O2nRomfsList *list, const char *path, bool all) {
    for (uint32_t i = 0; i < list->nhide; i++) {
        const char *const hide = list->hide[i];
        const size_t len = strlen(hide);
        if (strncmp(path, hide, len) != 0 || (path[len] != '\0' && path[len] != '/'))
            continue;
        if (!list->hit[i])
            O2N_INFO("romfs: %s%s is hidden from the game (game.ini romfs_hide)", hide,
                     all || path[len] ? " with all it holds" : "");
        list->hit[i] = true;
        return true;
    }
    return false;
}

/* --- a folder ------------------------------------------------------------------- */

/* path is where the walk is on the card; rel, in it, the same in the image. */
typedef struct {
    O2nRomfsList *list;
    char *rel;
    char path[ROMFS_CARD_PATH + NAME_MAX + 2]; /* with the name of a part */
} Walk;

static DIR *folder_open(const char *path) {
    DIR *const d = opendir(path);
    if (!d)
        O2N_ERR("romfs: cannot list %s: the folder does not open", path);
    return d;
}

/* The next name in a folder; NULL: no more. */
static const char *folder_next(DIR *d) {
    const struct dirent *de;
    do {
        de = readdir(d);
    } while (de && (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0));
    return de ? de->d_name : NULL;
}

/* The folder of parts at w->path. Returns how many it has, 0 if they are not
   the parts of a file, and *size of them together. */
static uint32_t count_parts(Walk *w, uint64_t *size) {
    DIR *const d = folder_open(w->path);
    if (!d)
        return 0;
    const size_t len = strlen(w->path);
    uint64_t seen = 0; /* a bit for each number */
    const char *name;
    *size = 0;
    while ((name = folder_next(d)) != NULL) {
        struct stat st;
        const bool part = o2n_romfs_part_seen(&seen, name);
        snprintf(w->path + len, sizeof(w->path) - len, "/%s", name);
        if (!part || stat(w->path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0) {
            O2N_ERR("romfs: %s does not belong in a folder of parts (only the files 0 to %u, none empty)",
                    w->path, O2N_ROMFS_PART_MAX - 1u);
            break;
        }
        *size += (uint64_t)st.st_size;
    }
    closedir(d);
    w->path[len] = '\0';
    if (name)
        return 0;
    if (!seen || (seen & (seen + 1u))) { /* the bits must be the lowest, without a gap */
        O2N_ERR("romfs: %s: a part is missing: their names must count up from 0", w->path);
        return 0;
    }
    return (uint32_t)__builtin_popcountll(seen);
}

static bool walk_room(const Walk *w) {
    if (w->list->n < FOLDER_ENTRIES)
        return true;
    O2N_ERR("romfs: more than %u files and folders; not served "
            "(a packed RomFS has no such limit: scripts/sdftp.py push-romfs --pack)",
            FOLDER_ENTRIES);
    return false;
}

static bool walk(Walk *w, size_t len);

/* What is at w->path, which has a name of name_len at its end. */
static bool walk_one(Walk *w, size_t name_len) {
    struct stat st;
    if (stat(w->path, &st) != 0) {
        O2N_ERR("romfs: cannot read %s", w->path);
        return false;
    }
    const bool dir = S_ISDIR(st.st_mode);
    const size_t len = strlen(w->rel);
    char *const suffix = dir ? o2n_romfs_parts_suffix(w->rel + len - name_len) : NULL;
    /* A folder of parts stands for one file, whose name has no suffix. */
    const bool in_parts = suffix != NULL;
    char *const end = in_parts ? suffix : w->rel + len;
    const char cut = *end;
    *end = '\0';
    if (list_hides(w->list, w->rel, dir && !in_parts))
        return true;
    if (dir && !in_parts)
        return walk(w, len);
    if (!walk_room(w))
        return false;

    char *const name = strdup(w->rel);
    if (!in_parts)
        return list_add(w->list, name, (uint64_t)st.st_size, false, ROMFS_ONE_FILE);
    uint64_t size;
    *end = cut;
    const uint32_t parts = count_parts(w, &size);
    if (!parts || !name) {
        free(name);
        return false;
    }
    O2N_INFO("romfs: %s is stored in %u parts, 0x%lx bytes in all", name, parts, UL(size));
    return list_add(w->list, name, size, false, parts);
}

/* The folder at w->path, whose name in the image is len long; 0: the root. */
static bool walk(Walk *w, size_t len) {
    DIR *const d = folder_open(w->path);
    if (!d)
        return false;
    bool ok = true, empty = true;
    char *const at = len ? w->rel + len : w->rel - 1; /* where a '/' and a name go */
    for (const char *name; ok && (name = folder_next(d)) != NULL; empty = false) {
        const size_t name_len = strlen(name), room = (size_t)(w->rel + O2N_ROMFS_PATH_MAX - at);
        const bool fits = (size_t)snprintf(at, room + 1u, "/%s", name) <= room;
        if (!fits)
            O2N_ERR("romfs: cannot read %s", w->path);
        ok = fits && walk_one(w, name_len);
    }
    closedir(d);
    if (!ok || !empty || !len)
        return ok;
    /* An empty folder has no file to show it by. */
    return walk_room(w) && list_add(w->list, strdup(w->rel), 0u, true, 0u);
}

bool romfs_list_folder(O2nRomfsList *list, const char *dir) {
    if (!list_room(list, FOLDER_ENTRIES)) {
        O2N_ERR("romfs: no memory to list the files; not served");
        return false;
    }
    Walk w = {.list = list};
    w.rel = w.path + o2n_strlcpy(w.path, dir, O2N_PATH_MAX) + 1;
    return walk(&w, 0);
}

/* --- a packed one ----------------------------------------------------------------- */

/* A whole file in memory; NULL: it cannot be read, or is empty. */
static uint8_t *file_load(const char *path, size_t *len) {
    struct stat st;
    FILE *const f = fopen(path, "rb");
    if (!f)
        return NULL;
    uint8_t *data = NULL;
    setvbuf(f, NULL, _IONBF, 0); /* one read, straight into data */
    if (fstat(fileno(f), &st) == 0 && st.st_size > 0) {
        *len = (size_t)st.st_size;
        data = malloc(*len);
    }
    if (data && fread(data, *len, 1, f) != 1) {
        free(data);
        data = NULL;
    }
    fclose(f);
    return data;
}

/* NULL, or why the index is no good. */
static const char *read_index(O2nRomfsList *list, const uint8_t *data, size_t len) {
    O2nRomfsPack *const pack = &list->pack;
    if (!o2n_romfs_pack_begin(pack, data, len))
        return pack->wrong;
    list->base = calloc(pack->count + 1u, sizeof(*list->base));
    if (!list_room(list, pack->count) || !list->base)
        return "out of memory";
    O2nRomfsPackItem it;
    while (o2n_romfs_pack_item(pack, &it)) {
        char *const name = strndup(it.path, it.path_len);
        if (!name)
            return "out of memory";
        if (list_hides(list, name, false)) {
            free(name);
        } else {
            list->base[list->n] = it.offset;
            list_add(list, name, it.size, it.dir, ROMFS_ONE_FILE);
        }
    }
    return pack->wrong;
}

bool romfs_list_pack(O2nRomfsList *list, const char *index) {
    list->packed = true;
    size_t len = 0;
    uint8_t *const data = file_load(index, &len);
    if (!data) {
        O2N_ERR("romfs: the index %s cannot be read, is empty or does not fit into memory; not served", index);
        return false;
    }
    const char *const wrong = read_index(list, data, len);
    free(data);
    if (wrong)
        O2N_ERR("romfs: %s: %s; not served", index, wrong);
    return !wrong;
}

/* --- a language pack ---------------------------------------------------------------- */

static bool is_index(const char *path) {
    const size_t len = strlen(path);
    return len >= 4u && strcasecmp(path + len - 4u, ".idx") == 0;
}

/* A file of the game that the pack has, too. */
typedef struct {
    uint32_t entry;
    uint64_t size;
} PackFile;

typedef struct {
    PackFile at[ROMFS_LANGPACK_FILES];
    uint32_t n;
} PackFiles;

static const PackFile *pack_file(const PackFiles *found, uint32_t entry) {
    for (const PackFile *f = found->at; f < found->at + found->n; f++) {
        if (f->entry == entry)
            return f;
    }
    return NULL;
}

/* The entry of the data that an index belongs to: LI_<name>.IDX has LD_<name>.BIN,
   and LINKDATA.IDX has LINKDATA.BIN. list->n: the game has none of that name. */
static uint32_t data_of_index(const O2nRomfsList *list, const char *index) {
    char name[O2N_ROMFS_PATH_MAX + 1u];
    const size_t len = o2n_strlcpy(name, index, sizeof(name));
    if (len >= sizeof(name))
        return list->n;
    char *const slash = strrchr(name, '/'), *const base = slash ? slash + 1 : name;
    if (strncasecmp(base, "LI_", 3) == 0)
        base[1] = 'D';
    memcpy(name + len - 4u, ".BIN", 4);
    uint32_t i = 0;
    while (i < list->n && (list->e[i].dir || strcasecmp(list->e[i].path, name) != 0))
        i++;
    return i;
}

/* An index has 32 bytes for each entry: where its data starts, its length, its
   length as stored, and whether it is compressed. Returns where the last data
   ends; 0: not known. */
static uint64_t index_end(const char *path) {
    size_t len = 0;
    uint8_t *const data = file_load(path, &len);
    uint64_t last = 0;
    for (size_t at = 0; data && len - at >= 32u; at += 32u) {
        const uint64_t length = o2n_rd64(data + at + (o2n_rd64(data + at + 24) ? 16 : 8));
        const uint64_t end = o2n_rd64(data + at) + length;
        if (length && end >= length && end > last)
            last = end;
    }
    free(data);
    return last;
}

/* An index and its data are of one make. A copy of the pack that stopped has
   only one of them, or the data cut short, and the game would read wrong places. */
static bool pack_whole(const O2nRomfsList *list, const char *dir, const PackFiles *found) {
    for (uint32_t i = 0; i < list->n; i++) {
        const O2nRomfsEntry *const e = &list->e[i];
        if (e->dir || !is_index(e->path))
            continue;
        const uint32_t of = data_of_index(list, e->path);
        const PackFile *const index = pack_file(found, i);
        const PackFile *const data = of < list->n ? pack_file(found, of) : NULL;
        if (of == list->n || (!index && (!data || data->size == list->e[of].size)))
            continue;
        if (!index || !data) {
            O2N_ERR("langpack: it has %s and not %s, which belongs to it: the copy of the pack is "
                    "not complete; it is not used",
                    index ? e->path : list->e[of].path, index ? list->e[of].path : e->path);
            return false;
        }
        char full[ROMFS_CARD_PATH];
        snprintf(full, sizeof(full), "%s/%s", dir, e->path);
        const uint64_t end = index_end(full);
        if (data->size < end) {
            O2N_ERR("langpack: %s has 0x%lx bytes, its index names 0x%lx: the copy of the pack is "
                    "not complete; it is not used",
                    list->e[of].path, UL(data->size), UL(end));
            return false;
        }
    }
    return true;
}

uint32_t romfs_list_langpack(O2nRomfsList *list, const char *dir) {
    PackFiles found = {.n = 0};
    for (uint32_t i = 0; i < list->n; i++) {
        const O2nRomfsEntry *const e = &list->e[i];
        char full[ROMFS_CARD_PATH];
        struct stat st;
        if (e->dir || (size_t)snprintf(full, sizeof(full), "%s/%s", dir, e->path) >= sizeof(full) ||
            stat(full, &st) != 0 || !S_ISREG(st.st_mode))
            continue;
        const uint64_t size = (uint64_t)st.st_size;
        if (st.st_size <= 0) {
            O2N_ERR("langpack: %s is empty; the pack is not used", full);
            return 0;
        }
        if (size != e->size && is_index(e->path)) {
            O2N_ERR("langpack: %s has 0x%lx bytes, the game's has 0x%lx: the pack was made for "
                    "another game version; it is not used",
                    e->path, UL(size), UL(e->size));
            return 0;
        }
        if (found.n == ROMFS_LANGPACK_FILES) {
            O2N_ERR("langpack: more than %u files; the pack is not used", ROMFS_LANGPACK_FILES);
            return 0;
        }
        found.at[found.n++] = (PackFile){.entry = i, .size = size};
    }
    if (found.n == 0u)
        O2N_ERR("langpack: %s has no file the game has (copy the contents of the pack's "
                "romfs folder there); the game's own files are served",
                dir);
    if (!pack_whole(list, dir, &found))
        return 0;
    /* All of them, now that none is refused. */
    for (uint32_t k = 0; k < found.n; k++) {
        const PackFile *const f = &found.at[k];
        O2nRomfsEntry *const e = &list->e[f->entry];
        O2N_INFO("langpack: %s from the pack (0x%lx bytes; the game's 0x%lx)", e->path,
                 UL(f->size), UL(e->size));
        e->size = f->size;
        list->stored[f->entry] = ROMFS_LANGPACK;
    }
    return found.n;
}
