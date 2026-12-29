/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Shaders of a small pack. Their writer is tools/host/o2n_shpack.py. */

#include "o2n/smallpack.h"

#include <stdlib.h>
#include <string.h>
#include <zstd.h>

#include "o2n/nvn_pack.h"

O2nPackDict *o2n_pack_dict(const void *bytes, size_t size)
{
    return ZSTD_createDDict(bytes, size);
}

void o2n_pack_dict_free(O2nPackDict *dict)
{
    ZSTD_freeDDict(dict);
}

void o2n_unpacker_free(O2nUnpacker *unpacker)
{
    ZSTD_freeDCtx(unpacker);
}

/* Where the code of the shader at s begins; 0: its head is not a good one. */
static uint32_t code_at(const uint8_t *s, uint32_t size)
{
    if (size < sizeof(O2nPackEntry)) {
        return 0;
    }
    const uint32_t module = o2n_pack_module_at((const O2nPackEntry *)s);
    O2nDkshHeader head;
    if (size < module + sizeof(head)) {
        return 0;
    }
    memcpy(&head, s + module, sizeof(head));
    return head.control_size <= size - module ? module + head.control_size : 0;
}

/* Puts the code back in the GPU's order (O2N_PACK_CODE_GROUP). */
static bool gpu_order(const uint8_t *from, uint8_t *to, uint32_t size)
{
    enum { WORD = 8, REGISTERS = 2, REST = WORD - REGISTERS, INSTRUCTIONS = 3 };
    const uint32_t code = code_at(from, size);
    if (!code) {
        return false;
    }
    const uint32_t groups = (size - code) / O2N_PACK_CODE_GROUP;
    const uint8_t *schedule = from + code;
    const uint8_t *registers = schedule + (size_t)groups * WORD;
    const uint8_t *rest = registers + (size_t)groups * INSTRUCTIONS * REGISTERS;
    memcpy(to, from, code);
    to += code;
    for (uint32_t g = 0; g < groups; g++) {
        memcpy(to, schedule, WORD);
        schedule += WORD;
        to += WORD;
        for (uint32_t i = 0; i < INSTRUCTIONS; i++) {
            memcpy(to, registers, REGISTERS);
            memcpy(to + REGISTERS, rest, REST);
            registers += REGISTERS;
            rest += REST;
            to += WORD;
        }
    }
    memcpy(to, rest, size - code - groups * O2N_PACK_CODE_GROUP);
    return true;
}

uint8_t *o2n_pack_unpack(O2nUnpacker **unpacker, const O2nPackDict *dict, const uint8_t *packed,
                         size_t n, uint32_t *size)
{
    /* Both error values of this are above the limit. */
    const unsigned long long whole = ZSTD_getFrameContentSize(packed, n);
    if (whole > O2N_PACK_SHADER_MAX) {
        return NULL;
    }
    if (!*unpacker) {
        *unpacker = ZSTD_createDCtx();
    }
    uint8_t *const work = *unpacker ? malloc(2 * (size_t)whole + 1) : NULL;
    if (!work) {
        return NULL;
    }
    uint8_t *const packed_order = work + whole;
    const size_t got = ZSTD_decompress_usingDDict(*unpacker, packed_order, whole, packed, n, dict);
    if (ZSTD_isError(got) || got != whole || !gpu_order(packed_order, work, (uint32_t)whole)) {
        free(work);
        return NULL;
    }
    *size = (uint32_t)whole;
    uint8_t *const kept = realloc(work, whole);
    return kept ? kept : work;
}
