// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
/*
 * main.npdm (include/o2n/npdm.h): a program's metadata.
 *
 * Layout (public format):
 *   META at 0: 0x0C flags (bit 0 64-bit, bits 1-3 address space),
 *     0x0E main thread priority, 0x0F main thread core, 0x10 a word that is
 *     reserved on Switch 1, 0x14 system resource size, 0x18 version,
 *     0x1C main thread stack size, 0x20 name (16 bytes),
 *     0x70/0x74 ACI0 offset/size, 0x78/0x7C ACID offset/size.
 *   ACI0: 0x10 program ID, 0x30/0x34 kernel capabilities offset/size
 *     (relative to the ACI0).
 *   ACID: a signature area, then the "ACID" magic: 0x200 bytes of signature
 *     and key on Switch 1, 0x300 on Switch 2.
 *
 * Kernel capabilities are 32-bit words; the run of ones at the bottom gives
 * the type. Read here: 3 ones thread info, 4 ones permitted SVCs (24 per
 * word, the top 3 bits pick which 24), 14 ones kernel version. Other types
 * are not needed and are skipped.
 */
#include "o2n/npdm.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define META_SIZE 0x80u
#define ACI_HEADER 0x40u

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint64_t le64(const uint8_t *p)
{
    return (uint64_t)le32(p) | (uint64_t)le32(p + 4) << 32;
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

/* [off, off + size) lies inside [0, len). */
static int inside(uint64_t off, uint64_t size, uint64_t len)
{
    return off <= len && size <= len - off;
}

static unsigned low_ones(uint32_t w)
{
    unsigned n = 0;
    while (n < 32 && (w >> n & 1)) n++;
    return n;
}

static void read_caps(O2nNpdm *n, const uint8_t *caps, uint32_t count)
{
    for (uint32_t i = 0; i < count; i++) {
        uint32_t w = le32(caps + 4 * i);
        switch (low_ones(w)) {
        case 3: /* thread info */
            n->has_thread_info = true;
            n->lowest_priority = (w >> 4) & 0x3F;
            n->highest_priority = (w >> 10) & 0x3F;
            n->min_core = (w >> 16) & 0xFF;
            n->max_core = (w >> 24) & 0xFF;
            break;
        case 4: { /* permitted SVCs */
            uint32_t mask = (w >> 5) & 0xFFFFFF, base = (w >> 29) * 24;
            for (uint32_t b = 0; b < 24; b++) {
                uint32_t svc = base + b;
                if (mask >> b & 1 && svc < 0xC0) n->syscalls[svc / 8] |= (uint8_t)(1u << (svc % 8));
            }
            break;
        }
        case 14: /* kernel version */
            n->kernel_version = w >> 15;
            break;
        default:
            break;
        }
    }
}

int o2n_npdm_parse(const uint8_t *data, size_t len, O2nNpdm *out, char *err, size_t errsz)
{
    if (len < META_SIZE || memcmp(data, "META", 4) != 0) {
        return fail(err, errsz, "NPDM: the file does not start with a META block");
    }

    O2nNpdm n;
    memset(&n, 0, sizeof(n));
    n.flags = data[0x0C];
    n.is_64bit = n.flags & 1;
    n.address_space = (n.flags >> 1) & 7;
    n.main_priority = data[0x0E];
    n.main_core = data[0x0F];
    n.meta_unknown10 = le32(data + 0x10);
    n.system_resource = le32(data + 0x14);
    n.version = le32(data + 0x18);
    n.main_stack_size = le32(data + 0x1C);
    memcpy(n.name, data + 0x20, 16);
    n.name[16] = '\0';

    uint32_t aci = le32(data + 0x70), aci_size = le32(data + 0x74);
    uint32_t acid = le32(data + 0x78), acid_size = le32(data + 0x7C);

    if (aci_size < ACI_HEADER || !inside(aci, aci_size, len)) {
        return fail(err, errsz, "NPDM: ACI0 at 0x%x (0x%x bytes) does not fit", aci, aci_size);
    }
    if (memcmp(data + aci, "ACI0", 4) != 0) {
        return fail(err, errsz, "NPDM: no ACI0 header at 0x%x", aci);
    }
    n.program_id = le64(data + aci + 0x10);

    /* The ACID's magic follows its signature area; its size tells Switch 1
       from Switch 2. The Switch 1 place is looked at first. */
    static const uint32_t sig_areas[2] = {0x200, 0x300};
    bool found = false;
    if (inside(acid, acid_size, len)) {
        for (int i = 0; i < 2 && !found; i++) {
            uint32_t at = sig_areas[i];
            if (at + 4 <= acid_size && memcmp(data + acid + at, "ACID", 4) == 0) {
                n.acid_sig_area = at;
                n.switch2 = at == 0x300;
                found = true;
            }
        }
    }
    if (!found) {
        return fail(err, errsz, "NPDM: no ACID header after a 0x200 or 0x300 byte signature area");
    }

    /* Capabilities outside the ACI0 are left out rather than refused. */
    uint32_t caps_off = le32(data + aci + 0x30), caps_size = le32(data + aci + 0x34);
    if (inside(caps_off, caps_size, aci_size)) {
        read_caps(&n, data + aci + caps_off, caps_size / 4);
    }

    *out = n;
    return 0;
}
