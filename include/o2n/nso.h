/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define O2N_NSO_HEADER_SIZE 0x100

typedef struct {
    uint32_t file_off;
    uint32_t mem_off;
    uint32_t size;
    uint32_t file_size;
    bool compressed;
    bool hashed;
    uint8_t hash[32];
} O2nNsoSegment;

typedef struct {
    uint32_t flags;
    O2nNsoSegment seg[3];
    uint32_t bss_size;
    uint8_t module_id[32];
    uint32_t dynstr_off;
    uint32_t dynstr_size;
    uint32_t dynsym_off;
    uint32_t dynsym_size;
} O2nNsoHeader;

int o2n_nso_parse(const uint8_t *hdr, size_t hdrlen, uint64_t file_size, O2nNsoHeader *out,
                  char *err, size_t errsz);
uint64_t o2n_nso_image_size(const O2nNsoHeader *h);
int o2n_nso_load(const O2nNsoHeader *h, const uint8_t *file, size_t filelen, uint8_t *dst,
                 size_t dstcap, char *err, size_t errsz);
void o2n_build_id_hex(const uint8_t module_id[32], char out[33]);
