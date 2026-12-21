// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/dksh_edit.h>
#include <o2n/nvn_pack.h>
#include <o2n/util.h>

bool o2n_dksh_drop_depth(uint8_t *ctl, uint32_t ctl_size, uint8_t *code, uint32_t code_size)
{
    if (ctl_size < sizeof(O2nDkshHeader) || o2n_rd32(ctl)!=O2N_DKSH_MAGIC ||
        o2n_rd32(ctl+20)!=1) return false;
    uint32_t control = o2n_rd32(ctl+8), bytes = o2n_rd32(ctl+12);
    uint32_t offset = o2n_rd32(ctl+16);
    if (control > ctl_size || bytes > code_size || offset < sizeof(O2nDkshHeader) ||
        offset > control || control-offset < 52) return false;
    uint8_t *program = ctl+offset;
    uint32_t entry = o2n_rd32(program+4);
    if (entry > bytes || bytes-entry < 80 || o2n_rd32(program)!=1 ||
        o2n_rd32(program+44)!=0x087f6080 || o2n_rd32(program+48)!=0x11) return false;
    uint8_t *header = code+entry;
    if ((header[0]&31)!=2 || !(header[76]&2)) return false;

    unsigned colors = 0;
    for (uint32_t channels=o2n_rd32(header+72); channels; channels>>=4)
        if (channels & 15) ++colors;
    header[76] &= ~2u;
    o2n_wr32(program+48,0);
    if (colors >= 3) o2n_wr32(program+44,0x20806080);
    return true;
}
