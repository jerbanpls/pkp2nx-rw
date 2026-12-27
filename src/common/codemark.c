// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/codemark.h>

#include <stdlib.h>
#include <string.h>

/* mark: a hash of each unit, 0 for none. Only groups with marks have them. */
typedef struct O2nCodeGroup {
    uint16_t *mark;
    uint32_t marked, given;
} Group;

bool o2n_code_marks_make(O2nCodeMarks *m, uint64_t size)
{
    const uint64_t each = (uint64_t)O2N_CODE_UNIT * O2N_CODE_GROUP;
    const uint64_t groups = size / each + (size % each != 0);
    Group *const made = calloc(groups ? groups : 1, sizeof(*made));
    *m = (O2nCodeMarks){.group = made, .groups = made ? groups : 0};
    return made != NULL;
}

void o2n_code_marks_end(O2nCodeMarks *m)
{
    for (uint64_t g = 0; g < m->groups; g++) {
        free(m->group[g].mark);
    }
    free(m->group);
    *m = (O2nCodeMarks){0};
}

/* Of the 256 bytes at p; never 0. */
static uint16_t unit_hash(const uint8_t *p)
{
    uint64_t h = 0x9e3779b97f4a7c15ull;
    for (uint32_t i = 0; i < O2N_CODE_UNIT; i += 8) {
        uint64_t word;
        memcpy(&word, p + i, sizeof(word));
        h = (h ^ word) * 0xff51afd7ed558ccdull;
        h ^= h >> 32;
    }
    const uint16_t mark = (uint16_t)(h ^ h >> 16);
    return mark ? mark : 1;
}

/* The group of a unit, NULL past the end. */
static Group *group_of(const O2nCodeMarks *m, uint64_t unit)
{
    const uint64_t g = unit / O2N_CODE_GROUP;
    return g < m->groups ? &m->group[g] : NULL;
}

/* Sets a unit's mark, or takes it away with 0. A group's last one frees them. */
static void put(Group *g, uint64_t unit, uint16_t mark)
{
    if (!g->mark && mark) {
        g->mark = calloc(O2N_CODE_GROUP, sizeof(*g->mark));
    }
    if (!g->mark) {
        return; /* without memory the unit stays unmarked, and its code stays */
    }
    uint16_t *const at = &g->mark[unit % O2N_CODE_GROUP];
    g->marked += (mark != 0) - (*at != 0);
    *at = mark;
    if (!g->marked) {
        free(g->mark);
        g->mark = NULL;
    }
}

void o2n_code_mark(O2nCodeMarks *m, const uint8_t *pool, uint64_t off, uint64_t size)
{
    const uint64_t end = (off + size + O2N_CODE_UNIT - 1) / O2N_CODE_UNIT;
    for (uint64_t u = off / O2N_CODE_UNIT; u < end; u++) {
        Group *const g = group_of(m, u);
        if (g) {
            put(g, u, unit_hash(pool + u * O2N_CODE_UNIT));
        }
    }
}

bool o2n_code_all_marked(O2nCodeMarks *m, const uint8_t *pool, uint64_t off, uint64_t size)
{
    const uint64_t first = off / O2N_CODE_UNIT, end = (off + size) / O2N_CODE_UNIT;
    for (uint64_t u = first; u < end; u++) { /* mostly one is missing: that needs no hashes */
        const Group *const g = group_of(m, u);
        if (!g || !g->mark || !g->mark[u % O2N_CODE_GROUP]) {
            return false;
        }
    }
    bool all = true;
    for (uint64_t u = first; u < end; u++) {
        Group *const g = group_of(m, u);
        if (g->mark[u % O2N_CODE_GROUP] != unit_hash(pool + u * O2N_CODE_UNIT)) {
            put(g, u, 0);
            m->stale++;
            all = false;
            if (!g->mark) {
                u |= O2N_CODE_GROUP - 1; /* that was its last */
            }
        }
    }
    return all;
}

void o2n_code_given(O2nCodeMarks *m, uint64_t off, uint64_t size)
{
    const uint64_t end = (off + size) / O2N_CODE_UNIT;
    for (uint64_t u = off / O2N_CODE_UNIT; u < end; u++) {
        Group *const g = group_of(m, u);
        if (!g) {
            return;
        }
        put(g, u, 0);
        if (u + 1 == end || (u + 1) % O2N_CODE_GROUP == 0) {
            __atomic_fetch_add(&g->given, 1, __ATOMIC_RELAXED);
        }
    }
}

uint32_t o2n_code_times_given(const O2nCodeMarks *m, uint64_t off)
{
    const Group *const g = group_of(m, off / O2N_CODE_UNIT);
    return g ? __atomic_load_n(&g->given, __ATOMIC_RELAXED) : 0;
}
