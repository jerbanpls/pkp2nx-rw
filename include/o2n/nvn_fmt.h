/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#define O2N_FMT_BGRA 0x1u
#define O2N_FMT_DEPTH 0x2u
#define O2N_FMT_INT 0x4u
#define O2N_FMT_UINT 0x8u

#define O2N_NVN_API_MAJOR 231
#define O2N_NVN_API_MINOR_DEFAULT 30

typedef struct {
    uint8_t image;
    uint8_t vsize;
    uint8_t vtype;
    uint8_t flags;
} O2nNvnFormat;

const O2nNvnFormat *o2n_nvn_format(uint32_t nvn);
uint32_t o2n_dk_format_block(uint32_t dk, uint32_t *bw, uint32_t *bh);
uint32_t o2n_nvn_dk_depth(uint32_t target, int32_t depth, bool *partial);
uint32_t o2n_nvn_vattrib_fix(uint32_t word);
bool o2n_nvn_vattrib_bad(uint32_t word);
bool o2n_nvn_tic_view_dims(uint32_t tic[8], uint32_t image_dk, uint32_t view_dk);
bool o2n_nvn_device_info(uint32_t item, int32_t *out);
void o2n_nvn_set_api_minor(int32_t minor);
void o2n_nvn_set_command_min(uint32_t bytes);
