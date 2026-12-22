// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/gsfold.h>
#include <o2n/util.h>

/* Decode the magnitude directly so out-of-range conversions never reach
 * a C float-to-integer cast. */
static bool integer(uint32_t bits, bool sign, uint32_t *answer)
{
    bool negative = bits >> 31;
    int power = (int)((bits>>23)&255)-127;
    /* Unsigned: what rounds to 0 from below still converts. */
    if (power > 31 || (!sign && negative && power >= 0)) return false;
    uint32_t mantissa = (bits & 0x7fffff) | 0x800000;
    uint32_t magnitude = power<0 ? 0 : power<23 ? mantissa>>(23-power) : mantissa<<(power-23);
    if (sign && magnitude > (negative ? 0x80000000u : 0x7fffffffu)) return false;
    *answer = negative ? 0u-magnitude : magnitude;
    return true;
}

/* A null result requests a structural walk, without reads or evaluation. */
static bool walk(const uint8_t *pc, uint32_t bytes, O2nGsFoldRead fetch, void *ctx, uint32_t *result)
{
    uint32_t stack[O2N_GSFOLD_STACK];
    unsigned depth = 0;
    while (bytes) {
        unsigned op = *pc++;
        --bytes;
        if (op == O2N_GSF_CONST) {
            if (bytes < 4 || depth == O2N_GSFOLD_STACK) return false;
            stack[depth++] = o2n_rd32(pc);
            pc += 4;
            bytes -= 4;
            continue;
        }
        if (!depth || !op || op >= O2N_GSF_COUNT) return false;
        uint32_t *top = stack+depth-1;
        if (op == O2N_GSF_LOAD) {
            if (!bytes || *pc >= O2N_GSFOLD_BANKS) return false;
            if (result && (!fetch || !fetch(ctx,*pc,*top,top))) return false;
            ++pc;
            --bytes;
        } else if (op == O2N_GSF_F2U || op == O2N_GSF_F2I) {
            if (result && !integer(*top,op==O2N_GSF_F2I,top)) return false;
        } else {
            if (--depth == 0) return false;
            if (!result) continue;
            uint32_t rhs = *top, *lhs = top-1;
            if (op >= O2N_GSF_SHL && op <= O2N_GSF_SAR && rhs>=32) return false;
            switch (op) {
            case O2N_GSF_SHL: *lhs <<= rhs; break;
            case O2N_GSF_SHR: *lhs >>= rhs; break;
            case O2N_GSF_SAR: *lhs = (int32_t)*lhs >> rhs; break;
            case O2N_GSF_ADD: *lhs += rhs; break;
            case O2N_GSF_SUB: *lhs -= rhs; break;
            case O2N_GSF_MUL: *lhs *= rhs; break;
            case O2N_GSF_AND: *lhs &= rhs; break;
            case O2N_GSF_OR: *lhs |= rhs; break;
            case O2N_GSF_XOR: *lhs ^= rhs; break;
            default: return false;
            }
        }
    }
    if (depth != 1) return false;
    if (result) *result = stack[0];
    return true;
}

bool o2n_gsfold_run(const uint8_t *code, uint32_t n, O2nGsFoldRead read, void *ctx,
                    uint32_t *out)
{
    return out && walk(code,n,read,ctx,out);
}

bool o2n_gsfold_valid(const O2nGsFold *recipe)
{
    unsigned flags = recipe->flags;
    unsigned programs = (recipe->nmask ? O2N_GSFOLD_MASK : 0) |
                        (recipe->nlayer ? O2N_GSFOLD_LAYER : 0);
    if (!programs || (flags & ~O2N_GSFOLD_RELATIVE) != programs ||
        recipe->nmask + recipe->nlayer > sizeof recipe->code) return false;
    return (!recipe->nmask || walk(recipe->code,recipe->nmask,NULL,NULL,NULL)) &&
           (!recipe->nlayer || walk(recipe->code+recipe->nmask,recipe->nlayer,NULL,NULL,NULL));
}

const O2nGsFold *o2n_gsfold_find(const O2nGsFold *recipes, uint32_t count, uint64_t key)
{
    while (count) {
        unsigned half = count/2;
        if (recipes[half].key == key) return recipes+half;
        if (recipes[half].key > key) count = half;
        else {
            recipes += half+1;
            count -= half+1;
        }
    }
    return NULL;
}

int o2n_gsfold_copies(uint32_t mask, uint32_t layer, bool relative, uint32_t usable,
                      uint32_t layers, uint8_t vp[16], uint16_t layer_of[16])
{
    mask &= UINT16_MAX;
    if (!relative && (mask & (mask-1))) return O2N_GSF_KEEP_SHARED;
    if (mask & ~usable) return O2N_GSF_KEEP_VIEWPORT;
    int copies = 0;
    while (mask) {
        unsigned view = __builtin_ctz(mask);
        uint64_t target = (uint64_t)layer + (relative ? view : 0);
        if (target >= layers || target > UINT16_MAX) return O2N_GSF_KEEP_LAYERS;
        vp[copies] = view;
        layer_of[copies++] = target;
        mask &= mask-1;
    }
    return copies;
}

bool o2n_gsfold_io_ok(uint8_t before, uint8_t clip, uint8_t writes, uint8_t distances,
                      bool pixel, uint8_t reads, bool points)
{
    if ((before | (pixel ? reads : 0)) & 7) return false;
    if (clip & ~distances) return false;
    return !points || !(before & ~writes & 8);
}
