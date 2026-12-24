/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* loading_screen = ditto: the game's own loading strip (o2n/strip.h), kept in
   the game's folder on the player's card. It is recorded there from the game's
   picture, once, by a thread of its own; it never leaves the console, and is
   not in the log folder, which people send around. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "o2n/strip.h"

#define O2N_STRIP_NAME "loading-ditto.bin"

/* Before the graphics start. dir: the game's folder. Reads the recording; if
   there is none that is whole, one is wanted. */
void o2n_strip_begin(const char *dir);
/* The recording, or NULL. */
const O2nStrip *o2n_strip_saved(void);
/* It has been shown; its memory goes. */
void o2n_strip_drop(void);
bool o2n_strip_wanted(void);

/* Recording. All calls come from the graphics service's thread. */
#define O2N_STRIP_SLOTS 3u

bool o2n_striprec_start(void);
/* Whether slot can be filled again. */
bool o2n_striprec_free(uint32_t slot);
/* A picture in slot, px O2N_STRIP_PIXELS, which stay until the slot is free.
   Slots are given in turn. */
void o2n_striprec_give(uint32_t slot, const uint32_t *px, uint32_t ms);
/* The strip has gone, or the file is large enough: no more pictures. */
bool o2n_striprec_done(void);
/* The file is closed too: o2n_striprec_stop does not have to wait. */
bool o2n_striprec_over(void);
/* Waits for the thread and frees its memory. */
void o2n_striprec_stop(void);
