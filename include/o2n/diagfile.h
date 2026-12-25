/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Large diagnostic files (screen dumps and the like), written to the card a
   piece at a time by the main thread, so the graphics thread that made the
   data never waits for the card. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Bytes written in one tick at most. */
#define O2N_DIAGFILE_STEP (256u << 10)

/* A stretch of memory that goes into the file as it is. */
typedef struct {
    const void *p;
    size_t size;
} O2nDiagSeg;

typedef struct O2nDiagFile O2nDiagFile;

/* Makes up to max bytes of the file from offset at; answers how many, 0 is an error. */
typedef size_t (*O2nDiagFill)(O2nDiagFile *file, uint64_t at, uint8_t *buf, size_t max);
/* Told on the writing thread that the file is closed. */
typedef void (*O2nDiagDone)(O2nDiagFile *file, bool ok);

struct O2nDiagFile {
    /* Filled in by the sender. All memory named here stays as it is until
       o2n_diagfile_busy answers false. */
    char path[96];
    uint64_t size;           /* of the whole file */
    O2nDiagFill fill;        /* NULL: write segs one after another */
    const O2nDiagSeg *segs;  /* what the file is made of, without fill */
    uint32_t nsegs;
    O2nDiagDone done;        /* or NULL */
    void *ctx;

    /* The writer's own. state is atomic: 1 from post until the file is closed. */
    uint32_t state, writes;
    uint32_t seg;                      /* the segment being written ... */
    uint64_t at, seg_at;               /* ... the place in the file and in the segment */
    uint64_t t_post, t_write;          /* times for the log line */
    bool ok;
    void *f;
};

/* Sender (one thread): queue a file; false if it is still busy or the queue is full. */
bool o2n_diagfile_post(O2nDiagFile *file);
bool o2n_diagfile_busy(const O2nDiagFile *file);

/* Main thread: one piece per tick; at the end of the run, all of it within the budget. */
void o2n_diagfile_tick(void);
void o2n_diagfile_finish(uint64_t budget_ns);
