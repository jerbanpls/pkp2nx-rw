// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The Audio filters row. The sound engine runs two kinds of filter for every
// voice that plays, on the thread for sound; rain and water have many voices.
// Quicker code for both is in audio.inc. Each is entered after the first
// instruction of the game's own.

//! base = 0x430
//! option = audio:game off Sound effects code: The game's
//! option = audio:fast on Sound effects code: Faster
//! note = audio:game The game's own code for echo and muffled sound. Only to compare
//! note = audio:fast The same sound with less work for the processor
//! patch = @audio:fast main+0x1354ec4 0xbc424d00 b:{one_channel} a voice with one channel
//! patch = @audio:fast main+0x1355504 0x91009008 b:{side_by_side} channels side by side

        .set    BACK_TO_GAME, game_loop
        .include "audio.inc"

game_loop:                                      // the instruction replaced
        add     x8, x0, #INPUTS
        b       main_1355508
