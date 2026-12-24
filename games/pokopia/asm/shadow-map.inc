// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Smaller shadow maps, for versions/*/asm/35-shadow-map.s: every place where
// the game takes the map's width and height gives half or a quarter of them.

        // \name_half and \name_small: \load, then both sizes halved once or
        // twice, then \rest and back to \back
        .macro  shrink  name, wide, high, back, load:vararg
\name\()_small:
        \load
        lsr     \wide, \wide, #2
        lsr     \high, \high, #2
        b       \back
\name\()_half:
        \load
        lsr     \wide, \wide, #1
        lsr     \high, \high, #1
        b       \back
        .endm

// The map is made: w25 and w28 hold its size.
        shrink  made, w25, w28, MAP_MADE, cmp x27, #0

// A light's shadow is chosen: the size number is in range here.
        shrink  chosen, w8, w9, SIZE_CHOSEN, ldr w9, [x9, w10, sxtw #2]

// The shadow is set up: x9 and x8 point to width and height. For a number
// outside 1..18 they point to a size of the caller's, which stays.
setup_small:
        mov     w11, #2
        b       setup
setup_half:
        mov     w11, #1
setup:  ldr     w10, [x28, #0xe58]
        ldr     w3, [x9]
        ldr     w4, [x8]
        sub     w10, w10, #1
        cmp     w10, #18
        csel    w11, w11, wzr, lo
        lsr     w3, w3, w11
        lsr     w4, w4, w11
        b       SETUP_SIZED
