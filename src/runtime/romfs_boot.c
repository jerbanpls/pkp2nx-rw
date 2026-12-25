/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Puts the game's RomFS and those of its add-ons together at boot: an image of
   the files that romfs_list.c finds, each of them opened, and the ways to read
   them tried. From then on romfs_io.c serves the reads. Whatever fails, a
   RomFS is served whole or not at all. */

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <switch.h>

#include "o2n/ipc.h"
#include "o2n/log.h"
#include "o2n/romfs_io.h"
#include "o2n/util.h"
#include "romfs_list.h"

#define UL(x) ((unsigned long)(x))
#define DEV "sdmc:" /* stdio's name of the card; fsFs functions take paths without it */
#define DEV_LEN (sizeof(DEV) - 1u)
#define CHECK_BYTES 64u
#define OPEN_AT_BOOT 256u /* so many files; the others are opened when they are read */

/* Frees what *p points to and forgets it. */
#define DROP(p) (free(p), (p) = NULL)

/* An image and the open files behind it. romfs_io.c has pointers into it. */
typedef struct {
    O2nRomfsImage img;
    O2nRomfsSource *source;  /* by entry */
    FsFile *files;           /* by entry; NULL: all are in parts */
    uint32_t entries;        /* of files */
    uint32_t opened;         /* files and parts */
    struct {                 /* the parts of all files that are in parts, or of the pack */
        O2nCardFile *at;
        FsFile *files;
        uint64_t *sizes;
        uint32_t open;
    } part;
    O2nIpcRomStorage storage;
} Mount;

/* The game's, and what only it has. */
static Mount g_game;
static O2nRomfsNote *g_note; /* NULL: no memory */
static O2nRomfsLate *g_late; /* NULL: all files are open */
static char *g_root;         /* the romfs folder, for files opened late; else NULL */
static FsFile g_langpack[ROMFS_LANGPACK_FILES];
static uint32_t g_langpack_open;
static O2nRovl *g_overlay;
static FsFile g_overlay_file;

static Mount g_add_on[O2N_IPC_AOC_MAX];
static uint32_t g_add_ons;

static bool on_card(const char *path) {
    return strncmp(path, DEV, DEV_LEN) == 0;
}

static bool is_folder(const char *path) {
    struct stat found;
    return !stat(path, &found) && S_ISDIR(found.st_mode);
}

/* --- mounts ---------------------------------------------------------------------------- */

static bool mount_image(Mount *m, const O2nRomfsList *list, const char *what) {
    char why[160];
    if (o2n_romfs_build(list->e, list->n, &m->img, why, sizeof(why)) == 0)
        return true;
    O2N_ERR("%s: no image of these files: %s; not served", what, why);
    return false;
}

static bool mount_tables(Mount *m, const O2nRomfsList *list) {
    const uint32_t parts = list->packed ? list->pack.parts : list->parts;
    m->entries = list->packed ? 0u : list->n;
    m->source = calloc(list->n + 1u, sizeof(*m->source));
    m->files = calloc(m->entries + 1u, sizeof(*m->files));
    m->part.at = calloc(parts + 1u, sizeof(*m->part.at));
    m->part.files = calloc(parts + 1u, sizeof(*m->part.files));
    m->part.sizes = calloc(parts + 1u, sizeof(*m->part.sizes));
    return m->source && m->files && m->part.at && m->part.files && m->part.sizes;
}

/* Closes and frees all of it. No read may find it any more. */
static void mount_drop(Mount *m) {
    for (uint32_t i = 0; m->files && i < m->entries; i++) {
        if (serviceIsActive(&m->files[i].s))
            fsFileClose(&m->files[i]);
    }
    for (uint32_t k = 0; k < m->part.open; k++)
        fsFileClose(&m->part.files[k]);
    free(m->source);
    free(m->files);
    free(m->part.at);
    free(m->part.files);
    free(m->part.sizes);
    o2n_romfs_free(&m->img);
    *m = (Mount){0};
}

/* The game's reads of it go to a slot of romfs_io.c. */
static const O2nIpcRomStorage *mount_storage(Mount *m, uint32_t slot) {
    m->storage = (O2nIpcRomStorage){
        .size = m->img.size, .read = o2n_romfs_io_read_slot, .slot = slot};
    return &m->storage;
}

/* Opens dir/name of the card; path: room for its name, for the log. */
static Result open_file(FsFileSystem *sd, const char *dir, const char *name, char path[FS_MAX_PATH],
                        FsFile *f, O2nCardFile *at) {
    if ((size_t)snprintf(path, FS_MAX_PATH, "%s/%s", dir, name) >= FS_MAX_PATH)
        return MAKERESULT(Module_Libnx, LibnxError_BadInput);
    const Result rc = fsFsOpenFile(sd, path, FsOpenMode_Read, f);
    if (R_SUCCEEDED(rc))
        *at = (O2nCardFile){f->s.session, f->s.object_id};
    return rc;
}

/* The same, and its size. *open counts it if it has to be closed again, also if
   the size cannot be told: that is a failure, too, with size 0. */
static Result open_sized(FsFileSystem *sd, const char *dir, const char *name,
                         char path[FS_MAX_PATH], FsFile *f, O2nCardFile *at, uint32_t *open,
                         uint64_t *size) {
    s64 bytes = 0;
    Result rc = open_file(sd, dir, name, path, f, at);
    if (R_SUCCEEDED(rc)) {
        ++*open;
        rc = fsFileGetSize(f, &bytes);
    }
    *size = (uint64_t)bytes;
    return rc;
}

/* The mount's next part: number k in dir. */
static Result open_part(Mount *m, FsFileSystem *sd, const char *dir, uint32_t k,
                        char path[FS_MAX_PATH], uint64_t *size) {
    const uint32_t i = m->part.open;
    char number[12];
    snprintf(number, sizeof(number), "%u", k);
    const Result rc = open_sized(sd, dir, number, path, &m->part.files[i], &m->part.at[i],
                                 &m->part.open, size);
    m->part.sizes[i] = *size;
    m->opened += m->part.open - i;
    return rc;
}

/* Entry i, whose parts are the next `parts` of the mount. */
static bool open_in_parts(Mount *m, FsFileSystem *sd, const char *root, const O2nRomfsEntry *e,
                          uint32_t i, uint32_t parts) {
    const uint32_t first = m->part.open;
    char dir[ROMFS_CARD_PATH + sizeof(O2N_ROMFS_PARTS_SUFFIX)], path[FS_MAX_PATH];
    uint64_t total = 0, size;
    snprintf(dir, sizeof(dir), "%s/%s%s", root, e->path, O2N_ROMFS_PARTS_SUFFIX);
    for (uint32_t k = 0; k < parts; k++, total += size) {
        const Result rc = open_part(m, sd, dir, k, path, &size);
        if (R_FAILED(rc)) {
            O2N_ERR("romfs: part %s does not open: 0x%x; not served", path, rc);
            return false;
        }
    }
    if (total != e->size) {
        O2N_ERR("romfs: %s/%s changed while it was opened: its parts had 0x%lx bytes and have "
                "0x%lx now; not served",
                root, e->path, UL(e->size), UL(total));
        return false;
    }
    m->source[i].parts.file = &m->part.at[first];
    m->source[i].parts.size = &m->part.sizes[first];
    m->source[i].parts.count = parts;
    return true;
}

/* Every file is a stretch of the parts put end to end, but for those of the
   language pack, which are not opened here. */
static bool open_pack(Mount *m, FsFileSystem *sd, const char *dir, const O2nRomfsList *list) {
    const O2nRomfsPack *const ix = &list->pack;
    for (uint32_t k = 0; k < ix->parts; k++) {
        char path[FS_MAX_PATH];
        uint64_t size;
        const Result rc = open_part(m, sd, dir, k, path, &size);
        if (R_FAILED(rc) || size != ix->sizes[k]) {
            O2N_ERR("romfs: data part %s: 0x%x, 0x%lx bytes, the index says 0x%lx; not served",
                    path, rc, UL(size), UL(ix->sizes[k]));
            return false;
        }
    }
    for (uint32_t i = 0; i < list->n; i++) {
        if (!list->e[i].dir && list->stored[i] != ROMFS_LANGPACK)
            m->source[i] = (O2nRomfsSource){
                .parts = {m->part.at, m->part.sizes, ix->parts, list->base[i]}};
    }
    return true;
}

/* The files of a folder, or only the first OPEN_AT_BOOT if late. Returns how
   many were left out, -1 if a file does not open. Those of the language pack
   are not opened here. */
static int open_folder(Mount *m, FsFileSystem *sd, const char *root, const O2nRomfsList *list,
                       bool late) {
    int left = 0;
    for (uint32_t i = 0; i < list->n; i++) {
        const O2nRomfsEntry *const e = &list->e[i];
        const uint32_t stored = list->stored[i];
        if (e->dir || stored == ROMFS_LANGPACK)
            continue;
        if (stored != ROMFS_ONE_FILE) {
            if (!open_in_parts(m, sd, root, e, i, stored))
                return -1;
            continue;
        }
        if (late && m->opened >= OPEN_AT_BOOT) {
            left++;
            continue;
        }
        char path[FS_MAX_PATH];
        const FsFile *const f = &m->files[i];
        const Result rc = open_file(sd, root, e->path, path, &m->files[i], &m->source[i].own);
        if (R_FAILED(rc)) {
            O2N_ERR("romfs: %s does not open: 0x%x; not served", path, rc);
            return -1;
        }
        if (m->opened++ == 0u && m == &g_game)
            O2N_INFO("romfs: %s is open: session 0x%x (own handle: %u), object %u", path,
                     f->s.session, f->s.own_handle, f->s.object_id);
    }
    return left;
}

/* --- the ways to read, tried before the game may use them ------------------------------------ */

/* The first bytes of a file that the game's way gives must be those that stdio
   reads there. */
static uint8_t g_want[CHECK_BYTES], g_got[CHECK_BYTES];

/* g_want: what stdio reads at `at` of dir/name; false if it is not all there. */
static bool want_from(const char *dir, const char *name, uint64_t at) {
    char path[ROMFS_CARD_PATH];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    FILE *const f = fopen(path, "rb");
    if (!f)
        return false;
    const bool all = fseek(f, (long)at, SEEK_SET) == 0 && fread(g_want, CHECK_BYTES, 1, f) == 1;
    fclose(f);
    return all;
}

static bool got_it(void) {
    return memcmp(g_got, g_want, CHECK_BYTES) == 0;
}

static const char *verdict(bool same) {
    return same ? "same as stdio" : "DIFFERENT from stdio";
}

/* An open file, read by itself. */
static bool raw_check(const O2nCardFile *f, const char *dir, const char *name, uint32_t *rc,
                      uint64_t *got) {
    const bool have = want_from(dir, name, 0);
    memset(g_got, 0, sizeof(g_got));
    *got = 0;
    *rc = o2n_card_read(f, 0, (uintptr_t)g_got, CHECK_BYTES, got);
    return have && *rc == 0u && *got == CHECK_BYTES && got_it();
}

/* Read by the entry's number, as the reads of the image do. */
static uint32_t entry_read(uint32_t entry, uint64_t size) {
    memset(g_got, 0, sizeof(g_got)); /* nothing left of the read before */
    return o2n_romfs_io_probe(entry, 0, g_got, size < CHECK_BYTES ? size : CHECK_BYTES);
}

/* The first file from i on that is large enough to check and is opened late, or
   is a plain open one; list->n: there is none. */
static uint32_t check_pick(const O2nRomfsList *list, uint32_t i, bool late) {
    while (i < list->n &&
           (list->e[i].dir || list->e[i].size < CHECK_BYTES || list->stored[i] != ROMFS_ONE_FILE ||
            o2n_romfs_is_open(&g_game.source[i]) == late))
        i++;
    return i;
}

static bool check_folder(const char *dir, const O2nRomfsList *list) {
    const uint32_t i = check_pick(list, 0, false);
    if (i == list->n) {
        O2N_INFO("romfs: raw read check left out: no whole file has %u bytes", CHECK_BYTES);
        return true;
    }
    uint32_t rc;
    uint64_t got;
    const bool same = raw_check(&g_game.source[i].own, dir, list->e[i].path, &rc, &got);
    O2N_INFO("romfs: raw read check on %s: result 0x%x, %lu bytes, %s", list->e[i].path, rc,
             UL(got), verdict(same));
    return same;
}

/* A file whose first bytes are all in one part, which stdio can read. */
static bool check_pack(const char *pack, const O2nRomfsList *list) {
    uint32_t i = 0;
    O2nRomfsPartSpot at = {0};
    while ((i = check_pick(list, i, false)) < list->n &&
           !(o2n_romfs_part_at(list->pack.sizes, list->pack.parts, list->base[i], &at) &&
             at.left >= CHECK_BYTES))
        i++;
    if (i == list->n) {
        O2N_INFO("romfs: packed read check left out: no file has its first %u bytes in one part", CHECK_BYTES);
        return true;
    }
    char number[12];
    snprintf(number, sizeof(number), "%u", at.part);
    const bool have = want_from(pack, number, at.offset);
    const uint32_t rc = entry_read(i, CHECK_BYTES);
    const bool same = have && rc == 0u && got_it();
    O2N_INFO("romfs: packed read check: %s, from 0x%lx of part %u: result 0x%x, %s",
             list->e[i].path, UL(at.offset), at.part, rc, verdict(same));
    return same;
}

/* More files are read than may be open at once, so that the first ones are
   closed for the last; then the first must open again. */
#define SWEEP_FILES (O2N_ROMFS_LATE_OPEN + 2u)
static bool check_sweep(const O2nRomfsList *list, uint32_t first) {
    const uint32_t opens = g_o2n_romfs.late_opens, closes = g_o2n_romfs.late_closes;
    uint32_t read = 0, failed = 0;
    for (uint32_t i = first; i < list->n && read < SWEEP_FILES; i++) {
        const O2nRomfsEntry *const e = &list->e[i];
        if (!e->dir && e->size && !o2n_romfs_is_open(&g_game.source[i])) {
            failed += entry_read(i, e->size) != 0u;
            read++;
        }
    }
    const uint32_t rc = entry_read(first, CHECK_BYTES);
    const bool same = rc == 0u && got_it();
    const uint32_t opened = g_o2n_romfs.late_opens - opens;
    const uint32_t closed = g_o2n_romfs.late_closes - closes;
    for (uint32_t i = 0; i < list->n; i++) /* the game starts with none open */
        (void)o2n_romfs_io_late_close(i);
    O2N_INFO("romfs: closing for others, checked: %u files read (%u failed), %u opened, %u closed for others; "
             "the first read again: 0x%x, %s",
             read, failed, opened, closed, rc, verdict(same));
    return same && !failed && (read < SWEEP_FILES || closed >= 2u);
}

static bool check_late(const char *dir, const O2nRomfsList *list) {
    const uint32_t i = check_pick(list, 0, true);
    if (i == list->n) {
        O2N_INFO("romfs: no check of opening at the first read: no such file has %u bytes", CHECK_BYTES);
        return true;
    }
    uint32_t rc[2], object[2];
    bool same = want_from(dir, list->e[i].path, 0);
    for (uint32_t turn = 0; turn < 2u; turn++) {
        rc[turn] = entry_read(i, CHECK_BYTES);
        same = same && rc[turn] == 0u && got_it();
        object[turn] = o2n_romfs_io_late_close(i);
        same = same && object[turn]; /* it was read, and by opening it */
    }
    O2N_INFO("romfs: opening at the first read, checked on %s: object %u, read 0x%x, closed, read again 0x%x; %s",
             list->e[i].path, object[0], rc[0], rc[1], verdict(same));
    return same && check_sweep(list, i);
}

/* --- the language pack ------------------------------------------------------------------------- */

/* The folder to use: dir, or its own romfs folder if the pack was copied with
   that. False: there is none. */
static bool langpack_find(const char *dir, char out[O2N_PATH_MAX]) {
    if (!dir || !dir[0] || !is_folder(dir))
        return false;
    snprintf(out, O2N_PATH_MAX, "%s/romfs", dir);
    if (!is_folder(out))
        o2n_strlcpy(out, dir, O2N_PATH_MAX);
    return true;
}

/* Opens the pack's files in place of the game's, and checks the first one that
   is large enough. */
static bool langpack_open(FsFileSystem *sd, const char *dir, const O2nRomfsList *list) {
    bool checked = false;
    for (uint32_t i = 0; i < list->n; i++) {
        const O2nRomfsEntry *const e = &list->e[i];
        if (list->stored[i] != ROMFS_LANGPACK)
            continue;
        FsFile *const f = &g_langpack[g_langpack_open];
        char path[FS_MAX_PATH];
        uint64_t size;
        Result rc = open_sized(sd, dir + DEV_LEN, e->path, path, f, &g_game.source[i].own,
                               &g_langpack_open, &size);
        if (R_FAILED(rc) || size != e->size) {
            O2N_ERR("langpack: open %s: 0x%x, 0x%lx bytes; not served", path, rc, UL(size));
            return false;
        }
        if (checked || e->size < CHECK_BYTES)
            continue;
        checked = true;
        uint64_t got;
        const bool same = raw_check(&g_game.source[i].own, dir, e->path, &rc, &got);
        O2N_INFO("langpack: raw read check on %s: result 0x%x, %s", e->path, rc, verdict(same));
        if (!same)
            return false;
    }
    O2N_INFO("langpack: %u files served from %s in place of the game's", g_langpack_open, dir);
    return true;
}

/* --- the game's --------------------------------------------------------------------------------- */

/* What there is: the packed RomFS beside the folder, or else the folder. */
static bool game_list(const char *dir, const char *pack, O2nRomfsList *list) {
    char index[O2N_PATH_MAX + 48];
    struct stat st;
    snprintf(index, sizeof(index), "%s/%s", pack, O2N_ROMFS_PACK_INDEX);
    if (!(stat(index, &st) == 0 ? romfs_list_pack(list, index) : romfs_list_folder(list, dir)))
        return false;
    for (uint32_t i = 0; i < list->nhide; i++) {
        if (!list->hit[i])
            O2N_ERR("romfs: romfs_hide %s matches nothing in %s", list->hide[i],
                    list->packed ? pack : dir);
    }
    return true;
}

/* The tables for it. Files are opened late if there are more than may be open
   from the start. */
static bool game_tables(const O2nRomfsList *list, const FsFileSystem *sd, const char *dir) {
    uint32_t files = 0;
    for (uint32_t i = 0; i < list->n && !list->packed; i++) {
        if (!list->e[i].dir && list->stored[i] != ROMFS_LANGPACK)
            files += list->stored[i] == ROMFS_ONE_FILE ? 1u : list->stored[i];
    }
    const bool late = files > OPEN_AT_BOOT;
    bool ok = mount_tables(&g_game, list);
    if (late) {
        g_late = calloc(list->n, sizeof(*g_late));
        g_root = strdup(dir + DEV_LEN);
        ok = ok && g_late && g_root;
    }
    g_note = calloc(list->n + 1u, sizeof(*g_note));
    for (uint32_t i = 0; g_note && i < list->n; i++)
        g_note[i].name = list->e[i].path;
    if (!g_note) {
        if (!late)
            O2N_ERR("romfs: no memory to log reads file by file; only their sum is logged");
        ok = ok && !late; /* a late file is opened by its name */
    }
    if (!sd || !ok) {
        O2N_ERR("romfs: %s; not served", sd ? "no memory for the tables of open files" : "no SD card file system");
        return false;
    }
    if (late && sd->s.object_id == 0u) {
        O2N_ERR("romfs: of %u files %u can be open, and the SD card's session is not a domain, "
                "which opening the others later needs; not served",
                files, OPEN_AT_BOOT);
        return false;
    }
    return true;
}

/* Reads through the ways that the game's reads take, against stdio. */
static bool game_check(const O2nRomfsList *list, const char *dir, const char *pack) {
    if (!(list->packed ? check_pack(pack, list) : check_folder(dir, list))) {
        O2N_ERR("romfs: what the game would read is not what stdio reads; not served");
        return false;
    }
    if (g_late && !check_late(dir, list)) {
        O2N_ERR("romfs: files cannot be opened at their first read; not served");
        return false;
    }
    return true;
}

/* From here on romfs_io.c reads the game's files. */
static void game_serve(const FsFileSystem *sd) {
    const O2nRomfsFiles files = {.source = g_game.source,
                                 .note = g_note,
                                 .late = g_late,
                                 .card = {sd->s.session, sd->s.object_id},
                                 .folder = g_root};
    o2n_romfs_io_serve(0u, &g_game.img, &files);
}

/* The other way round than it was built: first the reader lets go of the tables. */
static void game_undo(void) {
    o2n_romfs_io_serve(0u, NULL, &(O2nRomfsFiles){0});
    DROP(g_note);
    DROP(g_root);
    DROP(g_late);
    while (g_langpack_open)
        fsFileClose(&g_langpack[--g_langpack_open]);
    mount_drop(&g_game);
}

/* late: how many files are not open yet. */
static void game_tell(bool packed, uint32_t late, uint64_t ms) {
    const O2nRomfsImage *const img = &g_game.img;
    char how[96] = {0};
    if (packed) {
        o2n_snprintf(how, sizeof(how), " (the data parts of the packed RomFS in romfs%s)",
                     O2N_ROMFS_PACK_SUFFIX);
    } else if (late) {
        o2n_snprintf(how, sizeof(how), " (%u more opened at their first read, at most %u at once)",
                     late, O2N_ROMFS_LATE_OPEN);
    }
    O2N_INFO("romfs: %u files, %u directories, image 0x%lx bytes (metadata 0x%x at 0x%lx), %u files open%s, %lu ms; served for fsp-srv 200",
             img->file_count, img->dir_count, UL(img->size), img->meta_size, UL(img->size - img->meta_size),
             g_game.opened, how, UL(ms));
}

/* Where the game's files are looked for. */
typedef struct {
    const char *dir, *pack;
    const char *lang; /* the language pack's folder; NULL: none */
} GameFolders;

/* *translated: files of the language pack were part of it, also if it failed. */
static bool game_try(const O2nRomfsBoot *b, const GameFolders *at, bool *translated) {
    const u64 from = armGetSystemTick();
    O2nRomfsList list = {.hide = b->hide,
                         .nhide = b->nhide < O2N_ROMFS_HIDE_MAX ? b->nhide : O2N_ROMFS_HIDE_MAX};
    bool ok = game_list(at->dir, at->pack, &list);
    *translated = ok && at->lang && romfs_list_langpack(&list, at->lang) != 0u;
    if (!ok || !mount_image(&g_game, &list, "romfs")) {
        romfs_list_free(&list);
        return false;
    }

    int later = 0;
    FsFileSystem *const sd = fsdevGetDeviceFileSystem("sdmc");
    ok = game_tables(&list, sd, at->dir);
    if (ok && list.packed)
        ok = open_pack(&g_game, sd, at->pack + DEV_LEN, &list);
    else if (ok)
        ok = (later = open_folder(&g_game, sd, at->dir + DEV_LEN, &list, g_late != NULL)) >= 0;
    ok = ok && (!*translated || langpack_open(sd, at->lang, &list));
    if (ok) {
        game_serve(sd);
        ok = game_check(&list, at->dir, at->pack);
    }
    if (!ok)
        game_undo();
    for (uint32_t i = 0; ok && g_note && i < list.n; i++)
        list.e[i].path = NULL; /* the names stay, for the log and files opened late */
    romfs_list_free(&list);
    if (ok) {
        o2n_ipc_serve_rom(mount_storage(&g_game, 0u));
        game_tell(list.packed, (uint32_t)later, armTicksToNs(armGetSystemTick() - from) / 1000000u);
    }
    return ok;
}

static bool game_start(const O2nRomfsBoot *b) {
    const char *const dir = b->dir;
    if (!dir || !dir[0]) {
        O2N_INFO("romfs: this dump has no romfs folder; the game gets no data");
        return false;
    }
    if (!on_card(dir)) {
        O2N_ERR("romfs: only a folder on the SD card can be served, not %s", dir);
        return false;
    }
    char pack[O2N_PATH_MAX + 16], lang[O2N_PATH_MAX];
    snprintf(pack, sizeof(pack), "%s%s", dir, O2N_ROMFS_PACK_SUFFIX);
    GameFolders at = {.dir = dir, .pack = pack};
    if (langpack_find(b->langpack, lang))
        at.lang = lang;
    bool translated;
    if (game_try(b, &at, &translated))
        return true;
    if (!translated)
        return false;
    /* The pack may be what failed: the game has files of its own. */
    O2N_ERR("langpack: not used, because of the error above; now with the game's own files");
    at.lang = NULL;
    return game_try(b, &at, &translated);
}

/* --- the overlay (movies.pack) ------------------------------------------------------------------- */

/* The game's file of that name; NULL: none. Only with g_note. */
static const O2nRomfsFile *file_by_name(const char *name) {
    for (uint32_t i = 0; i < g_game.img.file_count; i++) {
        const O2nRomfsFile *const f = &g_game.img.files[i];
        if (strcmp(g_note[f->entry].name, name) == 0)
            return f;
    }
    return NULL;
}

/* A range replaces only what the pack was made over: the size of the file and
   the first bytes there tell. */
static bool overlay_fits(const O2nRovlEntry *r, const O2nRomfsFile *f, uint8_t *buf) {
    if (f->size != r->file_size) {
        O2N_ERR("romfs: %s: %s is 0x%lx bytes, the pack was made for 0x%lx; its range at +0x%lx is left out",
                O2N_ROVL_NAME, r->path, UL(f->size), UL(r->file_size), UL(r->range.offset));
        return false;
    }
    const uint64_t at = r->range.offset, length = r->range.length;
    const size_t n = length < O2N_ROVL_CHECK ? (size_t)length : O2N_ROVL_CHECK;
    const uint32_t rc = o2n_romfs_io_probe(f->entry, at, buf, n);
    if (rc == 0u && o2n_fnv64(O2N_FNV64_INIT, buf, n) == r->check)
        return true;
    O2N_ERR("romfs: %s: the bytes of %s at +0x%lx are not the ones the pack was made over (read 0x%x); the range is left out",
            O2N_ROVL_NAME, r->path, UL(at), rc);
    return false;
}

/* As o2n_rovl_piece looks for them. */
static int overlay_order(const void *a, const void *b) {
    const O2nRovl *const x = a, *const y = b;
    if (x->entry != y->entry)
        return x->entry < y->entry ? -1 : 1;
    return (x->offset > y->offset) - (x->offset < y->offset);
}

/* The ranges in the pack's table that fit, to g_overlay. Returns their number;
   *listed: how many the table has. Negative: *listed is not known, see why. */
static int overlay_ranges(uint64_t pack_size, O2nRovlEntry *all, uint8_t *buf, size_t table,
                          int *listed, const char **why) {
    u64 got = 0;
    if (R_FAILED(fsFileRead(&g_overlay_file, 0, buf, table, FsReadOption_None, &got)) ||
        got != table)
        return -1;
    *listed = o2n_rovl_parse(buf, table, pack_size, all, O2N_ROVL_MAX, why);
    int kept = 0;
    for (const O2nRovlEntry *r = all; r < all + *listed; r++) {
        const O2nRomfsFile *const f = file_by_name(r->path);
        if (!f)
            O2N_ERR("romfs: %s: the game has no file %s; its range is left out", O2N_ROVL_NAME,
                    r->path);
        else if (overlay_fits(r, f, buf + table)) {
            g_overlay[kept] = r->range;
            g_overlay[kept++].entry = f->entry;
        }
    }
    qsort(g_overlay, (size_t)kept, sizeof(*g_overlay), overlay_order);
    return *listed < 0 ? -1 : kept;
}

static void overlay_start(const char *path) {
    struct stat st;
    if (!path || !g_note || !on_card(path))
        return;
    FsFileSystem *const sd = fsdevGetDeviceFileSystem("sdmc");
    if (!sd || stat(path, &st) != 0)
        return;
    s64 size = 0;
    Result rc = fsFsOpenFile(sd, path + DEV_LEN, FsOpenMode_Read, &g_overlay_file);
    const bool open = R_SUCCEEDED(rc);
    if (open)
        rc = fsFileGetSize(&g_overlay_file, &size);
    if (R_FAILED(rc)) {
        O2N_ERR("romfs: %s does not open: 0x%x; it replaces nothing", path, rc);
        if (open)
            fsFileClose(&g_overlay_file);
        return;
    }
    const size_t longest = O2N_ROVL_HEADER + (size_t)O2N_ROVL_MAX * O2N_ROVL_ENTRY;
    const size_t table = (uint64_t)size < longest ? (size_t)size : longest;
    /* the table, which the paths point into, and behind it the bytes of a check */
    uint8_t *const buf = malloc(table + O2N_ROVL_CHECK);
    O2nRovlEntry *const all = calloc(O2N_ROVL_MAX, sizeof(*all));
    g_overlay = calloc(O2N_ROVL_MAX, sizeof(*g_overlay));
    const char *why = "cannot read its entry table";
    int listed = -1, kept = -1;
    if (buf && all && g_overlay)
        kept = overlay_ranges((uint64_t)size, all, buf, table, &listed, &why);
    free(all);
    free(buf);
    if (kept < 0)
        O2N_ERR("romfs: the overlay %s is not used: %s", path, why);
    if (kept <= 0) {
        DROP(g_overlay);
        fsFileClose(&g_overlay_file);
        return;
    }
    uint32_t files = 0;
    uint64_t bytes = 0;
    for (int i = 0; i < kept; i++) {
        files += i == 0 || g_overlay[i].entry != g_overlay[i - 1].entry;
        bytes += g_overlay[i].length;
    }
    const Service *const s = &g_overlay_file.s;
    o2n_romfs_io_overlay(g_overlay, (uint32_t)kept, (O2nCardFile){s->session, s->object_id});
    O2N_INFO("romfs: %s: %d of %d ranges over %u file(s) are served from it (0x%lx bytes of the files)",
             O2N_ROVL_NAME, kept, listed, files, UL(bytes));
}

bool o2n_romfs_start(const O2nRomfsBoot *b) {
    if (!game_start(b))
        return false;
    overlay_start(b->overlay);
    return true;
}

/* --- add-ons ------------------------------------------------------------------------------------------ */

typedef struct {
    uint64_t id;
    char name[17]; /* its folder: the id in 16 hex digits */
} AddOn;

static int add_on_order(const void *a, const void *b) {
    const uint64_t x = ((const AddOn *)a)->id, y = ((const AddOn *)b)->id;
    return (x > y) - (x < y);
}

/* The add-ons with a romfs folder in dir, by id. The ids of a program's are
   those from base on, 0x1000 of them. */
static uint32_t add_ons_find(const char *dir, uint64_t base, AddOn found[O2N_IPC_AOC_MAX]) {
    DIR *const d = opendir(dir);
    uint32_t n = 0;
    for (struct dirent *de; d && n < O2N_IPC_AOC_MAX && (de = readdir(d)) != NULL;) {
        char romfs[O2N_PATH_MAX];
        if (strlen(de->d_name) != 16u || strspn(de->d_name, "0123456789abcdefABCDEF") != 16u)
            continue;
        const uint64_t id = strtoull(de->d_name, NULL, 16);
        if ((id & ~0xFFFull) != base ||
            (size_t)snprintf(romfs, sizeof(romfs), "%s/%s/romfs", dir, de->d_name) >=
                sizeof(romfs) ||
            !is_folder(romfs))
            continue;
        found[n].id = id;
        memcpy(found[n++].name, de->d_name, sizeof(found->name));
    }
    if (d)
        closedir(d);
    qsort(found, n, sizeof(*found), add_on_order);
    return n;
}

static bool add_on_mount(Mount *m, FsFileSystem *sd, const char *romfs) {
    O2nRomfsList list = {0};
    bool ok = romfs_list_folder(&list, romfs) && mount_image(m, &list, "aoc");
    if (ok) {
        ok = mount_tables(m, &list) && open_folder(m, sd, romfs + DEV_LEN, &list, false) >= 0;
        if (!ok)
            mount_drop(m);
    }
    romfs_list_free(&list);
    return ok;
}

bool o2n_aoc_start(const char *aoc_dir, uint64_t program_id) {
    if (!aoc_dir || !aoc_dir[0] || !program_id)
        return false;
    const uint64_t base = program_id + 0x1000u;
    o2n_ipc_set_aoc_info(program_id, base);
    AddOn found[O2N_IPC_AOC_MAX];
    const uint32_t n = on_card(aoc_dir) ? add_ons_find(aoc_dir, base, found) : 0u;
    if (n == 0u)
        return false;
    FsFileSystem *const sd = fsdevGetDeviceFileSystem("sdmc");
    if (!sd) {
        O2N_ERR("aoc: no SD card file system; add-ons not served");
        return false;
    }
    for (uint32_t k = 0; k < n && g_add_ons < O2N_IPC_AOC_MAX; k++) {
        const unsigned long id = found[k].id;
        Mount *const m = &g_add_on[g_add_ons];
        char romfs[O2N_PATH_MAX];
        snprintf(romfs, sizeof(romfs), "%s/%s/romfs", aoc_dir, found[k].name);
        if (!add_on_mount(m, sd, romfs)) {
            O2N_ERR("aoc: %016lx is skipped", id);
            continue;
        }
        const uint32_t slot = ++g_add_ons;
        o2n_romfs_io_serve(slot, &m->img, &(O2nRomfsFiles){.source = m->source});
        o2n_ipc_add_aoc(id, mount_storage(m, slot));
        O2N_INFO("aoc: mounted %016lx (%u file(s), 0x%lx bytes) for aoc:u + fsp-srv 202", id,
                 m->img.file_count, UL(m->img.size));
    }
    return g_add_ons > 0u;
}
