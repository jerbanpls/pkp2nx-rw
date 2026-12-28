/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* What the game's profile and the player's settings ask of the NVN layer. The
   boot fills one of these and hands it over once, before the game runs. Each
   part of the layer then takes what is its own. */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "o2n/config.h"

/* It stays as it is for the rest of the run: the layer keeps no copies of the
   lists. */
typedef struct {
    const O2nGameInfo *game; /* its lines that need no working out */
    uint32_t fps_limit;      /* 0: none */
    bool premap;             /* gpu_pool_premap */
    bool frame_gen;
    uint32_t texture_size;   /* longest side to keep, 0: all levels */
    uint32_t max_anisotropy; /* 0: as the game asks */
    float surface_bias;      /* levels sharper (below 0) for the samplers of surfaces */

    /* Shaders that load as another one, and pixel shaders that lose their
       depth output: those of the profile whose options are on. */
    struct {
        uint64_t from, to;
    } swap[O2N_SHADER_SWAP_MAX];
    uint32_t swaps;
    uint64_t depth_off[O2N_SHADER_DEPTH_OFF_MAX];
    uint32_t depth_offs;

    /* Dynamic resolution: the frame rate it is for, 0 if it is off, and the
       share of a frame that the GPU may use, in percent. */
    struct {
        uint32_t fps, aim;
    } scene;
    /* The render size that the game reads while it runs (scene_size live), and
       its floor; without dynamic resolution it stays. */
    struct {
        bool on;
        uint32_t w, h, floor_w, floor_h;
    } live;
} O2nNvnProfile;

void o2n_nvn_use_profile(const O2nNvnProfile *profile);
