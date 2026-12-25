/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Modules the game loads while it runs (NRO files, vouched for by NRR hash
   lists): the work of the ro service, plus the rewriting, hooks and patches
   each module gets before it is mapped. What touches the system goes through
   O2nRoOps. */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/nso.h"     /* O2nNsoHeader */
#include "o2n/rewrite.h" /* O2nRewriteOptions, O2nRewriteStats */
#include "o2n/hook.h"    /* O2nHookDef */
#include "o2n/patch.h"   /* O2nPatch, O2nPatchTextFn */

/* ---- results, as the ro service numbers them ---- */

#define O2N_RO_RC(d) (((uint32_t)(d) << 9) | 22u) /* module 22 */

/* bad input */
#define O2N_RO_RC_INVALID_NRO          O2N_RO_RC(4)
#define O2N_RO_RC_INVALID_NRR          O2N_RO_RC(6)
#define O2N_RO_RC_INVALID_ADDRESS      O2N_RO_RC(1025)
#define O2N_RO_RC_INVALID_SIZE         O2N_RO_RC(1026)
/* wrong state */
#define O2N_RO_RC_ALREADY_LOADED       O2N_RO_RC(3)
#define O2N_RO_RC_NOT_LOADED           O2N_RO_RC(1028)
#define O2N_RO_RC_NOT_REGISTERED       O2N_RO_RC(1029)
/* no room */
#define O2N_RO_RC_OUT_OF_ADDRESS_SPACE O2N_RO_RC(2)
#define O2N_RO_RC_TOO_MANY_NRO         O2N_RO_RC(7)
#define O2N_RO_RC_TOO_MANY_NRR         O2N_RO_RC(8)
/* anything else */
#define O2N_RO_RC_INTERNAL             O2N_RO_RC(1023)

/* ---- limits ---- */

#define O2N_RO_PAGE         0x1000ull
#define O2N_RO_MAX_NRO      64              /* modules loaded at once */
#define O2N_RO_MAX_NRR      64              /* hash lists at once */
#define O2N_RO_MAX_IDS      32              /* build IDs remembered */
#define O2N_RO_MAP_TRIES    4               /* addresses tried */
#define O2N_RO_BRANCH_REACH (128ull << 20)  /* how far a branch goes */

/* ---- types ---- */

/* A checked NRO image. */
typedef struct {
    O2nNsoHeader hdr;           /* its segments */
    uint64_t image_size;        /* bytes once loaded */
} O2nNro;

/* The system, as the loader needs it. */
typedef struct {
    void *ctx;                  /* handed to each function */
    /* memory of the game */
    uint32_t (*commit)(void *ctx, uint64_t addr, uint64_t size);
    void (*hold)(void *ctx, uint64_t a, uint64_t a_size, uint64_t b, uint64_t b_size);
    bool (*plain)(void *ctx, uint64_t addr, uint64_t size);
    bool (*readable)(void *ctx, uint64_t addr, uint64_t size);
    /* helpers */
    void (*sha256)(void *ctx, const void *data, uint64_t size, uint8_t out[32]);
    void *(*alloc)(void *ctx, uint64_t size);
    void (*release)(void *ctx, void *p);
    void (*lock)(void *ctx, bool on);
    /* mapping code */
    uint64_t (*find)(void *ctx, uint64_t size);
    uint32_t (*map)(void *ctx, uint64_t dst, uint64_t src, uint64_t size);
    uint32_t (*unmap)(void *ctx, uint64_t dst, uint64_t src, uint64_t size);
    uint32_t (*protect)(void *ctx, uint64_t addr, uint64_t size, uint32_t perm);
    /* keep a copy of a module */
    void (*save)(void *ctx, const void *img, uint64_t size,
                 const uint8_t build_id[32], const char *name);
} O2nRoOps;

/* A registered hash list. */
typedef struct {
    uint64_t addr;              /* in the game's memory */
    uint64_t size;
} O2nRoNrr;

/* A loaded module. */
typedef struct {
    uint64_t base;              /* address returned to the game */
    uint64_t start;             /* first mapped address */
    uint64_t nro_src;           /* the game's image */
    uint64_t nro_size;
    uint64_t bss_src;           /* and bss memory */
    uint64_t bss_size;
    void *patch_mem;            /* code we added */
    uint64_t patch_size;        /* its size */
    uint64_t text_size;         /* segment sizes */
    uint64_t ro_size;
    uint8_t build_id[32];
    char name[12];              /* nro0, nro1, ... */
} O2nRoModule;

/* All that the loader keeps. */
typedef struct {
    O2nRoNrr nrr[O2N_RO_MAX_NRR];
    O2nRoModule mod[O2N_RO_MAX_NRO];
    uint8_t ids[O2N_RO_MAX_IDS][32];  /* build IDs seen */
    uint32_t nids;                    /* how many */
    O2nRewriteOptions opt;            /* how code is rewritten */
    const O2nHookDef *hooks;          /* functions replaced by name */
    uint32_t hook_count;
    const O2nPatch *patches;          /* the profile's */
    uint32_t patch_count;
    O2nPatchTextFn text;              /* where other modules' code is */
    void *text_ctx;
    const O2nPatch *game_log;         /* game_log and probe lines */
    const O2nPatch *probe;
    uint32_t game_log_count;
    uint32_t probe_count;
    uint64_t game_log_target;         /* what their hooks call */
    uint64_t probe_target;
} O2nRo;

/* What a load did, for the log. */
typedef struct {
    O2nRewriteStats st;         /* instructions rewritten */
    uint64_t patch_used;        /* bytes of added code */
    int hooks;                  /* functions replaced */
    int patches;                /* profile patches applied */
    int entries;                /* game_log and probe hooks */
    uint32_t map_retries;       /* addresses that failed */
    int slot;                   /* index in mod[] */
} O2nRoLoadInfo;

/* ---- checking files ---- */

/* 0, or a result with the reason in err. */
int o2n_nro_parse(const uint8_t *img, uint64_t nro_size, uint64_t bss_size,
                  O2nNro *out, char *err, size_t errsz);
/* table, count: where the hashes are */
int o2n_nrr_parse(const uint8_t *nrr, uint64_t size,
                  uint32_t *table, uint32_t *count, char *err, size_t errsz);

/* ---- what every module gets ---- */

/* Places of the profile; the list stays the caller's and is valid for the whole run. */
typedef struct {
    const O2nPatch *at;
    uint32_t n;
} O2nRoPlaces;

typedef struct {
    const O2nRewriteOptions *opt; /* copied */
    O2nRoPlaces patches;
    O2nPatchTextFn text;          /* where the code of the first modules is */
    O2nRoPlaces game_log, probes; /* these lead into the runtime */
} O2nRoPlan;

/* Once, before the game runs: from then on the runtime can answer for ldr:ro. */
void o2n_ro_setup(const O2nRoPlan *plan);
struct O2nIpcRoReq;
uint32_t o2n_ro_answer(struct O2nIpcRoReq *q); /* o2n/ipc.h; its thread waits for it */

/* ---- the service's requests ---- */

/* hash lists */
uint32_t o2n_ro_register(O2nRo *ro, const O2nRoOps *ops, uint64_t addr,
                         uint64_t size, char *err, size_t errsz);
uint32_t o2n_ro_unregister(O2nRo *ro, uint64_t addr);
/* load a module; *out: its base */
uint32_t o2n_ro_map(O2nRo *ro, const O2nRoOps *ops,
                    uint64_t nro_addr, uint64_t nro_size,
                    uint64_t bss_addr, uint64_t bss_size,
                    uint64_t *out, O2nRoLoadInfo *info, char *err, size_t errsz);
/* and unload it */
uint32_t o2n_ro_unmap(O2nRo *ro, const O2nRoOps *ops, uint64_t base,
                      int *slot, char *err, size_t errsz);
