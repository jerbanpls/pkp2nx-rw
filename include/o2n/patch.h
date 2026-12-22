/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define O2N_PATCH_MAX 512
#define O2N_PATCH_MODULE_MAX 16
#define O2N_PATCH_NOTE_MAX 64
#define O2N_PATCH_CAVE "cave"
#define O2N_PATCH_CAVE_MAX 0x4000u
#define O2N_CODE_WORDS (O2N_PATCH_CAVE_MAX / 4u)
#define O2N_CODE_LINE_WORDS 16
#define O2N_CODE_BRANCH_MAX 32

enum {
    O2N_PATCH_WORD = 0,
    O2N_PATCH_B = 1,
    O2N_PATCH_BL = 2
};

typedef struct {
    char module[O2N_PATCH_MODULE_MAX];
    uint32_t offset;
    uint32_t old_word;
    uint32_t new_word;
    char note[O2N_PATCH_NOTE_MAX];
    uint8_t option;
    uint8_t branch;
    char target[O2N_PATCH_MODULE_MAX];
    uint32_t target_offset;
} O2nPatch;

typedef struct {
    uint32_t word[O2N_CODE_WORDS];
    uint8_t set[O2N_CODE_WORDS / 8u];
    uint32_t bytes;
    uint32_t count;
    O2nPatch branch[O2N_CODE_BRANCH_MAX];
    uint32_t branch_count;
} O2nCode;

typedef uint64_t (*O2nPatchTextFn)(void *ctx, const char *module, uint32_t *size);

bool o2n_patch_is_nro(const char *module);
int o2n_patch_split_nro(O2nPatch *patches, uint32_t *count,
                        O2nPatch *out, uint32_t cap);
bool o2n_patch_parse(const char *value, O2nPatch *out);
bool o2n_patch_parse_entry(const char *value, O2nPatch *out);
uint32_t o2n_patch_cave_bytes(const O2nPatch *patches, uint32_t count);
bool o2n_code_parse(const char *value, O2nCode *code);
bool o2n_code_has(const O2nCode *code, uint32_t off);
int o2n_code_clash(const O2nCode *code, const O2nPatch *patches, uint32_t count);
bool o2n_patch_branch(uint64_t site, uint64_t target, bool link, uint32_t *word);
int o2n_patch_branches(O2nPatch *patches, uint32_t count,
                       O2nPatchTextFn text, void *ctx, char *err, size_t errsz);
int o2n_patch_apply(uint8_t *image, size_t text_size, size_t ro_off,
                    size_t ro_size, const char *name,
                    const O2nPatch *patches, uint32_t count,
                    bool *applied, char *err, size_t errsz);
uint32_t o2n_cave_need(const O2nCode *code, const O2nPatch *patches, uint32_t count);
int o2n_code_place(const O2nCode *code, uint32_t *cave, uint32_t cave_bytes,
                   O2nPatchTextFn text, void *ctx, char *err, size_t errsz);
