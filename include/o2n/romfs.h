/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The RomFS the game reads is not a file: its tables are built from the dump's romfs folder, and its data comes from the files there, from packs, or from an overlay. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/util.h" /* o2n_fnv64 for the overlay's checks */

/* ---- the RomFS layout ---- */
#define O2N_ROMFS_HEADER_SIZE 0x50u
#define O2N_ROMFS_PARTITION 0x200u
#define O2N_ROMFS_EMPTY 0xFFFFFFFFu
/* ---- files cut in parts, and packs of files ---- */
#define O2N_ROMFS_PATH_MAX 0x300u
#define O2N_ROMFS_PARTS_SUFFIX ".o2n-parts"
#define O2N_ROMFS_PART_MAX 64u
#define O2N_ROMFS_PACK_SUFFIX ".o2n-pack"
#define O2N_ROMFS_PACK_INDEX "index"
#define O2N_ROMFS_PACK_MAGIC "O2NRPAK1"
#define O2N_ROMFS_PACK_DIR 1u
#define O2N_ROMFS_PACK_MAX_ENTRIES (1u << 20)
/* ---- an overlay replaces ranges of files ---- */
#define O2N_ROVL_NAME "movies.pack"
#define O2N_ROVL_MAGIC "O2NROVL1"
#define O2N_ROVL_HEADER 0x10u
#define O2N_ROVL_ENTRY 0x140u
#define O2N_ROVL_PATH 0x100u
#define O2N_ROVL_CHECK 4096u
#define O2N_ROVL_MAX 256u

/* what a stretch of the image comes from */
enum {
    O2N_ROMFS_SPAN_MEM = 0,
    O2N_ROMFS_SPAN_ZERO = 1,
    O2N_ROMFS_SPAN_FILE = 2
};

typedef struct {
    const char *path;                /* in the image */
    uint64_t size;                   /* bytes */
    bool dir;
} O2nRomfsEntry;

typedef struct {
    uint64_t offset;                 /* in the data area */
    uint64_t size;                   /* bytes */
    uint32_t entry;                  /* index of its entry */
} O2nRomfsFile;

typedef struct {
    uint8_t header[O2N_ROMFS_HEADER_SIZE]; /* first bytes of the image */
    uint8_t *meta;                   /* directory and file tables */
    uint64_t meta_offset;            /* where they sit in the image */
    uint32_t meta_size;              /* their length */
    O2nRomfsFile *files;             /* by data offset */
    uint32_t file_count;             /* files */
    uint32_t dir_count;              /* directories */
    uint64_t data_end;               /* end of the file data */
    uint64_t size;                   /* of the whole image */
} O2nRomfsImage;

typedef struct {
    int kind;                        /* O2N_ROMFS_SPAN_* */
    uint64_t len;                    /* bytes of this stretch */
    const uint8_t *mem;              /* for MEM */
    uint32_t file;                   /* for FILE: which */
    uint64_t file_off;               /* and from where */
} O2nRomfsSpan;

/* where a byte of a file in parts is */
typedef struct {
    uint32_t part;                   /* in this one */
    uint64_t offset;                 /* here */
    uint64_t left;                   /* bytes from there to the part's end */
} O2nRomfsPartSpot;

typedef struct {
    uint32_t count;                  /* items */
    uint32_t parts;                  /* data files */
    uint64_t data_size;              /* their sum */
    uint64_t sizes[O2N_ROMFS_PART_MAX]; /* of each */
    size_t next;                     /* read position */
    uint32_t taken;                  /* items read */
} O2nRomfsPackIndex;

typedef struct {
    uint64_t offset;                 /* in the pack's data */
    uint64_t size;                   /* bytes */
    bool dir;                        /* a directory */
    const char *path;                /* not terminated: */
    uint32_t path_len;               /* its length */
} O2nRomfsPackItem;

typedef struct {
    char path[O2N_ROVL_PATH];        /* file concerned */
    uint64_t file_size;              /* size it must have */
    uint64_t offset;                 /* first byte replaced */
    uint64_t length;                 /* how many */
    uint64_t data;                   /* where the new ones are */
    uint64_t check;                  /* checksum of the old */
} O2nRovlEntry;

typedef struct {
    uint32_t entry;                  /* a matched entry */
    uint64_t offset;                 /* first byte replaced */
    uint64_t length;                 /* how many */
    uint64_t data;                   /* in the overlay pack */
} O2nRovl;

/* ---- building the image ---- */
int o2n_romfs_build(const O2nRomfsEntry *entries, uint32_t count,
                    O2nRomfsImage *img, char *err, size_t errsz);
void o2n_romfs_free(O2nRomfsImage *img);
/* the tables' hash */
uint32_t o2n_romfs_hash(uint32_t parent, const char *name, size_t len);
uint32_t o2n_romfs_buckets(uint32_t n);
/* ---- reading it ---- */
bool o2n_romfs_span(const O2nRomfsImage *img, uint64_t off, uint64_t len,
                    O2nRomfsSpan *s);
/* ---- split files ---- */
size_t o2n_romfs_parts_base(const char *name);
int o2n_romfs_part_index(const char *name);
bool o2n_romfs_part_at(const uint64_t *sizes, uint32_t n, uint64_t off, O2nRomfsPartSpot *spot);
/* ---- packs ---- */
int o2n_romfs_pack_open(const uint8_t *d, size_t len, O2nRomfsPackIndex *ix,
                        char *err, size_t errsz);
int o2n_romfs_pack_next(const uint8_t *d, size_t len, O2nRomfsPackIndex *ix,
                        O2nRomfsPackItem *it, char *err, size_t errsz);
/* ---- overlays ---- */
int o2n_rovl_parse(const uint8_t *d, size_t n, uint64_t pack_size,
                   O2nRovlEntry *out, uint32_t max, char *err, size_t errsz);
/* the next replaced piece in a range */
uint64_t o2n_rovl_piece(const O2nRovl *ov, uint32_t n, uint32_t entry,
                        uint64_t off, uint64_t len, uint64_t *pack,
                        uint32_t *index);
