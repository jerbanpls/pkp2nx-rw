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

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "o2n/codec.h"

#define PAGE 0x1000u
#define MAX_IMAGE 0x80000000ull /* 2 GiB */
#define KNOWN_FLAGS 0x3Fu

static const char *const k_seg_name[3] = {"text", "ro", "data"};

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static int fail(char *err, size_t errsz, const char *fmt, ...)
{
    if (err && errsz) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(err, errsz, fmt, ap);
        va_end(ap);
    }
    return -1;
}

static uint64_t round_page(uint64_t v)
{
    return (v + PAGE - 1) & ~(uint64_t)(PAGE - 1);
}

int o2n_nso_parse(const uint8_t *hdr, size_t hdrlen, uint64_t file_size, O2nNsoHeader *out,
                  char *err, size_t errsz)
{
    if (hdrlen < O2N_NSO_HEADER_SIZE) {
        return fail(err, errsz, "NSO header truncated (%zu bytes)", hdrlen);
    }
    if (memcmp(hdr, "NSO0", 4) != 0) {
        return fail(err, errsz, "not an NSO0 module");
    }

    O2nNsoHeader h;
    memset(&h, 0, sizeof(h));
    h.flags = le32(hdr + 0x0C);
    if (h.flags & ~KNOWN_FLAGS) {
        return fail(err, errsz, "NSO flags 0x%x have unknown bits", h.flags);
    }

    uint64_t prev_end = 0;
    for (int n = 0; n < 3; n++) {
        O2nNsoSegment *s = &h.seg[n];
        const uint8_t *e = hdr + 0x10 + 0x10 * n;
        s->file_off = le32(e);
        s->mem_off = le32(e + 4);
        s->size = le32(e + 8);
        s->file_size = le32(hdr + 0x60 + 4 * n);
        s->compressed = (h.flags >> n) & 1;
        s->hashed = (h.flags >> (3 + n)) & 1;
        memcpy(s->hash, hdr + 0xA0 + 0x20 * n, 32);

        if (!s->compressed && s->file_size != s->size) {
            return fail(err, errsz, "%s segment: stored size 0x%x differs from its size 0x%x",
                        k_seg_name[n], s->file_size, s->size);
        }
        if ((uint64_t)s->file_off + s->file_size > file_size) {
            return fail(err, errsz, "%s segment runs past the end of the file", k_seg_name[n]);
        }
        if (s->mem_off % PAGE) {
            return fail(err, errsz, "%s segment starts at 0x%x, not on a page", k_seg_name[n],
                        s->mem_off);
        }
        if (n == 0 && s->mem_off != 0) {
            return fail(err, errsz, "text segment starts at 0x%x, not at 0", s->mem_off);
        }
        if (s->mem_off < prev_end) {
            return fail(err, errsz, "%s segment at 0x%x lies on the one before it (ends 0x%llx)",
                        k_seg_name[n], s->mem_off, (unsigned long long)prev_end);
        }
        prev_end = (uint64_t)s->mem_off + s->size;
    }

    h.bss_size = le32(hdr + 0x3C);
    memcpy(h.module_id, hdr + 0x40, 32);
    h.dynstr_off = le32(hdr + 0x90);
    h.dynstr_size = le32(hdr + 0x94);
    h.dynsym_off = le32(hdr + 0x98);
    h.dynsym_size = le32(hdr + 0x9C);
    uint64_t ro = h.seg[1].size;
    if ((uint64_t)h.dynstr_off + h.dynstr_size > ro || (uint64_t)h.dynsym_off + h.dynsym_size > ro) {
        return fail(err, errsz, "dynamic string or symbol table lies outside the ro segment");
    }
    if (o2n_nso_image_size(&h) > MAX_IMAGE) {
        return fail(err, errsz, "module needs 0x%llx bytes, more than 2 GiB",
                    (unsigned long long)o2n_nso_image_size(&h));
    }

    *out = h;
    return 0;
}

uint64_t o2n_nso_image_size(const O2nNsoHeader *h)
{
    /* Segments are in order, so data ends the image; BSS follows it. */
    const O2nNsoSegment *d = &h->seg[2];
    return round_page((uint64_t)d->mem_off + d->size + h->bss_size);
}

int o2n_nso_load(const O2nNsoHeader *h, const uint8_t *file, size_t filelen, uint8_t *dst,
                 size_t dstcap, char *err, size_t errsz)
{
    uint64_t need = o2n_nso_image_size(h);
    if (dstcap < need) {
        return fail(err, errsz, "room for 0x%zx bytes, the module needs 0x%llx", dstcap,
                    (unsigned long long)need);
    }
    for (int n = 0; n < 3; n++) {
        const O2nNsoSegment *s = &h->seg[n];
        if ((uint64_t)s->file_off + s->file_size > filelen) {
            return fail(err, errsz, "%s segment: file cut short", k_seg_name[n]);
        }
        const uint8_t *from = file + s->file_off;
        uint8_t *to = dst + s->mem_off;
        if (s->compressed) {
            long got = o2n_lz4_decompress(from, s->file_size, to, s->size);
            if (got != (long)s->size) {
                return fail(err, errsz, "%s segment: LZ4 gave %ld of 0x%x bytes", k_seg_name[n],
                            got, s->size);
            }
        } else {
            memcpy(to, from, s->size);
        }
        if (s->hashed) {
            uint8_t digest[32];
            o2n_sha256(to, s->size, digest);
            if (memcmp(digest, s->hash, 32) != 0) {
                return fail(err, errsz, "%s segment: SHA-256 does not match", k_seg_name[n]);
            }
        }
    }
    return 0;
}

void o2n_build_id_hex(const uint8_t module_id[32], char out[33])
{
    static const char digits[] = "0123456789abcdef";
    for (int i = 0; i < 16; i++) {
        out[2 * i] = digits[module_id[i] >> 4];
        out[2 * i + 1] = digits[module_id[i] & 15];
    }
    out[32] = '\0';
}
