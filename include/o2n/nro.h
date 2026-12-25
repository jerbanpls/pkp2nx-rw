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

#define O2N_RO_RC(description) (22u | (description) << 9) /* 22 is ro's module number */

enum {
    O2N_RO_RC_OUT_OF_ADDRESS_SPACE = O2N_RO_RC(2),
    O2N_RO_RC_ALREADY_LOADED = O2N_RO_RC(3),
    O2N_RO_RC_INVALID_NRO = O2N_RO_RC(4),
    O2N_RO_RC_INVALID_NRR = O2N_RO_RC(6),
    O2N_RO_RC_TOO_MANY_NRO = O2N_RO_RC(7),
    O2N_RO_RC_TOO_MANY_NRR = O2N_RO_RC(8),
    O2N_RO_RC_INTERNAL = O2N_RO_RC(1023), /* anything else */
    O2N_RO_RC_INVALID_ADDRESS = O2N_RO_RC(1025),
    O2N_RO_RC_INVALID_SIZE = O2N_RO_RC(1026),
    O2N_RO_RC_NOT_LOADED = O2N_RO_RC(1028),
    O2N_RO_RC_NOT_REGISTERED = O2N_RO_RC(1029),
};

/* ---- limits ---- */

#define O2N_RO_PAGE         0x1000ull       /* what all sizes are multiples of */
#define O2N_RO_MAX_NRO      64              /* modules loaded at a time */
#define O2N_RO_MAX_NRR      64              /* hash lists registered at a time */
#define O2N_RO_MAX_IDS      32              /* different modules that get a number in a run */
#define O2N_RO_BRANCH_REACH 0x8000000ull    /* how far a b instruction can jump */
#define O2N_RO_MAP_TRIES    4               /* before a mapping that fails is given up */

/* ---- types ---- */

/* A stretch of memory; a size of 0: none. */
typedef struct { uint64_t addr, size; } O2nRoRange;

/* A stretch shown a second time at dst, as code. */
typedef struct {
    uint64_t dst;
    O2nRoRange src;
} O2nRoAlias;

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
    uint8_t build_id[32];       /* its own, from its header */
    char name[12];              /* nro0, nro1, ... */
} O2nRoModule;

/* The system, as the loader needs it. */
typedef struct {
    /* the game's memory: make it there; keep two stretches from being taken away
       (both empty: let go); whether it can become code; whether it can be read */
    uint32_t (*commit)(O2nRoRange r);
    void (*hold)(O2nRoRange image, O2nRoRange bss);
    bool (*plain)(O2nRoRange r);
    bool (*readable)(O2nRoRange r);
    void (*digest)(O2nRoRange r, uint8_t out[32]); /* SHA-256 */
    /* zeroed pages for code of ours */
    void *(*code_pages)(uint64_t bytes);
    void (*free_pages)(void *pages);
    /* addresses: from claim to settle the room found stays free */
    void (*claim)(void);
    uint64_t (*room)(uint64_t bytes); /* 0: none */
    void (*settle)(void);
    /* mapping code */
    uint32_t (*show)(O2nRoAlias a);
    uint32_t (*hide)(O2nRoAlias a);
    uint32_t (*protect)(O2nRoRange r, uint32_t perm);
    /* may be NULL: keep a copy of the module, as far as its record is filled */
    void (*save)(const O2nRoModule *m);
} O2nRoOps;

/* What every module gets. The lists stay the caller's and are valid for the whole run. */
typedef struct {
    const O2nPatch *at;
    uint32_t n;
} O2nRoPlaces;

typedef struct {
    O2nRewriteOptions opt;        /* what the rewriting is allowed to change */
    O2nRoPlaces patches;
    O2nPatchTextFn text;          /* where the code of the first modules is */
    O2nRoPlaces game_log, probes; /* these lead into the runtime */
} O2nRoPlan;

/* All that the loader keeps. */
typedef struct {
    O2nRoRange lists[O2N_RO_MAX_NRR]; /* the registered NRRs, in the game's memory */
    O2nRoModule mod[O2N_RO_MAX_NRO];  /* those loaded; base 0: a free place */
    uint8_t ids[O2N_RO_MAX_IDS][32];  /* build ID by number: the 5 of nro5 */
    uint32_t nids;                    /* how many */
    O2nRoPlan plan;
    struct {
        const O2nHookDef *at;
        uint32_t n;
    } by_name;                        /* functions replaced by name */
    struct {
        uint64_t game_log, probes;    /* what the plan's hooks call */
    } enter;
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

/* 0 and the module's header, or a result with the reason in err. */
int o2n_nro_parse(const uint8_t *img, uint64_t nro_size, uint64_t bss_size,
                  O2nNsoHeader *out, char *err, size_t errsz);
/* table, count: where the hashes are */
int o2n_nrr_parse(const uint8_t *nrr, uint64_t size,
                  uint32_t *table, uint32_t *count, char *err, size_t errsz);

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
