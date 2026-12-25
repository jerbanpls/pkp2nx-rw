// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include "titles.h"
#include "o2n/util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifdef _WIN32
#include <direct.h>
#endif

/*
 * A made-up console in the folder $O2N_UI_TITLES (./titles):
 *
 *   4/ and 5/        internal storage and SD card: contents/<id>, parts/<id>, and "list",
 *                    each title as its key, a size and that many bytes
 *   records/<title>  the entries of the HOME Menu's record
 *
 * A content of the kind Meta is here just its .cnmt file. As with ncm, what is set in a list is
 * seen at once and is only in memory until commit.
 *
 * $O2N_UI_FAULT makes it fail. Steps are the calls that change something, counted from 1:
 *   cut N        the power goes in step N: half a write, and nothing of the memory
 *   crash N      only the app ends there; the lists in memory live on
 *   fail N       step N answers with an error
 *   bytes N      writing fails after N bytes
 *   full         no room
 *   signature    contents are refused, as without signature patches
 *   flip         what is read back is not what was written
 *   slow N       each write takes N ms more
 */
#define FAULT_RC 0xd401u
#define NOT_THERE 0xa05u         /* ncm: ContentNotFound */
#define BAD_SIGNATURE 0x234c02u  /* fs: NcaHeaderSignature1VerificationFailed */

#define LIST_ROOM 0x10000
#define PATH_ROOM 1024

typedef struct {
    bool loaded;
    size_t length;
    uint8_t bytes[LIST_ROOM];
} List;

struct O2nStore {
    O2nPlace place;
};

static List g_lists[2]; /* by place */
static unsigned long g_steps, g_written;

/* ---- faults ---- */

/* The number after a fault's name; 0 when it is not the one asked for. */
static unsigned long fault(const char *name)
{
    const char *text = getenv("O2N_UI_FAULT");
    const size_t length = strlen(name);
    if (!text || strncmp(text, name, length) || (text[length] && text[length] != ' '))
        return 0;
    return text[length] ? strtoul(text + length, NULL, 10) : 1;
}

/* ---- files ---- */

static void make_folder(const char *path)
{
#ifdef _WIN32
    _mkdir(path);
#else
    mkdir(path, 0777);
#endif
}

static const char *home(void)
{
    const char *dir = getenv("O2N_UI_TITLES");
    return dir && *dir ? dir : "./titles";
}

/* <home>/<place>/<folder>/<id> */
static const char *file_of(char path[PATH_ROOM], O2nPlace place, const char *folder,
                           const O2nContentId *id)
{
    int at = snprintf(path, PATH_ROOM, "%s/%d/%s/", home(), (int)place, folder);
    for (size_t i = 0; i < sizeof id->c && at < PATH_ROOM - 3; i++)
        at += snprintf(path + at, 3, "%02x", id->c[i]);
    return path;
}

static bool write_file(const char *path, const char *mode, uint64_t at, const void *data,
                       size_t size)
{
    FILE *file = fopen(path, mode);
    if (!file)
        return false;
    const bool good = !fseek(file, (long)at, SEEK_SET) && fwrite(data, 1, size, file) == size;
    return !fclose(file) && good;
}

/* How much could be read. */
static size_t read_file(const char *path, uint64_t at, void *data, size_t size)
{
    FILE *file = fopen(path, "rb");
    if (!file)
        return 0;
    const size_t got = fseek(file, (long)at, SEEK_SET) ? 0 : fread(data, 1, size, file);
    fclose(file);
    return got;
}

static bool is_there(const char *path)
{
    return access(path, F_OK) == 0;
}

/* ---- lists ---- */

static List *list_of(O2nPlace place)
{
    return &g_lists[place == O2N_PLACE_SD];
}

static void list_file(char path[PATH_ROOM], O2nPlace place, const char *name)
{
    snprintf(path, PATH_ROOM, "%s/%d/%s", home(), (int)place, name);
}

static bool save_list(O2nPlace place, const char *name)
{
    char path[PATH_ROOM], fresh[PATH_ROOM];
    const List *list = list_of(place);
    list_file(path, place, name);
    list_file(fresh, place, "list.new");
    if (!write_file(fresh, "wb", 0, list->bytes, list->length))
        return false;
#ifdef _WIN32
    remove(path);
#endif
    return !rename(fresh, path);
}

static void load_list(O2nPlace place)
{
    List *list = list_of(place);
    if (list->loaded)
        return;
    char path[PATH_ROOM];
    list_file(path, place, "list.memory"); /* left by "crash" */
    const bool lived_on = is_there(path);
    if (!lived_on)
        list_file(path, place, "list");
    list->length = read_file(path, 0, list->bytes, sizeof list->bytes);
    list->loaded = true;
    if (lived_on)
        remove(path);
}

/* One entry of a list. */
typedef struct {
    O2nTitleKey key;
    uint32_t size;
    uint8_t *data;
    size_t start, end; /* in the list */
} Entry;

/* Moves to the entry at e->end. */
static bool next_entry(List *list, Entry *e)
{
    const size_t head = sizeof e->key + sizeof e->size;
    if (list->length - e->end < head)
        return false;
    e->start = e->end;
    memcpy(&e->key, list->bytes + e->start, sizeof e->key);
    memcpy(&e->size, list->bytes + e->start + sizeof e->key, sizeof e->size);
    e->data = list->bytes + e->start + head;
    e->end = e->start + head + e->size;
    return e->end <= list->length;
}

static bool find_entry(List *list, const O2nTitleKey *key, Entry *e)
{
    *e = (Entry){ 0 };
    while (next_entry(list, e))
        if (!memcmp(&e->key, key, sizeof *key))
            return true;
    return false;
}

/* ---- steps ---- */

/* A call that changes something. An error when it is to fail. */
static uint32_t step(void)
{
    g_steps++;
    if (fault("cut") == g_steps)
        _exit(77);
    if (fault("crash") == g_steps) {
        for (int place = O2N_PLACE_INTERNAL; place <= O2N_PLACE_SD; place++)
            if (list_of((O2nPlace)place)->loaded)
                save_list((O2nPlace)place, "list.memory");
        _exit(77);
    }
    return fault("fail") == g_steps ? FAULT_RC : 0;
}

/* ---- one place ---- */

uint32_t o2n_store_open(O2nStore **out, O2nPlace place)
{
    char path[PATH_ROOM];
    *out = malloc(sizeof **out);
    if (!*out)
        return FAULT_RC;
    (*out)->place = place;
    make_folder(home());
    list_file(path, place, "");
    make_folder(path);
    list_file(path, place, "contents");
    make_folder(path);
    list_file(path, place, "parts");
    make_folder(path);
    load_list(place);
    return 0;
}

void o2n_store_close(O2nStore *store)
{
    free(store);
}

uint32_t o2n_store_free_bytes(O2nStore *store, uint64_t *bytes)
{
    (void)store;
    *bytes = fault("full") ? 100000 : 8ull << 30;
    return 0;
}

uint32_t o2n_store_part_make(O2nStore *store, const O2nContentId *part, const O2nContentId *content,
                             uint64_t size)
{
    (void)content;
    char path[PATH_ROOM];
    file_of(path, store->place, "parts", part);
    const uint32_t rc = step();
    if (rc)
        return rc;
    if (is_there(path) || !write_file(path, "wb", 0, "", 0) || truncate(path, (off_t)size))
        return FAULT_RC;
    return 0;
}

uint32_t o2n_store_part_write(O2nStore *store, const O2nContentId *part, uint64_t at,
                              const void *data, size_t size)
{
    char path[PATH_ROOM];
    file_of(path, store->place, "parts", part);
    if (fault("cut") == g_steps + 1)
        write_file(path, "r+b", at, data, size / 2);
    const uint32_t rc = step();
    if (rc)
        return rc;
    g_written += size;
    if (fault("bytes") && g_written > fault("bytes"))
        return FAULT_RC;
    if (fault("slow"))
        usleep((useconds_t)fault("slow") * 1000);
    return write_file(path, "r+b", at, data, size) ? 0 : FAULT_RC;
}

uint32_t o2n_store_part_drop(O2nStore *store, const O2nContentId *part)
{
    char path[PATH_ROOM];
    if (!is_there(file_of(path, store->place, "parts", part)))
        return 0;
    const uint32_t rc = step();
    return rc ? rc : remove(path) ? FAULT_RC : 0;
}

uint32_t o2n_store_part_keep(O2nStore *store, const O2nContentId *part, const O2nContentId *content)
{
    char from[PATH_ROOM], to[PATH_ROOM];
    const uint32_t rc = step();
    if (rc)
        return rc;
    if (is_there(file_of(to, store->place, "contents", content)))
        return FAULT_RC; /* ncm does not replace one either */
    return rename(file_of(from, store->place, "parts", part), to) ? FAULT_RC : 0;
}

uint32_t o2n_store_has(O2nStore *store, const O2nContentId *content, bool *has)
{
    char path[PATH_ROOM];
    *has = is_there(file_of(path, store->place, "contents", content));
    return 0;
}

uint32_t o2n_store_size(O2nStore *store, const O2nContentId *content, uint64_t *size)
{
    char path[PATH_ROOM];
    struct stat info;
    if (stat(file_of(path, store->place, "contents", content), &info))
        return NOT_THERE;
    *size = (uint64_t)info.st_size;
    return 0;
}

uint32_t o2n_store_read(O2nStore *store, const O2nContentId *content, uint64_t at, void *data,
                        size_t size)
{
    char path[PATH_ROOM];
    if (read_file(file_of(path, store->place, "contents", content), at, data, size) != size)
        return NOT_THERE;
    if (fault("flip"))
        *(uint8_t *)data ^= 1;
    return 0;
}

uint32_t o2n_store_drop(O2nStore *store, const O2nContentId *content)
{
    char path[PATH_ROOM];
    const uint32_t rc = step();
    if (rc)
        return rc;
    return remove(file_of(path, store->place, "contents", content)) ? NOT_THERE : 0;
}

uint32_t o2n_store_read_cnmt(O2nStore *store, const O2nContentId *content, uint64_t title,
                             void *data, size_t room, size_t *size)
{
    (void)title;
    char path[PATH_ROOM];
    if (fault("signature"))
        return BAD_SIGNATURE;
    *size = read_file(file_of(path, store->place, "contents", content), 0, data, room);
    return *size ? 0 : NOT_THERE;
}

uint32_t o2n_store_titles(O2nStore *store, uint64_t title, O2nTitleKey *keys, uint32_t room,
                          uint32_t *count)
{
    Entry e = { 0 };
    *count = 0;
    while (*count < room && next_entry(list_of(store->place), &e))
        if (e.key.id == title && e.key.type == O2N_TITLE_APPLICATION)
            keys[(*count)++] = e.key;
    return 0;
}

uint32_t o2n_store_get(O2nStore *store, const O2nTitleKey *key, void *data, size_t room,
                       size_t *size)
{
    Entry e;
    if (!find_entry(list_of(store->place), key, &e) || e.size > room)
        return NOT_THERE;
    memcpy(data, e.data, e.size);
    *size = e.size;
    return 0;
}

static void take_out(List *list, const O2nTitleKey *key)
{
    Entry e;
    if (!find_entry(list, key, &e))
        return;
    memmove(list->bytes + e.start, list->bytes + e.end, list->length - e.end);
    list->length -= e.end - e.start;
}

uint32_t o2n_store_set(O2nStore *store, const O2nTitleKey *key, const void *data, size_t size)
{
    List *list = list_of(store->place);
    const uint32_t rc = step(), bytes = (uint32_t)size;
    if (rc)
        return rc;
    take_out(list, key);
    if (sizeof *key + sizeof bytes + size > sizeof list->bytes - list->length)
        return FAULT_RC;
    memcpy(list->bytes + list->length, key, sizeof *key);
    memcpy(list->bytes + list->length + sizeof *key, &bytes, sizeof bytes);
    memcpy(list->bytes + list->length + sizeof *key + sizeof bytes, data, size);
    list->length += sizeof *key + sizeof bytes + size;
    return 0;
}

uint32_t o2n_store_remove(O2nStore *store, const O2nTitleKey *key)
{
    const uint32_t rc = step();
    if (!rc)
        take_out(list_of(store->place), key);
    return rc;
}

uint32_t o2n_store_commit(O2nStore *store)
{
    const uint32_t rc = step();
    return rc ? rc : save_list(store->place, "list") ? 0 : FAULT_RC;
}

/* Looks for the ID where an entry's contents are: 24 bytes each, after both headers. */
uint32_t o2n_store_unused(O2nStore *store, const O2nContentId *content, bool *unused)
{
    Entry e = { 0 };
    *unused = true;
    while (next_entry(list_of(store->place), &e))
        for (size_t at = 8 + 16; at + 24 <= e.size; at += 24)
            if (!memcmp(e.data + at, content, sizeof *content))
                *unused = false;
    return 0;
}

/* ---- records ---- */

static const char *record_file(char path[PATH_ROOM], uint64_t title)
{
    snprintf(path, PATH_ROOM, "%s/records", home());
    make_folder(path);
    snprintf(path, PATH_ROOM, "%s/records/%016llx", home(), (unsigned long long)title);
    return path;
}

uint32_t o2n_record_list(uint64_t title, O2nTitleRecord *entries, uint32_t room, uint32_t *count)
{
    char path[PATH_ROOM];
    *count = (uint32_t)(read_file(record_file(path, title), 0, entries, room * sizeof *entries) /
                        sizeof *entries);
    return is_there(path) ? 0 : NOT_THERE;
}

/* Adds to what a record has, so that only deleting it takes an entry out. */
uint32_t o2n_record_push(uint64_t title, const O2nTitleRecord *entries, uint32_t count)
{
    O2nTitleRecord all[32];
    char path[PATH_ROOM];
    uint32_t have = 0;
    const uint32_t rc = step();
    if (rc)
        return rc;
    o2n_record_list(title, all, 16, &have);
    for (uint32_t i = 0; i < count && have < O2N_ARRAY_SIZE(all); i++) {
        bool known = false;
        for (uint32_t k = 0; k < have; k++)
            known |= !memcmp(&all[k], &entries[i], sizeof all[k]);
        if (!known)
            all[have++] = entries[i];
    }
    return write_file(record_file(path, title), "wb", 0, all, have * sizeof *all) ? 0 : FAULT_RC;
}

uint32_t o2n_record_delete(uint64_t title)
{
    char path[PATH_ROOM];
    const uint32_t rc = step();
    return rc ? rc : remove(record_file(path, title)) ? NOT_THERE : 0;
}

uint32_t o2n_record_refresh(uint64_t title)
{
    (void)title;
    return step();
}
