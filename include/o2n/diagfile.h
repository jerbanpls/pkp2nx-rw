/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define O2N_DIAGFILE_STEP (64u << 10)

typedef struct {
    const void *p;
    uint64_t size;
} O2nDiagSeg;

typedef struct O2nDiagFile O2nDiagFile;
typedef size_t (*O2nDiagFill)(O2nDiagFile *d, uint64_t at, uint8_t *buf, size_t max);
typedef void (*O2nDiagDone)(O2nDiagFile *d, bool ok);

struct O2nDiagFile {
    char path[96];
    uint64_t size;
    O2nDiagFill fill;
    const O2nDiagSeg *segs;
    uint32_t nsegs;
    O2nDiagDone done;
    void *ctx;
    uint32_t state;
    uint32_t writes;
    uint32_t seg;
    uint64_t at;
    uint64_t seg_at;
    uint64_t t_post;
    uint64_t t_open;
    uint64_t t_write;
    bool ok;
    void *f;
};

bool o2n_diagfile_post(O2nDiagFile *d);
bool o2n_diagfile_busy(const O2nDiagFile *d);
void o2n_diagfile_tick(void);
void o2n_diagfile_finish(uint64_t budget_ns);
