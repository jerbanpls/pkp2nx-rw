// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
/*
 * NSO0 modules (include/o2n/nso.h): the code files of a game's exefs.
 *
 * Header layout (0x100 bytes, public format):
 *   0x00 "NSO0"   0x0C flags: bit n (0-2) segment n is LZ4 compressed,
 *                             bit 3+n segment n carries a SHA-256
 *   0x10 + 0x10*n segment n: file offset, memory offset, size
 *                 (segments: text, ro, data; 0x3C is the BSS size)
 *   0x40 module ID (32 bytes, the first 16 are the build ID)
 *   0x60 + 4*n    stored size of segment n
 *   0x90 dynstr offset, size; 0x98 dynsym offset, size (inside ro)
 *   0xA0 + 0x20*n SHA-256 of segment n once decoded
 */
#include "o2n/nso.h"

#include <string.h>

#include "o2n/codec.h"
#include "o2n/util.h"

#define PAGE 0x1000u
#define MAX_IMAGE 0x80000000ull /* 2 GiB */
#define KNOWN_FLAGS 0x3Fu

static const char *const k_seg_name[3] = {"text", "ro", "data"};

/* Whether size bytes at off lie in a file or segment of `whole` bytes. */
static bool inside(uint32_t off, uint32_t size, uint64_t whole)
{
    return (uint64_t)off + size <= whole;
}

static O2nNsoSegment read_segment(const uint8_t *hdr, unsigned n)
{
    const uint32_t flags = o2n_rd32(hdr + 0x0C) >> n;
    const uint8_t *place = hdr + 0x10 + 0x10 * n;
    O2nNsoSegment s = {
        .file_off = o2n_rd32(place),
        .mem_off = o2n_rd32(place + 4),
        .size = o2n_rd32(place + 8),
        .file_size = o2n_rd32(hdr + 0x60 + 4 * n),
        .compressed = (flags & 1) != 0,
        .hashed = (flags & 8) != 0,
    };
    memcpy(s.hash, hdr + 0xA0 + 0x20 * n, sizeof s.hash);
    return s;
}

/* free_from: where the segment before this one ends in memory. */
static int check_segment(const O2nNsoSegment *s, unsigned n, uint64_t free_from,
                         uint64_t file_size, char *err, size_t errsz)
{
    const char *name = k_seg_name[n];
    if (!s->compressed && s->size != s->file_size)
        return o2n_refuse(err, errsz, "%s segment: stored size 0x%x differs from its size 0x%x", name,
                          s->file_size, s->size);
    if (!inside(s->file_off, s->file_size, file_size))
        return o2n_refuse(err, errsz, "%s segment runs past the end of the file", name);
    if (s->mem_off % PAGE != 0)
        return o2n_refuse(err, errsz, "%s segment starts at 0x%x, not on a page", name, s->mem_off);
    if (n == 0 && s->mem_off != 0)
        return o2n_refuse(err, errsz, "text segment starts at 0x%x, not at 0", s->mem_off);
    if (free_from > s->mem_off)
        return o2n_refuse(err, errsz, "%s segment at 0x%x lies on the one before it (ends 0x%llx)", name,
                          s->mem_off, (unsigned long long)free_from);
    return 0;
}

int o2n_nso_parse(const uint8_t *hdr, size_t hdrlen, uint64_t file_size, O2nNsoHeader *out,
                  char *err, size_t errsz)
{
    if (hdrlen < O2N_NSO_HEADER_SIZE)
        return o2n_refuse(err, errsz, "NSO header truncated (%zu bytes)", hdrlen);
    if (memcmp(hdr, "NSO0", 4) != 0)
        return o2n_refuse(err, errsz, "not an NSO0 module");

    O2nNsoHeader h;
    memset(&h, 0, sizeof(h));
    h.flags = o2n_rd32(hdr + 0x0C);
    if ((h.flags & ~KNOWN_FLAGS) != 0)
        return o2n_refuse(err, errsz, "NSO flags 0x%x have unknown bits", h.flags);

    uint64_t end = 0;
    for (unsigned n = 0; n < 3; n++) {
        h.seg[n] = read_segment(hdr, n);
        if (check_segment(&h.seg[n], n, end, file_size, err, errsz) != 0)
            return -1;
        end = (uint64_t)h.seg[n].mem_off + h.seg[n].size;
    }

    h.bss_size = o2n_rd32(hdr + 0x3C);
    memcpy(h.module_id, hdr + 0x40, 32);
    h.dynstr_off = o2n_rd32(hdr + 0x90);
    h.dynstr_size = o2n_rd32(hdr + 0x94);
    h.dynsym_off = o2n_rd32(hdr + 0x98);
    h.dynsym_size = o2n_rd32(hdr + 0x9C);
    if (!inside(h.dynstr_off, h.dynstr_size, h.seg[1].size) ||
        !inside(h.dynsym_off, h.dynsym_size, h.seg[1].size)) {
        return o2n_refuse(err, errsz, "dynamic string or symbol table lies outside the ro segment");
    }
    if (o2n_nso_image_size(&h) > MAX_IMAGE) {
        return o2n_refuse(err, errsz, "module needs 0x%llx bytes, more than 2 GiB",
                          (unsigned long long)o2n_nso_image_size(&h));
    }

    *out = h;
    return 0;
}

/* The format's last segment ends the stored part; the zeroed memory follows it. */
uint64_t o2n_nso_image_size(const O2nNsoHeader *h)
{
    const O2nNsoSegment *const data = h->seg + 2;
    return O2N_ALIGN_UP((uint64_t)data->mem_off + data->size + h->bss_size, PAGE);
}

/* Puts a segment at its place in the image and checks it. */
static int load_segment(const O2nNsoSegment *s, const char *name, const uint8_t *stored,
                        uint8_t *to, char *err, size_t errsz)
{
    long got = s->size;
    if (s->compressed)
        got = o2n_lz4_decompress(stored, s->file_size, to, s->size);
    else
        memcpy(to, stored, s->size);
    if (got != (long)s->size)
        return o2n_refuse(err, errsz, "%s segment: LZ4 gave %ld of 0x%x bytes", name, got, s->size);

    uint8_t sum[32];
    if (!s->hashed)
        return 0;
    o2n_sha256(to, s->size, sum);
    return memcmp(sum, s->hash, sizeof sum) == 0
               ? 0
               : o2n_refuse(err, errsz, "%s segment: SHA-256 does not match", name);
}

int o2n_nso_load(const O2nNsoHeader *h, const uint8_t *file, size_t filelen, uint8_t *dst,
                 size_t dstcap, char *err, size_t errsz)
{
    const uint64_t need = o2n_nso_image_size(h);
    if (dstcap < need)
        return o2n_refuse(err, errsz, "room for 0x%zx bytes, the module needs 0x%llx", dstcap,
                          (unsigned long long)need);
    for (unsigned n = 0; n < 3; n++) {
        const O2nNsoSegment *const s = h->seg + n;
        if (!inside(s->file_off, s->file_size, filelen))
            return o2n_refuse(err, errsz, "%s segment: file cut short", k_seg_name[n]);
        if (load_segment(s, k_seg_name[n], file + s->file_off, dst + s->mem_off, err, errsz) != 0)
            return -1;
    }
    return 0;
}

void o2n_build_id_hex(const uint8_t module_id[32], char out[33])
{
    char *to = out;
    /* Only the first half of the module ID is the build ID. */
    for (const uint8_t *byte = module_id; byte != module_id + 16; byte++, to += 2)
        o2n_snprintf(to, 3, "%02x", *byte);
}
