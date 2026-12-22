/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define O2N_ROMFS_HEADER_SIZE 0x50u
#define O2N_ROMFS_PARTITION 0x200u
#define O2N_ROMFS_EMPTY 0xFFFFFFFFu
#define O2N_ROMFS_PATH_MAX 0x300u
#define O2N_ROMFS_PARTS_SUFFIX ".o2n-parts"
#define O2N_ROMFS_PART_MAX 64u
#define O2N_ROMFS_PACK_SUFFIX ".o2n-pack"
#define O2N_ROMFS_PACK_INDEX "index"
#define O2N_ROMFS_PACK_MAGIC "O2NRPAK1"
#define O2N_ROMFS_PACK_DIR 1u
#define O2N_ROMFS_PACK_MAX_ENTRIES (1u << 20)
#define O2N_ROVL_NAME "movies.pack"
#define O2N_ROVL_MAGIC "O2NROVL1"
#define O2N_ROVL_HEADER 0x10u
#define O2N_ROVL_ENTRY 0x140u
#define O2N_ROVL_PATH 0x100u
#define O2N_ROVL_CHECK 4096u
#define O2N_ROVL_MAX 256u
#define O2N_FNV64_INIT 0xcbf29ce484222325ull

enum {
    O2N_ROMFS_SPAN_MEM = 0,
    O2N_ROMFS_SPAN_ZERO = 1,
    O2N_ROMFS_SPAN_FILE = 2
};

typedef struct {
    const char *path;
    uint64_t size;
    bool dir;
} O2nRomfsEntry;

typedef struct {
    uint64_t offset;
    uint64_t size;
    uint32_t entry;
} O2nRomfsFile;

typedef struct {
    uint8_t header[O2N_ROMFS_HEADER_SIZE];
    uint8_t *meta;
    uint64_t meta_offset;
    uint32_t meta_size;
    O2nRomfsFile *files;
    uint32_t file_count;
    uint32_t dir_count;
    uint64_t data_end;
    uint64_t size;
} O2nRomfsImage;

typedef struct {
    int kind;
    uint64_t len;
    const uint8_t *mem;
    uint32_t file;
    uint64_t file_off;
} O2nRomfsSpan;

typedef struct {
    uint32_t count;
    uint32_t parts;
    uint64_t data_size;
    uint64_t sizes[O2N_ROMFS_PART_MAX];
    size_t next;
    uint32_t taken;
} O2nRomfsPackIndex;

typedef struct {
    uint64_t offset;
    uint64_t size;
    bool dir;
    const char *path;
    uint32_t path_len;
} O2nRomfsPackItem;

typedef struct {
    char path[O2N_ROVL_PATH];
    uint64_t file_size;
    uint64_t offset;
    uint64_t length;
    uint64_t data;
    uint64_t check;
} O2nRovlEntry;

typedef struct {
    uint32_t entry;
    uint64_t offset;
    uint64_t length;
    uint64_t data;
} O2nRovl;

int o2n_romfs_build(const O2nRomfsEntry *entries, uint32_t count,
                    O2nRomfsImage *img, char *err, size_t errsz);
void o2n_romfs_free(O2nRomfsImage *img);
uint32_t o2n_romfs_hash(uint32_t parent, const char *name, size_t len);
uint32_t o2n_romfs_buckets(uint32_t n);
bool o2n_romfs_span(const O2nRomfsImage *img, uint64_t off, uint64_t len,
                    O2nRomfsSpan *s);
size_t o2n_romfs_parts_base(const char *name);
int o2n_romfs_part_index(const char *name);
bool o2n_romfs_part_at(const uint64_t *sizes, uint32_t n, uint64_t off,
                       uint32_t *part, uint64_t *in_part, uint64_t *left);
int o2n_romfs_pack_open(const uint8_t *d, size_t len, O2nRomfsPackIndex *ix,
                        char *err, size_t errsz);
int o2n_romfs_pack_next(const uint8_t *d, size_t len, O2nRomfsPackIndex *ix,
                        O2nRomfsPackItem *it, char *err, size_t errsz);
uint64_t o2n_fnv64(uint64_t h, const void *p, size_t n);
int o2n_rovl_parse(const uint8_t *d, size_t n, uint64_t pack_size,
                   O2nRovlEntry *out, uint32_t max, char *err, size_t errsz);
uint64_t o2n_rovl_piece(const O2nRovl *ov, uint32_t n, uint32_t entry,
                        uint64_t off, uint64_t len, uint64_t *pack,
                        uint32_t *index);
