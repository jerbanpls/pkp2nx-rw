/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* The NSO0 format of the game's executables: a header, then three LZ4 packed or plain segments. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define O2N_NSO_HEADER_SIZE 0x100u

/* one of .text, .rodata and .data */
typedef struct {
    uint32_t file_off;               /* in the file */
    uint32_t mem_off;                /* in memory */
    uint32_t size;                   /* unpacked */
    uint32_t file_size;              /* as stored */
    bool compressed;                 /* with LZ4 */
    bool hashed;
    uint8_t hash[32];                /* SHA-256 unpacked, if hashed */
} O2nNsoSegment;

/* what the header says */
typedef struct {
    uint32_t flags;                  /* packed and hashed bits */
    O2nNsoSegment seg[3];
    uint32_t bss_size;               /* zeroed memory */
    uint8_t module_id[32];           /* build ID */
    uint32_t dynstr_off;             /* symbol names */
    uint32_t dynstr_size;
    uint32_t dynsym_off;             /* symbols */
    uint32_t dynsym_size;
} O2nNsoHeader;

/* check the header against the file's size */
int o2n_nso_parse(const uint8_t *hdr, size_t hdrlen, uint64_t file_size, O2nNsoHeader *out,
                  char *err, size_t errsz);
/* bytes in memory: the segments and the zeroed memory, up to a whole page */
uint64_t o2n_nso_image_size(const O2nNsoHeader *h);
/* unpack the segments into dst, checking hashes */
int o2n_nso_load(const O2nNsoHeader *h, const uint8_t *file, size_t filelen, uint8_t *dst,
                 size_t dstcap, char *err, size_t errsz);
/* the build ID (the module ID's first half) as text */
void o2n_build_id_hex(const uint8_t module_id[32], char out[33]);
