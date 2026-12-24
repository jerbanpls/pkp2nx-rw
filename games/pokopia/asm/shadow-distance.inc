// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Nearer shadows, for versions/*/asm/36-shadow-distance.s. All distances of
// the shadow cascades are multiplied by one factor after the game has loaded
// them. s16 is free in all these places; the flags are not.

        .macro  distance name, factor

// First setup: s0, s2 two splits, s1 the end. Then the replaced store.
\name\()_first:
        fmov    s16, #\factor
        fmul    s0, s0, s16
        fmul    s2, s2, s16
        fmul    s1, s1, s16
        stp     s1, s1, [x29, #-16]
        b       FIRST_LOADED

// Its last split, with four cascades.
\name\()_first_last:
        ldr     s3, [x19, #0xdc4]
        fmov    s16, #\factor
        fmul    s3, s3, s16
        b       FIRST_LAST_LOADED

// Second setup: s1, s2 the splits, s0 the end.
\name\()_second:
        fmov    s16, #\factor
        fmul    s1, s1, s16
        fmul    s2, s2, s16
        fmul    s0, s0, s16
        fmov    s4, s0
        b       SECOND_LOADED

\name\()_second_last:
        ldr     s1, [x19, #0xdc4]
        fmov    s16, #\factor
        fmul    s1, s1, s16
        b       SECOND_LAST_LOADED

// In place of the calls that take the end of the shadows in s1.
\name\()_near_call:
        fmov    s16, #\factor
        fmul    s1, s1, s16
        b       NEAR_CALL
\name\()_far_call:
        fmov    s16, #\factor
        fmul    s1, s1, s16
        b       FAR_CALL
        .endm

        distance three_quarters, 0.75
        distance half, 0.5
