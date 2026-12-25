/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The changes a profile makes to the game's code: single words with a check of the old value, branches, and code of our own in the cave. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* limits of a profile's patches */
enum {
    O2N_PATCH_MAX = 512,       /* patch lines */
    O2N_PATCH_MODULE_MAX = 16, /* bytes of a module's name */
    O2N_PATCH_NOTE_MAX = 64    /* bytes of a note kept */
};
/* the module name of our own code area */
#define O2N_PATCH_CAVE "cave"
#define O2N_PATCH_CAVE_MAX 0x4000u   /* its size at most, in bytes */
#define O2N_CODE_WORDS (O2N_PATCH_CAVE_MAX / 4u)
#define O2N_CODE_LINE_WORDS 16u      /* words that one code line can give */
#define O2N_CODE_BRANCH_MAX 32u      /* branches in all code lines together */

/* the new word: as given, or a branch to target */
enum {
    O2N_PATCH_WORD = 0,
    O2N_PATCH_B = 1,
    O2N_PATCH_BL = 2
};

typedef struct {
    char module[O2N_PATCH_MODULE_MAX]; /* where the word is */
    uint32_t offset;                 /* in it */
    uint32_t old_word;               /* must be there */
    uint32_t new_word;               /* put instead */
    char note[O2N_PATCH_NOTE_MAX];   /* the line's remark, for the log */
    uint8_t option;                  /* 0 or option index + 1 */
    uint8_t branch;                  /* O2N_PATCH_* */
    char target[O2N_PATCH_MODULE_MAX]; /* a branch's module, */
    uint32_t target_offset;          /* and offset */
} O2nPatch;

typedef struct {
    /* the cave's contents from code lines */
    uint32_t word[O2N_CODE_WORDS];
    uint8_t set[O2N_CODE_WORDS / 8u]; /* words that were given */
    uint32_t bytes;                  /* end of the last */
    uint32_t count;
    uint32_t branch_count;           /* those of the words that are branches */
    O2nPatch branch[O2N_CODE_BRANCH_MAX];
} O2nCode;

/* where a module's code is, and its size */
typedef uint64_t (*O2nPatchTextFn)(void *ctx, const char *name, uint32_t *size); /* 0: unknown */

/* ---- patches for modules loaded later ---- */
bool o2n_patch_is_nro(const char *module); /* "nro" and a number */
/* Moves those of such modules to out, and *count is what stays. Returns how many went, or
   -1 (nothing changed) when cap is too small. */
int o2n_patch_split_nro(O2nPatch *patches, uint32_t *count,
                        O2nPatch *out, uint32_t cap);
/* ---- profile lines ---- */
bool o2n_patch_parse(const char *value, O2nPatch *out);
bool o2n_patch_parse_entry(const char *value, O2nPatch *out); /* without a new word */
bool o2n_code_parse(const char *value, O2nCode *code); /* adds the line's words */
/* The first patch that writes a word of the cave that a code line gives, or NULL. */
const O2nPatch *o2n_code_clash(const O2nCode *code, const O2nPatch *patches, uint32_t count);
/* ---- branches: encode one, then fill in all of them ---- */
/* The instruction at site that branches to target; 0 (which is no branch) when it cannot. */
uint32_t o2n_patch_branch(uint64_t site, uint64_t target, bool link);
int o2n_patch_branches(O2nPatch *patches, uint32_t count,
                       O2nPatchTextFn text, void *ctx, char *err, size_t errsz);
/* ---- writing: check every old word, then change the image ---- */
typedef struct {
    const char *name;                /* patches of other modules are left out */
    uint8_t *bytes;
    size_t text_size;                /* code, from the start on */
    size_t ro_off, ro_size;          /* constants */
} O2nPatchImage;
int o2n_patch_apply(const O2nPatchImage *image, const O2nPatch *patches, uint32_t count,
                    bool *applied, char *err, size_t errsz);
/* ---- the cave ---- */
/* The bytes of cave that the code lines and patches write to or jump to; 0: none is needed. */
uint32_t o2n_cave_need(const O2nCode *code, const O2nPatch *patches, uint32_t count);
/* Puts the code lines' words into the cave, then writes the patches that are in it, as
   o2n_patch_apply() does. Below 0 with err. */
int o2n_cave_write(const O2nCode *code, uint32_t *cave, uint32_t cave_bytes,
                   const O2nPatch *patches, uint32_t count, bool *applied,
                   O2nPatchTextFn text, void *ctx, char *err, size_t errsz);
