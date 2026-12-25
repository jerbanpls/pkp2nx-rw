// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/dksh_edit.h>
#include <o2n/nvn_pack.h>
#include <o2n/util.h>

/* Words of a program's entry in the control part. */
enum { PROG_STAGE=0, PROG_CODE=4, PROG_DEPTH=44, PROG_DEPTH_ON=48, PROG_SIZE=52 };
/* Of the shader header, which starts the program's code. */
enum { SPH_OUTPUTS=72, SPH_FLAGS=76, SPH_SIZE=80, SPH_WRITES_DEPTH=2 };

static bool fits(uint32_t offset, uint32_t need, uint32_t size)
{
    return offset <= size && need <= size-offset;
}

/* A file with one program, all of it inside the two parts that are here. */
static bool one_program(const O2nDkshHeader *h, uint32_t control_size, uint32_t code_size)
{
    return h->magic == O2N_DKSH_MAGIC && h->program_count == 1 &&
           h->control_size <= control_size && h->code_size <= code_size &&
           h->programs_offset >= sizeof *h &&
           fits(h->programs_offset,PROG_SIZE,h->control_size);
}

/* A pixel shader that deko3d's compiler set up to write depth. */
static bool writes_depth(const uint8_t *program, const uint8_t *sph)
{
    return o2n_rd32(program+PROG_STAGE)==1 && o2n_rd32(program+PROG_DEPTH)==0x087f6080 &&
           o2n_rd32(program+PROG_DEPTH_ON)==0x11 && (sph[0]&31)==2 &&
           (sph[SPH_FLAGS] & SPH_WRITES_DEPTH);
}

static unsigned colour_outputs(const uint8_t *sph)
{
    unsigned used = 0;
    for (uint32_t masks=o2n_rd32(sph+SPH_OUTPUTS); masks; masks>>=4) used += (masks&15) != 0;
    return used;
}

bool o2n_dksh_drop_depth(uint8_t *control, uint32_t control_size,
                         uint8_t *code, uint32_t code_size)
{
    O2nDkshHeader file;
    if (control_size < sizeof file) return false;
    __builtin_memcpy(&file,control,sizeof file);
    if (!one_program(&file,control_size,code_size)) return false;
    uint8_t *const program = control+file.programs_offset;
    const uint32_t entry = o2n_rd32(program+PROG_CODE);
    if (!fits(entry,SPH_SIZE,file.code_size)) return false;
    uint8_t *const sph = code+entry;
    if (!writes_depth(program,sph)) return false;

    sph[SPH_FLAGS] &= (uint8_t)~SPH_WRITES_DEPTH;
    o2n_wr32(program+PROG_DEPTH_ON,0);
    if (colour_outputs(sph) >= 3) o2n_wr32(program+PROG_DEPTH,0x20806080);
    return true;
}
