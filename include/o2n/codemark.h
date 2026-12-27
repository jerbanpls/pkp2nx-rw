/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Which 256-byte units of a shader code pool have a key, so that their memory
   can go back. A unit is marked with a hash of what it held then: a game that
   frees shaders puts others in the same place, and those have no key yet. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define O2N_CODE_UNIT 256u
#define O2N_CODE_GROUP 256u /* units of a group, whose marks are made together: 64 KiB */

typedef struct {
    struct O2nCodeGroup *group; /* one for each 64 KiB of the pool, NULL: not made */
    uint64_t groups;
    uint64_t stale; /* marks found to be of code that is not there any more */
} O2nCodeMarks;

/* For a pool of so many bytes. False: no memory. */
bool o2n_code_marks_make(O2nCodeMarks *m, uint64_t size);
void o2n_code_marks_end(O2nCodeMarks *m);

/* The code at [off, off + size) of the pool, which starts at `pool`, has its
   key. off is a multiple of the unit; size is rounded up to one. */
void o2n_code_mark(O2nCodeMarks *m, const uint8_t *pool, uint64_t off, uint64_t size);

/* Whether every unit of [off, off + size), multiples of the unit, is marked
   and still holds what it held then. A mark that is not true any more goes. */
bool o2n_code_all_marked(O2nCodeMarks *m, const uint8_t *pool, uint64_t off, uint64_t size);

/* Those units' memory went back: new code there needs a key again. */
void o2n_code_given(O2nCodeMarks *m, uint64_t off, uint64_t size);

/* How often memory around `off` went back. Any thread. */
uint32_t o2n_code_times_given(const O2nCodeMarks *m, uint64_t off);
