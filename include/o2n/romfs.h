/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The RomFS the game reads is not a file: its tables are built from the dump's romfs folder, and its data comes from the files there, from packs, or from an overlay. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/util.h" /* o2n_fnv64 for the overlay's checks */

/* ---- the RomFS layout ---- */
enum {
    O2N_ROMFS_HEADER_SIZE = 0x50, /* the header, at the start of the image */
    O2N_ROMFS_PARTITION = 0x200   /* where the data area starts */
};
/* ---- files cut in parts, and packs of files ---- */
#define O2N_ROMFS_PATH_MAX 0x300         /* bytes of a path in the image, with the 0 */
#define O2N_ROMFS_PARTS_SUFFIX ".o2n-parts" /* <file>.o2n-parts/0, 1, ...: a file too large for the card */
#define O2N_ROMFS_PART_MAX 64            /* parts of a file or a pack */
#define O2N_ROMFS_PACK_SUFFIX ".o2n-pack" /* romfs.o2n-pack: all files in a few, beside romfs */
#define O2N_ROMFS_PACK_INDEX "index"     /* its table; the data is in 0, 1, ... */
#define O2N_ROMFS_PACK_MAGIC "O2NRPAK1"
#define O2N_ROMFS_PACK_MAX_ENTRIES (1u << 20)
#define O2N_ROMFS_PACK_DIR 1u            /* flag of an item: an empty folder */
/* ---- an overlay replaces ranges of files ---- */
#define O2N_ROVL_NAME "movies.pack"      /* in the game's folder */
#define O2N_ROVL_MAGIC "O2NROVL1"        /* then the number of ranges and the size of a row */
#define O2N_ROVL_HEADER 16u
#define O2N_ROVL_ENTRY 320u              /* a row: path, five numbers, 24 bytes of zeros */
#define O2N_ROVL_PATH 256u               /* the path's place in it, with a 0 */
#define O2N_ROVL_CHECK 4096u             /* so many of the old bytes are in the checksum */
#define O2N_ROVL_MAX 4096u               /* ranges */

/* A file or an empty folder that goes into an image. */
typedef struct {
    const char *path;                /* in the image */
    uint64_t size;                   /* bytes */
    bool dir;
} O2nRomfsEntry;

/* A file as the image has it. */
typedef struct {
    uint64_t offset;                 /* in the image */
    uint64_t size;                   /* bytes */
    uint32_t entry;                  /* index of its entry */
} O2nRomfsFile;

/* An image: all of it but the files' bytes. */
typedef struct {
    uint8_t header[O2N_ROMFS_HEADER_SIZE];
    uint8_t *meta;                   /* directory and file tables */
    uint32_t meta_size;              /* their length; they end the image */
    O2nRomfsFile *files;             /* by data offset */
    uint32_t file_count;             /* files */
    uint32_t dir_count;              /* directories */
    uint64_t size;                   /* of the whole image */
} O2nRomfsImage;

/* A stretch of the image that comes from one place: from memory, from a file,
   or, with neither, zeros between files. */
typedef struct {
    uint64_t len;                    /* bytes of this stretch */
    const uint8_t *mem;              /* in memory */
    const O2nRomfsFile *file;        /* in this file */
    uint64_t file_off;               /* from here */
} O2nRomfsSpan;

/* where a byte of a file in parts is */
typedef struct {
    uint32_t part;                   /* in this one */
    uint64_t offset;                 /* here */
    uint64_t left;                   /* bytes from there to the part's end */
} O2nRomfsPartSpot;

/* One item of a pack's index. */
typedef struct {
    uint64_t offset;                 /* in the pack's data */
    uint64_t size;                   /* bytes */
    bool dir;                        /* a directory */
    const char *path;                /* not terminated: */
    uint32_t path_len;               /* its length */
} O2nRomfsPackItem;

/* A pack's index in memory while its items are read, one after another. */
typedef struct {
    const uint8_t *index;
    size_t len;
    const char *wrong;               /* why it is no good; NULL: nothing yet */
    uint32_t count;                  /* items */
    uint32_t parts;                  /* data files */
    uint64_t data_size;              /* their sum */
    uint64_t sizes[O2N_ROMFS_PART_MAX]; /* of each */
    size_t next;                     /* read position */
    uint32_t taken;                  /* items read */
} O2nRomfsPack;

/* A range of a file that comes from the overlay pack. */
typedef struct {
    uint32_t entry;                  /* a matched entry */
    uint64_t offset;                 /* first byte replaced */
    uint64_t length;                 /* how many */
    uint64_t data;                   /* in the overlay pack */
} O2nRovl;

/* A range as the overlay's table has it. */
typedef struct {
    const char *path;                /* file concerned, in the table */
    uint64_t file_size;              /* size it must have */
    uint64_t check;                  /* checksum of the old bytes */
    O2nRovl range;                   /* its entry is the reader's to find */
} O2nRovlEntry;

/* ---- building the image ---- */
int o2n_romfs_build(const O2nRomfsEntry *entries, uint32_t count,
                    O2nRomfsImage *img, char *err, size_t errsz);
void o2n_romfs_free(O2nRomfsImage *img);
/* ---- reading it ---- */
bool o2n_romfs_span(const O2nRomfsImage *img, uint64_t off, uint64_t len,
                    O2nRomfsSpan *s);
/* ---- split files ---- */
/* Where the name of a folder of parts goes on after that of its file; NULL: it
   is none. */
char *o2n_romfs_parts_suffix(const char *name);
/* Adds the number of the part of that name to the set *seen, a bit for each;
   false: it is no name of a part. */
bool o2n_romfs_part_seen(uint64_t *seen, const char *name);
bool o2n_romfs_part_at(const uint64_t *sizes, uint32_t n, uint64_t off, O2nRomfsPartSpot *spot);
/* ---- packs ---- */
/* False: it is no index, see pack->wrong. */
bool o2n_romfs_pack_begin(O2nRomfsPack *pack, const uint8_t *index, size_t len);
/* The next item; false: there is no more, or pack->wrong says what is bad. */
bool o2n_romfs_pack_item(O2nRomfsPack *pack, O2nRomfsPackItem *item);
/* ---- overlays ---- */
/* The ranges of the table at d, of a pack of pack_size bytes: their number, or
   -1 with *wrong. */
int o2n_rovl_parse(const uint8_t *d, size_t n, uint64_t pack_size,
                   O2nRovlEntry *out, uint32_t max, const char **wrong);
/* the next replaced piece in a range */
uint64_t o2n_rovl_piece(const O2nRovl *ov, uint32_t n, uint32_t entry,
                        uint64_t off, uint64_t len, uint64_t *pack,
                        uint32_t *index);
