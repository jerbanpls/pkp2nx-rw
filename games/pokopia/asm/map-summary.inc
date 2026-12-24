// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// The counting loop of the save's map summary, for
// versions/*/asm/60-map-summary.s.
//
// For one cell of the map the game goes over all kinds of terrain. Each of the
// cell's two blocks has a weight for each kind (tables with a row of 128 bytes
// a kind); the weights are added to two lists of counts, and four leaders are
// kept: of each list the kind with the highest count, and the same without
// the kinds of one group. Nearly all weights are 0, and a count that gets 0
// added cannot take the lead. So a kind with two zeros is passed over here
// before anything is loaded or stored for it.
//
// In:  x8 = 0, x9 and x10 the weights of the two blocks for kind 0, x27 and
//      x28 the counts, w26/w25 the highest count of the first list (all
//      kinds / without the group), w21/w20 of the second, x24, x19, x23, x22
//      where the leaders' numbers go. w11 to w13 are free.

        .macro  leader  best, number, always
        cmp     \best, w13
        .ifb    \always
        ccmp    w11, #GROUP_KINDS, #0, lo       // in the group: not for it
        .endif
        .ifb    \always
        b.lo    9f
        .else
        b.hs    9f
        .endif
        mov     \best, w13
        str     w8, [\number]
9:
        .endm

map_summary:
        ldrb    w11, [x9], #128
        ldrb    w12, [x10], #128
        orr     w13, w11, w12
        cbz     w13, next_kind

        ldr     w13, [x27, x8, lsl #2]
        add     w13, w13, w11
        str     w13, [x27, x8, lsl #2]
        sub     w11, w8, #GROUP_FIRST
        leader  w26, x24, always
        leader  w25, x19

        ldr     w13, [x28, x8, lsl #2]
        add     w13, w13, w12
        str     w13, [x28, x8, lsl #2]
        leader  w21, x23, always
        leader  w20, x22
next_kind:
        add     x8, x8, #1
        cmp     x8, #KINDS
        b.ne    map_summary
        b       SUMMARY_DONE
