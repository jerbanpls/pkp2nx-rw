/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include <switch.h>

#include <sys/stat.h>
#include <dirent.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#include "o2n/romfs_io.h"
#include "o2n/ipc.h"
#include "o2n/config.h"
#include "o2n/log.h"

#define ROMFS_MAX_ENTRIES 32768u
#define CHECK_BYTES 64u

typedef struct {
    O2nRomfsEntry *e;
    uint8_t *nparts;
    uint32_t parts;
    uint32_t n;
    bool full;
    const char *const *hide;
    uint32_t nhide;
    bool hit[O2N_ROMFS_HIDE_MAX];
    uint8_t *lp; /* per entry: served from the language pack (NULL: no pack) */
} Walk;

typedef struct {
    uint64_t id;
    O2nRomfsImage img;
    O2nRomfsHandle *handles;
    FsFile *files;
    FsFile *pfiles;
    O2nRomfsHandle *phandles;
    uint64_t *psizes;
    O2nIpcRomStorage storage;
} AocMount;

/* The game's RomFS while it is served: its image, and per entry the file
   object, how to read it, its name and its share of the reads. */
static O2nIpcRomStorage g_storage;
static O2nRomfsImage g_img;
static FsFile *g_files;
static O2nRomfsHandle *g_handles;
static O2nRomfsFileStat *g_fstat;
static const char **g_names;

/* Files stored in parts, or the data parts of a packed RomFS. */
static uint64_t *g_part_sizes;
static O2nRomfsHandle *g_part_handles;
static FsFile *g_part_files;

/* Files opened at their first read, below g_root on the card. */
static char *g_root;
static O2nRomfsLazy *g_lazy;

/* The ranges served from the overlay pack. */
static O2nRovl *g_ovl;
static FsFile g_ovl_file;

static AocMount g_aoc[O2N_IPC_AOC_MAX];
static uint32_t g_aoc_count;

static int hide_index(const Walk *w, const char *rel) {
    for (uint32_t i = 0; i < w->nhide; i++) {
        if (strcmp(w->hide[i], rel) == 0)
            return (int)i;
    }
    return -1;
}

static DIR *folder_open(const char *path) {
    DIR *d = opendir(path);
    if (d == NULL)
        O2N_ERR("romfs: cannot list %s", path);
    return d;
}

/* False, and noted, when the listing holds all it can. */
static bool walk_room(Walk *w) {
    w->full = w->full || w->n >= ROMFS_MAX_ENTRIES;
    return w->n < ROMFS_MAX_ENTRIES;
}

/* One more entry; there is room for it. parts: 0 for a plain file or folder. */
static bool walk_add(Walk *w, const char *path, uint64_t size, bool dir, uint32_t parts) {
    const uint32_t at = w->n++;
    w->e[at] = (O2nRomfsEntry){.path = strdup(path), .size = size, .dir = dir};
    w->nparts[at] = (uint8_t)parts;
    w->parts += parts;
    return w->e[at].path != NULL;
}

static bool parts_scan(const char *path, uint32_t *count, uint64_t *total) {
    *total = 0;
    DIR *d = folder_open(path);
    if (d == NULL)
        return false;
    bool ok = true;
    int top = -1;       /* the highest part number, and a bit for each seen */
    uint64_t seen = 0;
    for (struct dirent *de; ok && (de = readdir(d)) != NULL;) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
            continue;
        char full[O2N_PATH_MAX + O2N_ROMFS_PATH_MAX + 8];
        int fl = snprintf(full, sizeof(full), "%s/%s", path, de->d_name);
        int k = o2n_romfs_part_index(de->d_name);
        struct stat st;
        if (k < 0 || fl < 0 || (size_t)fl >= sizeof(full) ||
            stat(full, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0) {
            O2N_ERR("romfs: %s does not belong in a folder of parts (only the files 0 to %u, none empty)",
                    full, O2N_ROMFS_PART_MAX - 1u);
            ok = false;
            break;
        }
        seen |= 1ull << k;
        if (k > top)
            top = k;
        *total += (uint64_t)st.st_size;
    }
    closedir(d);
    if (ok) {
        uint64_t expect = (top == 63) ? ~0ull : ((1ull << (top + 1)) - 1ull);
        if (top < 0 || seen != expect) {
            O2N_ERR("romfs: %s: the parts must be 0 to n without a gap", path);
            ok = false;
        }
    }
    *count = ok ? (uint32_t)(top + 1) : 0u;
    return ok;
}

static bool walk(Walk *w, const char *root, const char *rel) {
    const char *slash = rel[0] ? "/" : "";
    char here[O2N_PATH_MAX];
    snprintf(here, sizeof(here), "%s%s%s", root, slash, rel);
    DIR *d = folder_open(here);
    if (d == NULL)
        return false;

    bool ok = true, empty = true;
    for (struct dirent *de; ok && (de = readdir(d)) != NULL;) {
        const char *name = de->d_name;
        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
            continue;
        empty = false;

        char child[O2N_ROMFS_PATH_MAX + 1];                    /* as the game names it */
        char full[O2N_PATH_MAX + O2N_ROMFS_PATH_MAX + 2];      /* on the card */
        const int child_len = snprintf(child, sizeof(child), "%s%s%s", rel, slash, name);
        const int full_len = snprintf(full, sizeof(full), "%s/%s", root, child);
        const bool fits = child_len >= 0 && (size_t)child_len < sizeof(child) &&
                          full_len >= 0 && (size_t)full_len < sizeof(full);
        struct stat st;
        if (!fits || stat(full, &st) != 0) {
            O2N_ERR("romfs: cannot read %s", full);
            ok = false;
            break;
        }

        /* A folder of parts stands for one file, without the suffix. */
        const bool folder = S_ISDIR(st.st_mode);
        const size_t stem = folder ? o2n_romfs_parts_base(name) : 0u;
        const size_t suffix = stem ? strlen(name) - stem : 0u;
        if (suffix && suffix <= (size_t)child_len)
            child[(size_t)child_len - suffix] = '\0';

        const int hidden = hide_index(w, child);
        if (hidden >= 0) {
            O2N_INFO("romfs: %s%s is hidden from the game (game.ini romfs_hide)", child,
                     folder && !stem ? " with all it holds" : "");
            w->hit[hidden] = true;
        } else if (folder && !stem) {
            ok = walk(w, root, child);
        } else if (!walk_room(w)) {
            ok = false;
        } else if (!folder) {
            ok = walk_add(w, child, (uint64_t)st.st_size, false, 0u);
        } else {
            uint32_t parts = 0;
            uint64_t bytes = 0;
            ok = parts_scan(full, &parts, &bytes);
            if (ok) {
                ok = walk_add(w, child, bytes, false, parts);
                O2N_INFO("romfs: %s is stored in %u parts, 0x%lx bytes in all",
                         child, parts, (unsigned long)bytes);
            }
        }
    }
    closedir(d);

    if (!ok || !empty || !rel[0])
        return ok;
    /* An empty folder has no file to show it by. */
    return walk_room(w) && walk_add(w, rel, 0u, true, 0u);
}

static bool self_check(const char *root, const Walk *w) {
    uint32_t i;
    for (i = 0; i < w->n; i++) {
        if (!w->e[i].dir && w->nparts[i] == 0u && w->e[i].size >= CHECK_BYTES &&
            !(g_lazy && g_lazy[i].lazy) && !(w->lp && w->lp[i]))
            break;
    }
    if (i == w->n) {
        O2N_INFO("romfs: no file of %u bytes to check the raw read path with", CHECK_BYTES);
        return true;
    }
    uint8_t *raw = malloc(CHECK_BYTES);
    uint8_t want[CHECK_BYTES];
    char path[O2N_PATH_MAX + O2N_ROMFS_PATH_MAX + 2];
    snprintf(path, sizeof(path), "%s/%s", root, w->e[i].path);
    bool have = false;
    FILE *f = fopen(path, "rb");
    if (f) {
        have = (fread(want, 1, CHECK_BYTES, f) == CHECK_BYTES);
        fclose(f);
    }
    uint64_t got = 0;
    uint32_t rc = raw ? o2n_romfs_file_read(&g_handles[i], 0u, (uint64_t)(uintptr_t)raw,
                                            CHECK_BYTES, &got)
                      : 1u;
    bool same = have && rc == 0u && got == CHECK_BYTES && memcmp(raw, want, CHECK_BYTES) == 0;
    O2N_INFO("romfs: raw read check on %s: result 0x%x, %lu bytes, %s",
             w->e[i].path, rc, (unsigned long)got,
             same ? "same as stdio" : "DIFFERENT from stdio");
    free(raw);
    return same;
}

static bool sweep_check(const Walk *w, uint32_t first, uint8_t *raw, const uint8_t *want) {
    uint32_t opens0 = 0, closes0 = 0, opens1 = 0, closes1 = 0;
    o2n_romfs_io_lazy_counts(&opens0, &closes0);
    uint32_t n = 0, failed = 0;
    for (uint32_t i = first; i < w->n && n < O2N_ROMFS_LAZY_OPEN + 2u; i++) {
        if (!g_lazy[i].lazy || w->e[i].size == 0u)
            continue;
        uint64_t len = w->e[i].size < CHECK_BYTES ? w->e[i].size : CHECK_BYTES;
        if (o2n_romfs_io_read_file(i, 0u, (uint64_t)(uintptr_t)raw, len) != 0u)
            failed++;
        n++;
    }
    uint32_t rc = o2n_romfs_io_read_file(first, 0u, (uint64_t)(uintptr_t)raw, CHECK_BYTES);
    o2n_romfs_io_lazy_counts(&opens1, &closes1);
    bool same = (rc == 0u && memcmp(raw, want, CHECK_BYTES) == 0);
    for (uint32_t i = 0; i < w->n; i++) {
        if (g_lazy[i].lazy)
            o2n_romfs_io_lazy_close(i);
    }
    bool full = (n == O2N_ROMFS_LAZY_OPEN + 2u);
    O2N_INFO("romfs: closing for others, checked: %u files read (%u failed), %u opened, %u closed for others; "
             "the first read again: 0x%x, %s",
             n, failed, opens1 - opens0, closes1 - closes0, rc,
             same ? "same as stdio" : "DIFFERENT from stdio");
    return failed == 0u && same && (!full || (closes1 - closes0) >= 2u);
}

static bool lazy_check(const char *root, const Walk *w) {
    uint32_t i;
    for (i = 0; i < w->n; i++) {
        if (g_lazy[i].lazy && w->e[i].size >= CHECK_BYTES)
            break;
    }
    if (i == w->n) {
        O2N_INFO("romfs: no file of %u bytes to check opening at the first read with", CHECK_BYTES);
        return true;
    }
    uint8_t *raw = malloc(2u * CHECK_BYTES);
    uint8_t want[CHECK_BYTES];
    char path[O2N_PATH_MAX + O2N_ROMFS_PATH_MAX + 2];
    snprintf(path, sizeof(path), "%s/%s", root, w->e[i].path);
    bool have = false;
    FILE *f = fopen(path, "rb");
    if (f) {
        have = (fread(want, 1, CHECK_BYTES, f) == CHECK_BYTES);
        fclose(f);
    }
    uint32_t rc1 = 1u, rc2 = 1u, obj = 0u, left = 1u;
    if (raw) {
        rc1 = o2n_romfs_io_read_file(i, 0u, (uint64_t)(uintptr_t)raw, CHECK_BYTES);
        obj = g_lazy[i].object; /* the read opened it ... */
        o2n_romfs_io_lazy_close(i);
        left = g_lazy[i].object; /* ... and this closed it */
        rc2 = o2n_romfs_io_read_file(i, 0u, (uint64_t)(uintptr_t)raw + CHECK_BYTES, CHECK_BYTES);
        o2n_romfs_io_lazy_close(i);
    }
    bool same = have && rc1 == 0u && rc2 == 0u && obj != 0u && left == 0u &&
                memcmp(raw, want, CHECK_BYTES) == 0 &&
                memcmp(raw + CHECK_BYTES, want, CHECK_BYTES) == 0;
    O2N_INFO("romfs: opening at the first read, checked on %s: object %u, read 0x%x, closed, read again 0x%x; %s",
             w->e[i].path, obj, rc1, rc2, same ? "same as stdio" : "DIFFERENT from stdio");
    if (same)
        same = sweep_check(w, i, raw, want);
    free(raw);
    return same;
}

static void free_walk(Walk *w) {
    if (w->e) {
        for (uint32_t i = 0; i < w->n; i++)
            free((void *)(uintptr_t)w->e[i].path);
    }
    free(w->e);
    free(w->nparts);
    free(w->lp);
}

static bool open_parts_into(FsFileSystem *sd, const char *path, const Walk *w,
                            uint32_t i, O2nRomfsHandle *handles, FsFile *pfiles,
                            O2nRomfsHandle *phandles, uint64_t *psizes,
                            uint32_t *next) {
    const uint32_t first = *next, parts = w->nparts[i];
    uint64_t bytes = 0;
    for (uint32_t at = first; at < first + parts; at++) {
        char name[FS_MAX_PATH];
        const int len = snprintf(name, sizeof(name), "%s%s/%u", path, O2N_ROMFS_PARTS_SUFFIX,
                                 at - first);
        s64 size = 0;
        Result rc = MAKERESULT(Module_Libnx, LibnxError_BadInput); /* a path too long */
        if (len >= 0 && (size_t)len < sizeof(name))
            rc = fsFsOpenFile(sd, name, FsOpenMode_Read, &pfiles[at]);
        if (R_SUCCEEDED(rc)) {
            ++*next; /* the caller closes it if anything fails */
            rc = fsFileGetSize(&pfiles[at], &size);
        }
        if (R_FAILED(rc)) {
            O2N_ERR("romfs: part %s does not open: 0x%x; not served", name, rc);
            return false;
        }
        phandles[at].session = pfiles[at].s.session;
        phandles[at].object = pfiles[at].s.object_id;
        psizes[at] = (uint64_t)size;
        bytes += psizes[at];
    }
    if (bytes != w->e[i].size) {
        O2N_ERR("romfs: %s changed while it was opened: its parts had 0x%lx bytes and have 0x%lx "
                "now; not served",
                path, (unsigned long)w->e[i].size, (unsigned long)bytes);
        return false;
    }
    handles[i].session = phandles[first].session;
    handles[i].object = phandles[first].object;
    handles[i].nparts = w->nparts[i];
    handles[i].parts = &phandles[first];
    handles[i].part_sizes = &psizes[first];
    handles[i].base = 0u;
    return true;
}

static bool open_parts(FsFileSystem *sd, const char *path, const Walk *w,
                       uint32_t i, uint32_t *next) {
    return open_parts_into(sd, path, w, i, g_handles, g_part_files,
                           g_part_handles, g_part_sizes, next);
}

static bool pack_hidden(Walk *w, const char *rel) {
    for (uint32_t i = 0; i < w->nhide; i++) {
        const char *hide = w->hide[i];
        const size_t n = strlen(hide);
        const bool below = strncmp(rel, hide, n) == 0 && rel[n] == '/';
        if (!below && strcmp(rel, hide) != 0)
            continue;
        if (!w->hit[i])
            O2N_INFO("romfs: %s%s is hidden from the game (game.ini romfs_hide)", hide,
                     below ? " with all it holds" : "");
        w->hit[i] = true;
        return true;
    }
    return false;
}

static bool pack_read(const char *index, Walk *w, uint64_t **bases, O2nRomfsPackIndex *ix) {
    FILE *f = fopen(index, "rb");
    if (!f) {
        O2N_ERR("romfs: cannot read %s; not served", index);
        return false;
    }
    setvbuf(f, NULL, _IONBF, 0);
    struct stat st;
    uint8_t *d = NULL;
    size_t len = 0;
    bool ok = false;
    if (fstat(fileno(f), &st) == 0 && st.st_size > 0) {
        len = (size_t)st.st_size;
        d = malloc(len);
        if (d && fread(d, 1, len, f) == len)
            ok = true;
    }
    fclose(f);
    if (!ok) {
        O2N_ERR("romfs: cannot read %s; not served", index);
        free(d);
        return false;
    }
    char err[160];
    if (o2n_romfs_pack_open(d, len, ix, err, sizeof(err)) != 0) {
        O2N_ERR("romfs: %s: %s; not served", index, err);
        free(d);
        return false;
    }
    uint32_t cap = ix->count ? ix->count : 1u;
    w->e = calloc(cap, sizeof(*w->e));
    w->nparts = calloc(cap, sizeof(*w->nparts));
    *bases = calloc(cap, sizeof(**bases));
    if (*bases == NULL || w->nparts == NULL || w->e == NULL) {
        O2N_ERR("romfs: no memory for the packed RomFS's %u entries; not served", ix->count);
        free(d);
        return false;
    }
    O2nRomfsPackItem it;
    int r = o2n_romfs_pack_next(d, len, ix, &it, err, sizeof(err));
    for (; r == 1; r = o2n_romfs_pack_next(d, len, ix, &it, err, sizeof(err))) {
        char *name = malloc(it.path_len + 1u);
        if (!name) {
            snprintf(err, sizeof(err), "out of memory");
            r = -1;
            break;
        }
        memcpy(name, it.path, it.path_len);
        name[it.path_len] = '\0';
        if (pack_hidden(w, name)) {
            free(name);
        } else {
            (*bases)[w->n] = it.offset;
            w->e[w->n++] = (O2nRomfsEntry){.path = name, .size = it.size, .dir = it.dir};
        }
    }
    free(d);
    if (r != 0) {
        O2N_ERR("romfs: %s: %s; not served", index, err);
        return false;
    }
    return true;
}

static bool pack_open(FsFileSystem *sd, const char *pack, const O2nRomfsPackIndex *ix,
                      const Walk *w, const uint64_t *bases, uint32_t *opened) {
    for (uint32_t k = 0; k < ix->parts; k++) {
        char pp[FS_MAX_PATH];
        snprintf(pp, sizeof(pp), "%s/%u", pack, k);
        Result rc = fsFsOpenFile(sd, pp, FsOpenMode_Read, &g_part_files[k]);
        s64 size = 0;
        if (R_SUCCEEDED(rc)) {
            (*opened)++;
            rc = fsFileGetSize(&g_part_files[k], &size);
        }
        if (R_FAILED(rc) || (uint64_t)size != ix->sizes[k]) {
            O2N_ERR("romfs: data part %s: 0x%x, 0x%lx bytes, the index says 0x%lx; not served",
                    pp, rc, (unsigned long)size, (unsigned long)ix->sizes[k]);
            return false;
        }
        g_part_handles[k].session = g_part_files[k].s.session;
        g_part_handles[k].object = g_part_files[k].s.object_id;
        g_part_sizes[k] = ix->sizes[k];
    }
    /* Every file is a stretch of the parts put end to end. */
    const O2nRomfsHandle whole = {.session = g_part_handles[0].session,
                                  .object = g_part_handles[0].object,
                                  .nparts = ix->parts,
                                  .parts = g_part_handles,
                                  .part_sizes = g_part_sizes};
    for (uint32_t i = 0; i < w->n; i++) {
        if (!w->e[i].dir) {
            g_handles[i] = whole;
            g_handles[i].base = bases[i];
        }
    }
    return true;
}

static bool pack_check(const char *pack, const Walk *w,
                       const uint64_t *bases, const O2nRomfsPackIndex *ix) {
    uint32_t i = 0, k = 0;
    uint64_t in = 0, left = 0;
    for (i = 0; i < w->n; i++) {
        if (!w->e[i].dir && w->e[i].size >= CHECK_BYTES && !(w->lp && w->lp[i]) &&
            o2n_romfs_part_at(ix->sizes, ix->parts, bases[i], &k, &in, &left) &&
            left >= CHECK_BYTES)
            break;
    }
    if (i == w->n) {
        O2N_INFO("romfs: no file of %u bytes to check the packed read path with", CHECK_BYTES);
        return true;
    }
    uint8_t *raw = malloc(CHECK_BYTES);
    uint8_t want[CHECK_BYTES];
    char pp[O2N_PATH_MAX + 32];
    snprintf(pp, sizeof(pp), "%s/%u", pack, k);
    bool have = false;
    FILE *f = fopen(pp, "rb");
    if (f) {
        if (fseek(f, (long)in, SEEK_SET) == 0)
            have = (fread(want, 1, CHECK_BYTES, f) == CHECK_BYTES);
        fclose(f);
    }
    o2n_romfs_io_set(&g_img, g_handles, g_names, NULL);
    uint32_t rc = raw ? o2n_romfs_io_read_file(i, 0u, (uint64_t)(uintptr_t)raw, CHECK_BYTES) : 1u;
    bool same = have && rc == 0u && memcmp(raw, want, CHECK_BYTES) == 0;
    free(raw);
    O2N_INFO("romfs: packed read check: %s, from 0x%lx of part %u: result 0x%x, %s",
             w->e[i].path, (unsigned long)in, k, rc,
             same ? "same as stdio" : "DIFFERENT from stdio");
    return same;
}

/* Language packs (docs/language-packs.md). A pack is a folder of whole RomFS
   files, laid out as in the romfs folder (the layout emulator RomFS mods
   use): each file the game has is served from the pack instead, at the
   pack file's size; a file the game does not have is not added. The pack
   is refused as a whole when one of its archive indexes (a name ending in
   ".IDX") has another size than the game's: an index's size gives its
   entry count, so such a pack was made for another game version. */
#define LANGPACK_MAX 64
static FsFile g_lp_files[LANGPACK_MAX];
static uint32_t g_lp_open;

static bool ends_idx(const char *path)
{
    size_t n = strlen(path);
    return n >= 4 && path[n - 4] == '.' && (path[n - 3] | 0x20) == 'i' &&
           (path[n - 2] | 0x20) == 'd' && (path[n - 1] | 0x20) == 'x';
}

/* The pack folder to use: dir, or dir/romfs when the pack was copied with its
   own romfs folder; "" when there is none. */
static void langpack_dir(const char *dir, char *out, size_t cap)
{
    struct stat st;
    out[0] = 0;
    if (!dir || !dir[0] || stat(dir, &st) != 0 || !S_ISDIR(st.st_mode)) {
        return;
    }
    snprintf(out, cap, "%s/romfs", dir);
    if (stat(out, &st) == 0 && S_ISDIR(st.st_mode)) {
        return;
    }
    snprintf(out, cap, "%s", dir);
}

/* Marks the walk's files the pack at lp replaces and takes their sizes.
   Returns how many; 0 when there is no pack or it is refused. */
static uint32_t langpack_scan(Walk *w, const char *lp)
{
    if (!lp[0]) {
        return 0;
    }
    uint64_t *size = (uint64_t *)calloc(w->n ? w->n : 1, sizeof(uint64_t));
    w->lp = (uint8_t *)calloc(w->n ? w->n : 1, 1);
    if (!size || !w->lp) {
        O2N_ERR("langpack: out of memory; the game's own files are served");
        free(size);
        free(w->lp);
        w->lp = NULL;
        return 0;
    }
    uint32_t n = 0;
    const char *refused = NULL;
    for (uint32_t i = 0; i < w->n && !refused; i++) {
        if (w->e[i].dir) {
            continue;
        }
        char full[O2N_PATH_MAX + O2N_ROMFS_PATH_MAX + 2];
        struct stat st;
        int fl = snprintf(full, sizeof(full), "%s/%s", lp, w->e[i].path);
        if (fl < 0 || (size_t)fl >= sizeof(full) || stat(full, &st) != 0 || !S_ISREG(st.st_mode)) {
            continue;
        }
        if (st.st_size <= 0) {
            O2N_ERR("langpack: %s is empty; the pack is not used", full);
            refused = "an empty file";
        } else if (ends_idx(w->e[i].path) && (uint64_t)st.st_size != w->e[i].size) {
            O2N_ERR("langpack: %s has 0x%lx bytes, the game's has 0x%lx: the pack was made for "
                    "another game version; it is not used",
                    w->e[i].path, (unsigned long)st.st_size, (unsigned long)w->e[i].size);
            refused = "another game version";
        } else if (n >= LANGPACK_MAX) {
            O2N_ERR("langpack: more than %u files; the pack is not used", LANGPACK_MAX);
            refused = "too many files";
        } else {
            w->lp[i] = 1;
            size[i] = (uint64_t)st.st_size;
            n++;
        }
    }
    if (refused || n == 0) {
        if (!refused) {
            O2N_ERR("langpack: %s has no file the game has (copy the contents of the pack's "
                    "romfs folder there); the game's own files are served",
                    lp);
        }
        free(size);
        free(w->lp);
        w->lp = NULL;
        return 0;
    }
    for (uint32_t i = 0; i < w->n; i++) {
        if (w->lp[i]) {
            O2N_INFO("langpack: %s from the pack (0x%lx bytes; the game's 0x%lx)", w->e[i].path,
                     (unsigned long)size[i], (unsigned long)w->e[i].size);
            w->e[i].size = size[i];
            w->nparts[i] = 0;
        }
    }
    free(size);
    return n;
}

/* Opens the pack's files and points their entries' handles at them, then
   checks the first one of CHECK_BYTES against stdio. */
static bool langpack_open(FsFileSystem *sd, const char *lp, const Walk *w)
{
    const char *dev = "sdmc:";
    bool checked = false;
    for (uint32_t i = 0; i < w->n; i++) {
        if (!w->lp[i]) {
            continue;
        }
        char path[FS_MAX_PATH];
        int pl = snprintf(path, sizeof(path), "%s/%s", lp + strlen(dev), w->e[i].path);
        FsFile *f = &g_lp_files[g_lp_open];
        s64 size = 0;
        Result rc = pl > 0 && (size_t)pl < sizeof(path) ? fsFsOpenFile(sd, path, FsOpenMode_Read, f)
                                                        : MAKERESULT(Module_Libnx, LibnxError_BadInput);
        if (R_SUCCEEDED(rc)) {
            g_lp_open++;
            rc = fsFileGetSize(f, &size);
        }
        if (R_FAILED(rc) || (uint64_t)size != w->e[i].size) {
            O2N_ERR("langpack: open %s: 0x%x, 0x%lx bytes; not served", path, rc,
                    (unsigned long)size);
            return false;
        }
        g_handles[i] = (O2nRomfsHandle){.session = f->s.session, .object = f->s.object_id};
        if (g_lazy) {
            g_lazy[i].lazy = 0;
        }
        if (!checked && w->e[i].size >= CHECK_BYTES) {
            checked = true;
            uint8_t raw[CHECK_BYTES], want[CHECK_BYTES];
            char full[O2N_PATH_MAX + O2N_ROMFS_PATH_MAX + 2];
            snprintf(full, sizeof(full), "%s/%s", lp, w->e[i].path);
            FILE *sf = fopen(full, "rb");
            bool have = sf && fread(want, 1, CHECK_BYTES, sf) == CHECK_BYTES;
            if (sf) {
                fclose(sf);
            }
            uint64_t got = 0;
            uint32_t rrc = o2n_romfs_file_read(&g_handles[i], 0, (uint64_t)(uintptr_t)raw,
                                               CHECK_BYTES, &got);
            bool same = have && rrc == 0 && got == CHECK_BYTES && memcmp(raw, want, CHECK_BYTES) == 0;
            O2N_INFO("langpack: raw read check on %s: result 0x%x, %s", w->e[i].path, rrc,
                     same ? "same as stdio" : "DIFFERENT from stdio");
            if (!same) {
                return false;
            }
        }
    }
    return true;
}

static void langpack_close(void)
{
    for (uint32_t k = 0; k < g_lp_open; k++) {
        fsFileClose(&g_lp_files[k]);
    }
    g_lp_open = 0;
}

/* What the game is served: a listing of the folder, or the index of the packed
   RomFS beside it. *packed: which of them. False, with a line in the log,
   if neither can be read; w and *bases may hold something then too. */
static bool listing_make(const char *dir, const char *pack, Walk *w, bool *packed,
                         uint64_t **bases, O2nRomfsPackIndex *ix) {
    char index[O2N_PATH_MAX + 48];
    struct stat st;
    snprintf(index, sizeof(index), "%s/%s", pack, O2N_ROMFS_PACK_INDEX);
    *packed = stat(index, &st) == 0;
    if (*packed)
        return pack_read(index, w, bases, ix);

    w->nparts = calloc(ROMFS_MAX_ENTRIES, sizeof(*w->nparts));
    w->e = calloc(ROMFS_MAX_ENTRIES, sizeof(*w->e));
    if (w->nparts == NULL || w->e == NULL) {
        O2N_ERR("romfs: no memory to list the files; not served");
        return false;
    }
    if (walk(w, dir, ""))
        return true;
    if (w->full)
        O2N_ERR("romfs: more than %u files and folders; not served "
                "(a packed RomFS has no such limit: scripts/sdftp.py push-romfs --pack)",
                ROMFS_MAX_ENTRIES);
    return false;
}

/* Opens the files of a RomFS that is not packed, up to O2N_ROMFS_OPEN_AT_BOOT
   of them if the rest is opened at the first read (g_lazy); those of a
   language pack are langpack_open's. *opened counts file objects, *parts_open
   those in g_part_files, *later the files left for the first read. */
static bool files_open(FsFileSystem *sd, const char *root, const Walk *w, uint32_t *opened,
                       uint32_t *parts_open, uint32_t *later) {
    for (uint32_t i = 0; i < w->n; i++) {
        if (w->e[i].dir || (w->lp && w->lp[i]))
            continue;
        char path[FS_MAX_PATH];
        snprintf(path, sizeof(path), "%s/%s", root, w->e[i].path);
        if (w->nparts[i]) {
            if (!open_parts(sd, path, w, i, parts_open))
                return false;
            *opened += w->nparts[i];
        } else if (g_lazy && *opened >= O2N_ROMFS_OPEN_AT_BOOT) {
            g_lazy[i].lazy = 1u;
            ++*later;
        } else {
            FsFile *f = &g_files[i];
            const Result rc = fsFsOpenFile(sd, path, FsOpenMode_Read, f);
            if (R_FAILED(rc)) {
                O2N_ERR("romfs: %s does not open: 0x%x; not served", path, rc);
                return false;
            }
            g_handles[i].object = f->s.object_id;
            g_handles[i].session = f->s.session;
            if ((*opened)++ == 0u)
                O2N_INFO("romfs: file objects on session 0x%x (own handle %u), first object %u",
                         f->s.session, f->s.own_handle, f->s.object_id);
        }
    }
    return true;
}

/* Reads through the path the game's reads take, against stdio. */
static bool reads_check(FsFileSystem *sd, const char *dir, const char *pack, bool packed,
                        const Walk *w, const uint64_t *bases, const O2nRomfsPackIndex *ix) {
    if (!(packed ? pack_check(pack, w, bases, ix) : self_check(dir, w))) {
        O2N_ERR("romfs: what the game would read is not what stdio reads; not served");
        return false;
    }
    if (!g_lazy)
        return true;
    o2n_romfs_io_set_lazy(g_lazy, sd->s.session, sd->s.object_id, g_root);
    o2n_romfs_io_set(&g_img, g_handles, g_names, NULL);
    if (lazy_check(dir, w))
        return true;
    O2N_ERR("romfs: files cannot be opened at their first read; not served");
    return false;
}

/* Frees what *p points to and forgets it. */
#define DROP(p) (free(p), (p) = NULL)

/* Takes everything back: no read may find a table that goes, so those of
   romfs_io.c are cleared first. */
static void start_undo(const Walk *w, bool packed, uint32_t parts_open) {
    o2n_romfs_io_set(NULL, NULL, NULL, NULL);
    o2n_romfs_io_set_lazy(NULL, 0u, 0u, NULL);
    DROP(g_fstat);
    DROP(g_names);
    DROP(g_root);
    DROP(g_lazy);
    for (uint32_t i = 0; g_files && !packed && i < w->n; i++) {
        if (!w->e[i].dir && serviceIsActive(&g_files[i].s))
            fsFileClose(&g_files[i]);
    }
    langpack_close();
    for (uint32_t k = 0; g_part_files && k < parts_open; k++)
        fsFileClose(&g_part_files[k]);
    DROP(g_part_sizes);
    DROP(g_part_handles);
    DROP(g_part_files);
    DROP(g_handles);
    DROP(g_files);
    o2n_romfs_free(&g_img);
}

bool o2n_romfs_start(const char *dir, const char *const *hide, uint32_t nhide,
                     const char *langpack) {
    if (!dir || !dir[0]) {
        O2N_INFO("romfs: the dump has no romfs folder; fsp-srv 200 goes to the service");
        return false;
    }
    if (strncmp(dir, "sdmc:", 5) != 0) {
        O2N_ERR("romfs: only a folder on the SD card can be served, not %s", dir);
        return false;
    }
    const u64 t0 = armGetSystemTick();

    Walk w = {.hide = hide, .nhide = nhide > O2N_ROMFS_HIDE_MAX ? O2N_ROMFS_HIDE_MAX : nhide};
    O2nRomfsPackIndex ix = {0};
    uint64_t *bases = NULL; /* packed: where each entry's bytes begin */
    bool packed;
    char pack[O2N_PATH_MAX + 16];
    snprintf(pack, sizeof(pack), "%s%s", dir, O2N_ROMFS_PACK_SUFFIX);
    if (!listing_make(dir, pack, &w, &packed, &bases, &ix)) {
        free_walk(&w);
        free(bases);
        return false;
    }
    for (uint32_t i = 0; i < w.nhide; i++) {
        if (!w.hit[i])
            O2N_ERR("romfs: romfs_hide %s matches nothing in %s",
                    w.hide[i], packed ? pack : dir);
    }

    char lp[O2N_PATH_MAX];
    langpack_dir(langpack, lp, sizeof(lp));
    const uint32_t lp_files = langpack_scan(&w, lp);

    char err[160];
    if (o2n_romfs_build(w.e, w.n, &g_img, err, sizeof(err)) != 0) {
        O2N_ERR("romfs: no image of these files: %s; not served", err);
        free_walk(&w);
        free(bases);
        return false;
    }

    FsFileSystem *sd = fsdevGetDeviceFileSystem("sdmc");
    uint32_t cap = w.n ? w.n : 1u;
    uint32_t np = packed ? ix.parts : (w.parts ? w.parts : 1u);
    g_handles = calloc(cap, sizeof(*g_handles));
    g_files = calloc((w.n && !packed) ? w.n : 1u, sizeof(*g_files));
    g_part_files = calloc(np, sizeof(*g_part_files));
    g_part_handles = calloc(np, sizeof(*g_part_handles));
    g_part_sizes = calloc(np, sizeof(*g_part_sizes));

    uint32_t want = 0;
    if (!packed) {
        for (uint32_t i = 0; i < w.n; i++) {
            if (!w.e[i].dir && !(w.lp && w.lp[i]))
                want += w.nparts[i] ? w.nparts[i] : 1u;
        }
    }
    bool lazy = (want > O2N_ROMFS_OPEN_AT_BOOT);
    if (lazy) {
        g_lazy = calloc(cap, sizeof(*g_lazy));
        g_root = strdup(dir + 5);
    }

    g_fstat = calloc(cap, sizeof(*g_fstat));
    g_names = calloc(cap, sizeof(*g_names));
    const bool names = g_names && g_fstat;
    for (uint32_t i = 0; names && i < w.n; i++)
        g_names[i] = w.e[i].path;
    if (!names) {
        DROP(g_fstat);
        DROP(g_names);
        if (!lazy)
            O2N_ERR("romfs: no memory to log reads file by file; only their sum is logged");
    }

    const bool memory = g_handles && g_files && g_part_files && g_part_handles && g_part_sizes &&
                        (!lazy || (g_lazy && g_root && g_names));
    bool ok = sd && memory;
    if (!ok) {
        O2N_ERR("romfs: %s; not served", sd ? "out of memory" : "no SD card file system");
    } else if (lazy && sd->s.object_id == 0u) {
        O2N_ERR("romfs: of %u files %u can be open, and the SD card's session is not a domain, "
                "which opening the others later needs; not served",
                want, O2N_ROMFS_OPEN_AT_BOOT);
        ok = false;
    }

    uint32_t parts_open = 0, opened = 0, later = 0;
    if (ok && packed) {
        ok = pack_open(sd, pack + 5, &ix, &w, bases, &parts_open);
        opened = parts_open;
    } else if (ok) {
        ok = files_open(sd, dir + 5, &w, &opened, &parts_open, &later);
    }

    if (ok && lp_files) {
        ok = langpack_open(sd, lp, &w);
        if (ok)
            O2N_INFO("langpack: %u files served from %s in place of the game's", lp_files, lp);
    }
    ok = ok && reads_check(sd, dir, pack, packed, &w, bases, &ix);
    if (!ok)
        start_undo(&w, packed, parts_open);
    for (uint32_t i = 0; ok && g_names && i < w.n; i++)
        w.e[i].path = NULL; /* the names stay, for the log */
    free_walk(&w);
    free(bases);
    if (!ok)
        return false;

    g_storage.slot = 0u;
    g_storage.read = o2n_romfs_io_read_slot;
    g_storage.size = g_img.size;
    o2n_romfs_io_set(&g_img, g_handles, g_names, g_fstat);
    o2n_ipc_set_rom_storage(&g_storage);

    char more[96];
    more[0] = '\0';
    if (later) {
        snprintf(more, sizeof(more),
                 " (%u more opened at their first read, at most %u at once)",
                 later, O2N_ROMFS_LAZY_OPEN);
    } else if (packed) {
        snprintf(more, sizeof(more),
                 " (the data parts of the packed RomFS in %s%s)",
                 "romfs", O2N_ROMFS_PACK_SUFFIX);
    }
    O2N_INFO("romfs: %u files, %u directories, image 0x%lx bytes (metadata 0x%x at 0x%lx), %u files open%s, %lu ms; served for fsp-srv 200",
             g_img.file_count, g_img.dir_count, (unsigned long)g_img.size,
             g_img.meta_size, (unsigned long)g_img.meta_offset, opened, more,
             (unsigned long)(armTicksToNs(armGetSystemTick() - t0) / 1000000ull));
    return true;
}

static const O2nRomfsFile *file_of_entry(uint32_t e) {
    for (uint32_t i = 0; i < g_img.file_count; i++) {
        if (g_img.files[i].entry == e)
            return &g_img.files[i];
    }
    return NULL;
}

static bool overlay_check(const O2nRovlEntry *r, uint32_t e, uint8_t *buf) {
    const O2nRomfsFile *f = file_of_entry(e);
    if (!f || f->size != r->file_size) {
        O2N_ERR("romfs: %s: %s is 0x%lx bytes, the pack was made for 0x%lx; its range at +0x%lx is left out",
                O2N_ROVL_NAME, r->path, (unsigned long)(f ? f->size : 0u),
                (unsigned long)r->file_size, (unsigned long)r->offset);
        return false;
    }
    const uint64_t n = r->length > O2N_ROVL_CHECK ? O2N_ROVL_CHECK : r->length;
    const uint32_t rc = o2n_romfs_io_read_file(e, r->offset, (uint64_t)(uintptr_t)buf, n);
    if (rc != 0u || o2n_fnv64(O2N_FNV64_INIT, buf, (size_t)n) != r->check) {
        O2N_ERR("romfs: %s: the bytes of %s at +0x%lx are not the ones the pack was made over (read 0x%x); the range is left out",
                O2N_ROVL_NAME, r->path, (unsigned long)r->offset, rc);
        return false;
    }
    return true;
}

void o2n_romfs_overlay_start(const char *path) {
    if (!g_handles || !g_names || strncmp(path, "sdmc:", 5) != 0)
        return;
    FsFileSystem *sd = fsdevGetDeviceFileSystem("sdmc");
    struct stat st;
    if (!sd || stat(path, &st) != 0)
        return;
    s64 size = 0;
    Result rc = fsFsOpenFile(sd, path + 5, FsOpenMode_Read, &g_ovl_file);
    if (R_SUCCEEDED(rc))
        rc = fsFileGetSize(&g_ovl_file, &size);
    if (R_FAILED(rc)) {
        O2N_ERR("romfs: %s does not open: 0x%x; it replaces nothing", path, rc);
        return;
    }
    size_t max_tab = O2N_ROVL_HEADER + (size_t)O2N_ROVL_MAX * O2N_ROVL_ENTRY;
    size_t tab = (uint64_t)size < max_tab ? (size_t)size : max_tab;
    uint8_t *buf = malloc(tab > O2N_ROVL_CHECK ? tab : O2N_ROVL_CHECK);
    O2nRovlEntry *ents = calloc(O2N_ROVL_MAX, sizeof(*ents));
    g_ovl = calloc(O2N_ROVL_MAX, sizeof(*g_ovl));

    u64 got = 0;
    char err[160] = "cannot read its entry table";
    const bool read = buf && ents && g_ovl &&
                      R_SUCCEEDED(fsFileRead(&g_ovl_file, 0, buf, tab, FsReadOption_None, &got)) &&
                      got == tab;
    const int n = read ? o2n_rovl_parse(buf, tab, (uint64_t)size, ents, O2N_ROVL_MAX, err,
                                        sizeof(err))
                       : -1;

    uint64_t bytes = 0;
    uint32_t last = UINT32_MAX, files = 0, kept = 0;
    for (int i = 0; i < n; i++) {
        uint32_t k = 0;
        for (; k < g_img.file_count; k++) {
            const char *name = g_names[g_img.files[k].entry];
            if (name && strcmp(name, ents[i].path) == 0)
                break;
        }
        if (k == g_img.file_count) {
            O2N_ERR("romfs: %s names %s, which the RomFS does not have; left out",
                    O2N_ROVL_NAME, ents[i].path);
            continue;
        }
        const uint32_t e = g_img.files[k].entry;
        if (!overlay_check(&ents[i], e, buf))
            continue;
        O2nRovl v = {e, ents[i].offset, ents[i].length, ents[i].data};
        uint32_t j = kept;
        while (j > 0u && (g_ovl[j - 1u].entry > v.entry ||
                          (g_ovl[j - 1u].entry == v.entry && g_ovl[j - 1u].offset > v.offset))) {
            g_ovl[j] = g_ovl[j - 1u];
            j--;
        }
        g_ovl[j] = v;
        kept++;
        if (e != last) {
            files++;
            last = e;
        }
        bytes += ents[i].length;
    }
    free(ents);
    free(buf);
    if (n < 0)
        O2N_ERR("romfs: %s: %s; the game's own bytes are served", path, err);
    if (kept == 0u) {
        DROP(g_ovl);
        fsFileClose(&g_ovl_file);
        return;
    }
    const O2nRomfsHandle from = {.object = g_ovl_file.s.object_id,
                                 .session = g_ovl_file.s.session};
    o2n_romfs_io_set_overlay(g_ovl, kept, &from);
    O2N_INFO("romfs: %s: %u of %d ranges over %u file(s) are served from it (0x%lx bytes of the files)",
             O2N_ROVL_NAME, kept, n, files, (unsigned long)bytes);
}

static bool parse_hex16(const char *s, uint64_t *out) {
    if (!s || strlen(s) != 16u)
        return false;
    uint64_t v = 0;
    for (int i = 0; i < 16; i++) {
        char c = s[i];
        uint64_t d;
        if (c >= '0' && c <= '9')
            d = (uint64_t)(c - '0');
        else if (c >= 'a' && c <= 'f')
            d = (uint64_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F')
            d = (uint64_t)(c - 'A' + 10);
        else
            return false;
        v = (v << 4) | d;
    }
    *out = v;
    return true;
}

bool o2n_aoc_start(const char *aoc_dir, uint64_t program_id) {
    if (!aoc_dir || !aoc_dir[0] || !program_id)
        return false;
    uint64_t base_id = program_id + 0x1000ull;
    o2n_ipc_set_aoc_info(program_id, base_id);

    DIR *d = opendir(aoc_dir);
    if (!d)
        return false;

    uint64_t ids[O2N_IPC_AOC_MAX];
    char dirs[O2N_IPC_AOC_MAX][O2N_PATH_MAX];
    uint32_t n = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL && n < O2N_IPC_AOC_MAX) {
        uint64_t id = 0;
        if (!parse_hex16(de->d_name, &id) || (id & ~0xFFFull) != base_id)
            continue;
        char sub[O2N_PATH_MAX];
        int sl = snprintf(sub, sizeof(sub), "%s/%s/romfs", aoc_dir, de->d_name);
        struct stat st;
        if (sl < 0 || (size_t)sl >= sizeof(sub) || stat(sub, &st) != 0 || !S_ISDIR(st.st_mode))
            continue;
        uint32_t j = n;
        while (j > 0u && ids[j - 1u] > id) {
            ids[j] = ids[j - 1u];
            memcpy(dirs[j], dirs[j - 1u], sizeof(dirs[j]));
            j--;
        }
        ids[j] = id;
        memcpy(dirs[j], sub, sizeof(dirs[j]));
        n++;
    }
    closedir(d);
    if (n == 0u)
        return false;

    FsFileSystem *sd = fsdevGetDeviceFileSystem("sdmc");
    if (!sd) {
        O2N_ERR("aoc: no SD card file system; add-ons not served");
        return false;
    }

    for (uint32_t k = 0; k < n && g_aoc_count < O2N_IPC_AOC_MAX; k++) {
        if (strncmp(dirs[k], "sdmc:", 5) != 0)
            continue;
        Walk w = {0};
        w.e = calloc(ROMFS_MAX_ENTRIES, sizeof(*w.e));
        w.nparts = calloc(ROMFS_MAX_ENTRIES, sizeof(*w.nparts));
        if (!w.e || !w.nparts || !walk(&w, dirs[k], "")) {
            free_walk(&w);
            continue;
        }
        AocMount *m = &g_aoc[g_aoc_count];
        memset(m, 0, sizeof(*m));
        m->id = ids[k];
        char err[160];
        if (o2n_romfs_build(w.e, w.n, &m->img, err, sizeof(err)) != 0) {
            O2N_ERR("aoc: %016lx: %s; skipped", (unsigned long)ids[k], err);
            free_walk(&w);
            continue;
        }
        uint32_t cap = w.n ? w.n : 1u;
        uint32_t np = w.parts ? w.parts : 1u;
        m->handles = calloc(cap, sizeof(*m->handles));
        m->files = calloc(cap, sizeof(*m->files));
        m->pfiles = calloc(np, sizeof(*m->pfiles));
        m->phandles = calloc(np, sizeof(*m->phandles));
        m->psizes = calloc(np, sizeof(*m->psizes));
        bool ok = m->handles && m->files && m->pfiles && m->phandles && m->psizes;
        uint32_t parts_open = 0;
        if (ok) {
            for (uint32_t i = 0; i < w.n; i++) {
                if (w.e[i].dir)
                    continue;
                char path[FS_MAX_PATH];
                snprintf(path, sizeof(path), "%s/%s", dirs[k] + 5, w.e[i].path);
                if (w.nparts[i]) {
                    if (!open_parts_into(sd, path, &w, i, m->handles, m->pfiles,
                                         m->phandles, m->psizes, &parts_open)) {
                        ok = false;
                        break;
                    }
                    continue;
                }
                Result rc = fsFsOpenFile(sd, path, FsOpenMode_Read, &m->files[i]);
                if (R_FAILED(rc)) {
                    O2N_ERR("aoc: open %s: 0x%x; skipped", path, rc);
                    ok = false;
                    break;
                }
                m->handles[i].session = m->files[i].s.session;
                m->handles[i].object = m->files[i].s.object_id;
            }
        }
        uint32_t wn = w.n;
        free_walk(&w);
        if (!ok) {
            if (m->files) {
                for (uint32_t i = 0; i < wn; i++) {
                    if (serviceIsActive(&m->files[i].s))
                        fsFileClose(&m->files[i]);
                }
            }
            if (m->pfiles) {
                for (uint32_t i = 0; i < parts_open; i++)
                    fsFileClose(&m->pfiles[i]);
            }
            free(m->handles);
            free(m->files);
            free(m->pfiles);
            free(m->phandles);
            free(m->psizes);
            o2n_romfs_free(&m->img);
            continue;
        }
        uint32_t slot = g_aoc_count + 1u;
        o2n_romfs_io_set_slot(slot, &m->img, m->handles);
        m->storage.size = m->img.size;
        m->storage.read = o2n_romfs_io_read_slot;
        m->storage.slot = slot;
        o2n_ipc_add_aoc(ids[k], &m->storage);
        O2N_INFO("aoc: mounted %016lx (%u file(s), 0x%lx bytes) for aoc:u + fsp-srv 202",
                 (unsigned long)ids[k], m->img.file_count, (unsigned long)m->img.size);
        g_aoc_count++;
    }
    return g_aoc_count > 0u;
}
