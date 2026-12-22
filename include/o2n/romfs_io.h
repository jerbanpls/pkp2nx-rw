/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "o2n/romfs.h"

#define O2N_ROMFS_OPEN_AT_BOOT 256u
#define O2N_ROMFS_LAZY_OPEN 128u
#define O2N_ROMFS_RECENT 16384u

typedef struct O2nRomfsHandle {
    uint32_t session;
    uint32_t object;
    uint32_t nparts;
    const struct O2nRomfsHandle *parts;
    const uint64_t *part_sizes;
    uint64_t base;
} O2nRomfsHandle;

typedef struct {
    uint32_t object;
    uint32_t refs;
    uint8_t lazy;
    uint8_t used;
} O2nRomfsLazy;

typedef struct {
    uint64_t reads, bytes;
    uint32_t seen;
} O2nRomfsFileStat;

void o2n_romfs_io_set(const O2nRomfsImage *img, const O2nRomfsHandle *handles,
                      const char *const *names, O2nRomfsFileStat *stats);
void o2n_romfs_io_set_overlay(const O2nRovl *ov, uint32_t n, const O2nRomfsHandle *pack);
void o2n_romfs_io_set_lazy(O2nRomfsLazy *lazy, uint32_t session,
                           uint32_t fs_object, const char *root);
void o2n_romfs_io_lazy_close(uint32_t entry);
void o2n_romfs_io_lazy_counts(uint32_t *opens, uint32_t *closes);
uint32_t o2n_romfs_io_read_file(uint32_t entry, uint64_t off, uint64_t addr, uint64_t size);
uint32_t o2n_romfs_file_read(const O2nRomfsHandle *h, uint64_t off,
                             uint64_t addr, uint64_t size, uint64_t *got);
uint32_t o2n_romfs_io_read(uint64_t off, uint64_t addr, uint64_t size);
/* As the game's own read, but not counted as one (romfs_start.c). */
uint32_t o2n_romfs_io_read_ahead(uint64_t off, uint64_t addr, uint64_t size);
/* The game's image: its size, and a number that changes with its files. False:
   none, or its files are opened as they are read, under a lock that a thread
   above the game's must not wait for. */
bool o2n_romfs_io_image(uint64_t *size, uint64_t *key);
uint32_t o2n_romfs_io_read_slot(uint32_t slot, uint64_t off, uint64_t addr, uint64_t size);
void o2n_romfs_io_set_slot(uint32_t slot, const O2nRomfsImage *img,
                           const O2nRomfsHandle *handles);
void o2n_romfs_io_stats(uint64_t *reads, uint64_t *bytes);
void o2n_romfs_io_set_read_ahead(bool on);
void o2n_romfs_io_ahead_stats(uint64_t *hits, uint64_t *fills, uint64_t *hit_bytes);
void o2n_romfs_io_files(uint32_t *read, uint32_t *total);
uint64_t o2n_romfs_io_ticks(void);
uint64_t o2n_romfs_io_take_max(void);
void o2n_romfs_io_report(void);
void o2n_romfs_io_log_recent(uint64_t lo, uint64_t hi, uint32_t max, uint32_t latest);
/* romfs_boot.c. dir is the dump's romfs folder ("sdmc:/..."), or empty.
   hide: nhide paths relative to it (files or directories) left out of the
   image, each logged (game.ini romfs_hide). langpack: the game folder's
   language pack folder ("sdmc:/..."; missing or empty: none), whose files
   replace the game's own of the same path, whole and at any size
   (docs/language-packs.md). Returns whether the RomFS is served; logs why
   not. */
#define O2N_LANGPACK_DIR "langpack"
bool o2n_romfs_start(const char *dir, const char *const *hide, uint32_t nhide,
                     const char *langpack);
bool o2n_aoc_start(const char *aoc_dir, uint64_t program_id);
void o2n_romfs_overlay_start(const char *path);
