/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- texture descriptors: the eight words of a Maxwell texture header, as
   deko3d writes them (DkImageDescriptor) */

typedef struct {
    uint64_t addr;
    uint32_t kind; /* 0: a texel buffer */
    uint32_t width, height, depth;
    uint64_t texels; /* a texel buffer's, less 1 */
} TexHeader;

static inline TexHeader tex_header(const uint32_t w[8])
{
    /* Sizes are kept less 1. */
    return (TexHeader){
        .addr = (uint64_t)(w[2] & 0xFFFFu) << 32 | w[1],
        .kind = w[2] >> 21 & 7u,
        .width = (w[4] & 0xFFFFu) + 1,
        .height = (w[5] & 0xFFFFu) + 1,
        .depth = (w[5] >> 16 & 0x3FFFu) + 1,
        .texels = (uint64_t)w[3] << 16 | (w[4] & 0xFFFFu),
    };
}

/* At most how many bytes the image spans: 16 a texel, rounded up to the
   largest blocks, and a third more for the mip chain. Too many lists a texture
   too many after a fault; too few would hide the one that failed. */
static uint64_t tex_header_span(const TexHeader *x)
{
    const uint64_t texel = 16;
    if (!x->kind) {
        return (x->texels + 1) * texel;
    }
    const uint64_t pitch = O2N_ALIGN_UP(x->width * texel, 64ull);
    const uint64_t rows = O2N_ALIGN_UP((uint64_t)x->height, 256ull);
    const uint64_t slices = x->depth > 1 ? O2N_ALIGN_UP((uint64_t)x->depth, 32ull) : 1;
    const uint64_t top = pitch * rows * slices;
    return top + top / 3;
}
