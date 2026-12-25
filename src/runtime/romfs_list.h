/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The files a RomFS is put together from, as the SD card has them: a folder,
   or the index of a packed one. Read at boot by romfs_boot.c. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "o2n/config.h"
#include "o2n/romfs.h"

/* A path on the card: a folder, '/', a path in the image. */
#define ROMFS_CARD_PATH (O2N_PATH_MAX + O2N_ROMFS_PATH_MAX + 1u)

/* How an entry is stored: as one file, in 1 to O2N_ROMFS_PART_MAX parts, or
   as one file that the language pack has, too, and that comes from there. */
enum { ROMFS_ONE_FILE = 0, ROMFS_LANGPACK = 0xFF };

typedef struct {
    O2nRomfsEntry *e; /* their paths are from malloc */
    uint8_t *stored;
    uint32_t n;
    uint32_t parts; /* part files of all entries together */

    /* With packed, an entry is a stretch of the pack's parts put end to end. */
    bool packed;
    uint64_t *base;
    O2nRomfsPack pack;

    /* Paths left out, files or whole folders, and which of them there were. */
    const char *const *hide;
    uint32_t nhide;
    bool hit[O2N_ROMFS_HIDE_MAX];
} O2nRomfsList;

/* False: it cannot be served, and the log says why. Free the list all the same. */
bool romfs_list_folder(O2nRomfsList *list, const char *dir);
bool romfs_list_pack(O2nRomfsList *list, const char *index);
void romfs_list_free(O2nRomfsList *list);

/* A language pack (docs/language-packs.md) is a folder of whole RomFS files,
   laid out as in the romfs folder (the layout emulator RomFS mods use): each
   file the game has is served from the pack instead, at the pack file's size;
   a file the game does not have is not added. The pack is refused as a whole
   when one of its archive indexes (a name ending in ".IDX") has another size
   than the game's: an index's size gives its entry count, so such a pack was
   made for another game version; or when an archive's index or its data is
   missing or cut short, as after a copy that stopped. */
#define ROMFS_LANGPACK_FILES 64u
/* Marks what the pack in the folder dir replaces, and takes the new sizes.
   Returns how many files; 0: none is used. */
uint32_t romfs_list_langpack(O2nRomfsList *list, const char *dir);
