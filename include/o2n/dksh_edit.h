/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Changes to a compiled shader before it is used (game.ini shader_depth_off). */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Makes a pixel shader no longer write its own depth; false if it did not. */
bool o2n_dksh_drop_depth(uint8_t *control, uint32_t control_size,
                         uint8_t *code, uint32_t code_size);
