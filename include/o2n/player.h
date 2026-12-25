/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* A video decoder of the SDK that the runtime replaces whole, as boot sees it. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "o2n/hook.h"

typedef struct {
    const O2nHookDef *hooks;  /* the decoder's functions, and ours for them */
    const bool *may_lack;     /* for each: a game need not have it. NULL: it needs all */
    uint32_t hook_count;
    const O2nHookSym *needs;  /* what ours call in the SDK, */
    uint32_t need_count;
    void *sdk;                /* and where the addresses go before a hook runs */
    bool (*start)(void);      /* starts its worker; before the game's first thread */
} O2nPlayer;

/* The game's two: its movie player (movie.c) and its video decoder (vdec.c). */
extern const O2nPlayer g_o2n_movie_player, g_o2n_vdec_player;
