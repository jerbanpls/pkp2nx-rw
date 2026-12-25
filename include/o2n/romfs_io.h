/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The game's reads of its RomFS image, and of its add-ons' (romfs_io.c), and
   what puts them together at boot (romfs_boot.c). What a start reads ahead of
   the game is not here: that is romfs_ring.c, see o2n/romfs_start.h. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "o2n/romfs.h"

/* ---- what is served ---- */

/* An open file of the SD card, or its file system: where requests go. */
typedef struct O2nCardFile {
    uint32_t session;
    uint32_t object; /* in it; 0: the session is no domain */
} O2nCardFile;

/* Where the bytes of a RomFS file are: in a file of its own, or from `from` on
   in `count` files put end to end. All zero: nothing is open for it. */
typedef struct {
    O2nCardFile own;
    struct {
        const O2nCardFile *file;
        const uint64_t *size;
        uint32_t count;
        uint64_t from;
    } parts;
} O2nRomfsSource;

static inline bool o2n_romfs_is_open(const O2nRomfsSource *s) {
    return s->own.session || s->parts.count;
}

/* A file that is opened when the game reads it, and may be closed for another. */
typedef struct {
    uint32_t object;  /* 0: it is closed */
    uint32_t readers; /* now */
    uint8_t recent;   /* read since the last look for one to close */
} O2nRomfsLate;
#define O2N_ROMFS_LATE_OPEN 128u /* so many at once */

/* What the log tells about a file. */
typedef struct {
    const char *name; /* its path in the image; late files are opened by it */
    uint64_t reads, bytes; /* by the game */
    uint8_t seen;     /* its first read was logged */
} O2nRomfsNote;

/* The files behind an image. The arrays are by entry. */
typedef struct {
    const O2nRomfsSource *source;
    O2nRomfsNote *note; /* NULL: they have no names, and are not counted */
    O2nRomfsLate *late; /* NULL: all are open. Else for those that are not: */
    O2nCardFile card;   /* the file system, */
    const char *folder; /* and where in it they are */
} O2nRomfsFiles;

/* Slot 0 is the game's, the others are its add-ons'. All of it stays where it
   is while it is served. img NULL: nothing is. */
void o2n_romfs_io_serve(uint32_t slot, const O2nRomfsImage *img, const O2nRomfsFiles *files);
/* Ranges of the game's files that come from the open file pack instead. */
void o2n_romfs_io_overlay(const O2nRovl *range, uint32_t count, O2nCardFile pack);
/* Small reads in order are served from a window that is read ahead. */
void o2n_romfs_io_set_read_ahead(bool on);

/* ---- reading: the result of the service is returned ---- */

uint32_t o2n_romfs_io_read_slot(uint32_t slot, uint64_t off, uint64_t addr, uint64_t size);
/* The game's data, but not read by it: not counted, not logged (romfs_ring.c). */
uint32_t o2n_romfs_io_read_ahead(uint64_t off, uint64_t addr, uint64_t size);
/* The game's image: its size, and a number that changes with its files. False:
   none, or its files are opened as they are read, under a lock that a thread
   above the game's must not wait for. */
bool o2n_romfs_io_image(uint64_t *size, uint64_t *key);

/* For the checks at boot. One request; *got only if it is a good one. */
uint32_t o2n_card_read(const O2nCardFile *f, uint64_t off, uint64_t addr, uint64_t size,
                       uint64_t *got);
/* The first bytes from off on of one of the game's files. */
uint32_t o2n_romfs_io_probe(uint32_t entry, uint64_t off, void *to, size_t size);
/* Closes a late file that nobody reads. Returns its object, 0: it was not open. */
uint32_t o2n_romfs_io_late_close(uint32_t entry);

/* ---- counts and reports ---- */

/* What the game has read. Its threads raise each number by itself, so load them
   one by one, relaxed. */
extern struct O2nRomfsCounts {
    uint64_t reads, bytes;
    uint64_t ticks, longest; /* of the system's counter. Who tells the longest sets it to 0 */
    struct {
        uint64_t hits, hit_bytes, fills;
    } window;                /* read ahead, see o2n_romfs_io_set_read_ahead */
    uint32_t files, files_read;
    uint32_t late_opens, late_closes;
} g_o2n_romfs;

/* Logs what the game has read of each file so far. */
void o2n_romfs_io_report(void);
/* Logs the last reads that wrote into [lo, hi) of the game's memory, and the
   latest of all. */
void o2n_romfs_io_log_writers(uint64_t lo, uint64_t hi);

/* ---- at boot (romfs_boot.c) ---- */

#define O2N_LANGPACK_DIR "langpack"

/* Paths on the card ("sdmc:/..."); empty, NULL or missing: there is none. */
typedef struct {
    const char *dir;         /* the dump's romfs folder */
    const char *const *hide; /* files or folders in it that the game is not to see, */
    uint32_t nhide;          /* each is logged (game.ini romfs_hide) */
    const char *langpack;    /* a folder of files that replace the game's own of the same path,
                                whole and at any size (docs/language-packs.md) */
    const char *overlay;     /* a file that replaces ranges of files (o2n/romfs.h) */
} O2nRomfsBoot;

/* Whether the game's RomFS is served; the log says why not. */
bool o2n_romfs_start(const O2nRomfsBoot *b);
/* The add-ons of the program, each in a folder of aoc_dir. */
bool o2n_aoc_start(const char *aoc_dir, uint64_t program_id);
