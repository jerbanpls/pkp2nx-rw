// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// How far dynamic resolution goes down at once, for
// versions/*/asm/20-dynamic-resolution.s.
//
// The game takes the next smaller size, whatever the frame took. Here it is
// one size for a frame up to 16 % over its time, and one more for each 8 %
// above that, four at most.
//
// In:  x19 the controller (+0x98 the GPU's time for the frame in ms, +0xbc
//      the frame's time in seconds), w10 where in the list it is, w9 the last
//      place. Out: w9 the new place. w11, s16 and s17 are free.

more_sizes:
        ldr     s16, [x19, #0xbc]
        ldr     s17, eighty                     // 12.5 * (ms / (1000 * s) - 1)
        fmul    s17, s16, s17                   // = ms / (80 * s) - 12.5
        ldr     s16, [x19, #0x98]
        fdiv    s16, s16, s17
        fmov    s17, #12.5
        fsub    s16, s16, s17
        fcvtzs  w11, s16
        cmp     w11, #1
        csinc   w11, w11, wzr, gt
        cmp     w11, #4
        b.le    1f
        mov     w11, #4
1:      add     w10, w10, w11
        cmp     w10, w9
        csel    w9, w10, w9, lo
        b       SIZE_CHOSEN
eighty: .float  80.0
