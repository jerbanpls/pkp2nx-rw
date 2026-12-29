/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Unpacks the shaders of a small pack (O2N_PACK_MAGIC_SMALL in nvn_pack.h). */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The words that all shaders of a pack share, ready for use by any thread. */
typedef struct ZSTD_DDict_s O2nPackDict;
/* The memory a thread unpacks with: NULL at first, made by the first shader. */
typedef struct ZSTD_DCtx_s O2nUnpacker;

/* NULL: no memory. The bytes are copied. */
O2nPackDict *o2n_pack_dict(const void *bytes, size_t size);
void o2n_pack_dict_free(O2nPackDict *dict);
void o2n_unpacker_free(O2nUnpacker *unpacker);

/* The shader in the n bytes at packed, as a pack that is not small has it: from
   malloc, *size bytes. NULL: damaged, or no memory. dict may be NULL, for a pack
   without one. */
uint8_t *o2n_pack_unpack(O2nUnpacker **unpacker, const O2nPackDict *dict, const uint8_t *packed,
                         size_t n, uint32_t *size);
