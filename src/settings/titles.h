// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

/*
 * The part of platform.h that installs: the console's stores of contents (ncm),
 * its lists of what is installed (ncm) and the records behind the HOME Menu (ns).
 * Each function is one step and decides nothing; the order of them is install.cpp's.
 * titles_switch.c asks the console, titles_desktop.c keeps a made-up one in a folder.
 *
 * As in platform.h every uint32_t returned is a result code, 0 when it worked.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Where titles are kept, by the console's own numbers (NcmStorageId). */
typedef enum {
    O2N_PLACE_INTERNAL = 4,
    O2N_PLACE_SD = 5,
} O2nPlace;

/* The start of a content's SHA-256; also what names a placeholder. */
typedef struct {
    uint8_t c[16];
} O2nContentId;

/* An installed title, laid out as NcmContentMetaKey. */
typedef struct {
    uint64_t id;
    uint32_t version;
    uint8_t type; /* O2N_TITLE_APPLICATION */
    uint8_t install_type;
    uint8_t zero[2];
} O2nTitleKey;
#define O2N_TITLE_APPLICATION 0x80

/* What the HOME Menu's record of a title lists. */
typedef struct {
    O2nTitleKey key;
    uint8_t place; /* O2nPlace */
    uint8_t zero[7];
} O2nTitleRecord;

/* ---- one place: its contents and its list ---- */

typedef struct O2nStore O2nStore;

uint32_t o2n_store_open(O2nStore **out, O2nPlace place);
void o2n_store_close(O2nStore *store); /* also null */
uint32_t o2n_store_free_bytes(O2nStore *store, uint64_t *bytes);

/* Placeholders: contents on their way in, which no title uses. */
uint32_t o2n_store_part_make(O2nStore *store, const O2nContentId *part, const O2nContentId *content,
                             uint64_t size);
uint32_t o2n_store_part_write(O2nStore *store, const O2nContentId *part, uint64_t at,
                              const void *data, size_t size);
/* It is no error when there is none. */
uint32_t o2n_store_part_drop(O2nStore *store, const O2nContentId *part);
/* Makes it the content of this name, all of it written out first. */
uint32_t o2n_store_part_keep(O2nStore *store, const O2nContentId *part, const O2nContentId *content);

uint32_t o2n_store_has(O2nStore *store, const O2nContentId *content, bool *has);
uint32_t o2n_store_size(O2nStore *store, const O2nContentId *content, uint64_t *size);
uint32_t o2n_store_read(O2nStore *store, const O2nContentId *content, uint64_t at, void *data,
                        size_t size);
uint32_t o2n_store_drop(O2nStore *store, const O2nContentId *content);
/* The .cnmt file inside a content of the kind Meta. The console checks the content's signature,
   and that it is of this title. */
uint32_t o2n_store_read_cnmt(O2nStore *store, const O2nContentId *content, uint64_t title,
                             void *data, size_t room, size_t *size);

/* The list. What is set and removed counts for good after commit. */
uint32_t o2n_store_titles(O2nStore *store, uint64_t title, O2nTitleKey *keys, uint32_t room,
                          uint32_t *count); /* applications only */
uint32_t o2n_store_get(O2nStore *store, const O2nTitleKey *key, void *data, size_t room,
                       size_t *size);
uint32_t o2n_store_set(O2nStore *store, const O2nTitleKey *key, const void *data, size_t size);
uint32_t o2n_store_remove(O2nStore *store, const O2nTitleKey *key);
uint32_t o2n_store_commit(O2nStore *store);
/* Whether no title of this place uses the content. */
uint32_t o2n_store_unused(O2nStore *store, const O2nContentId *content, bool *unused);

/* ---- the HOME Menu's records ---- */

uint32_t o2n_record_list(uint64_t title, O2nTitleRecord *entries, uint32_t room, uint32_t *count);
uint32_t o2n_record_push(uint64_t title, const O2nTitleRecord *entries, uint32_t count);
uint32_t o2n_record_delete(uint64_t title);
/* Makes the HOME Menu read this title's name and icon again. */
uint32_t o2n_record_refresh(uint64_t title);

#ifdef __cplusplus
}
#endif
