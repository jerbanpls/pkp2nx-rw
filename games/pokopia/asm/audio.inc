// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Quicker biquad filters for the sound engine, for versions/*/asm/80-audio.s.
//
// A filter: +8 five factors a0 a1 a2 b1 b2, +28 its number of channels, +36
// for each channel its last two inputs (newest first), then for each channel
// its last two outputs. A sample becomes
//     y = x*a0 + x1*a1 + x2*a2 + y1*b1 + y2*b2
// with fused multiply-adds. Channels that the filter has and the sound does
// not are set to silence. No stack; only registers that a callee may change.

        .set    FACTORS, 8
        .set    CHANNELS, 28
        .set    INPUTS, 36

// ---- one channel ----------------------------------------------------------
// x0 filter, x1 samples (changed in place), w2 how many.
//
// The part with the inputs does not wait for anything, so it is done for four
// samples at once. Only y1*b1 has to wait for the sample before; it is added
// last. The game adds it earlier: the last bit of a sample can differ.
one_channel:
        add     x8, x0, #INPUTS
        ldr     w12, [x0, #CHANNELS]
        add     x9, x8, x12, lsl #3
        ldr     q16, [x0, #FACTORS]             // a0 a1 a2 b1
        ldr     s17, [x0, #FACTORS + 16]        // b2
        ldr     d0, [x8]
        rev64   v0.2s, v0.2s
        ins     v0.d[1], v0.d[0]                // .. .. x2 x1
        ldp     s4, s5, [x9]                    // y1 y2

        subs    w2, w2, #4
        b.lo    2f
1:      ldr     q1, [x1]
        ext     v2.16b, v0.16b, v1.16b, #12     // each sample's x1
        ext     v3.16b, v0.16b, v1.16b, #8      // and its x2
        mov     v0.16b, v1.16b
        fmul    v6.4s, v2.4s, v16.s[1]
        fmla    v6.4s, v1.4s, v16.s[0]
        fmla    v6.4s, v3.4s, v16.s[2]
        dup     s7, v6.s[1]
        dup     s18, v6.s[2]
        dup     s19, v6.s[3]
        fmla    s6, s5, v17.s[0]
        fmla    s7, s4, v17.s[0]
        fmla    s6, s4, v16.s[3]
        fmla    s18, s6, v17.s[0]
        fmla    s7, s6, v16.s[3]
        fmla    s19, s7, v17.s[0]
        fmla    s18, s7, v16.s[3]
        fmla    s19, s18, v16.s[3]
        stp     s6, s7, [x1], #8
        fmov    s5, s18
        fmov    s4, s19
        stp     s18, s19, [x1], #8
        subs    w2, w2, #4
        b.hs    1b

2:      adds    w2, w2, #4                      // 0 to 3 are left
        b.eq    4f
3:      ldr     s1, [x1]
        dup     s2, v0.s[3]
        dup     s3, v0.s[2]
        ext     v0.16b, v0.16b, v1.16b, #4
        fmul    s6, s2, v16.s[1]
        fmla    s6, s1, v16.s[0]
        fmla    s6, s3, v16.s[2]
        fmla    s6, s5, v17.s[0]
        fmla    s6, s4, v16.s[3]
        fmov    s5, s4
        fmov    s4, s6
        str     s6, [x1], #4
        subs    w2, w2, #1
        b.ne    3b

4:      ext     v0.16b, v0.16b, v0.16b, #8
        rev64   v0.2s, v0.2s
        str     d0, [x8]
        stp     s4, s5, [x9]
        mov     w11, #1

// Silence for the channels from w11 up to w12; x8 inputs, x9 outputs.
silence:
        cmp     w11, w12
        b.hs    5f
        str     xzr, [x8, x11, lsl #3]
        str     xzr, [x9, x11, lsl #3]
        add     w11, w11, #1
        b       silence
5:      ret

// ---- channels side by side ------------------------------------------------
// x0 filter, w1 channels of the sound, x2 frames (changed in place), w3 how
// many; w12 channels of the filter. A register holds the same value of up to
// four channels; the sums are in the game's order, so the result is the same
// to the last bit.

        // all frames for `lanes` channels, from channel w11 on
        .macro  channels lanes, one, load, store
        add     x13, x8, x11, lsl #3
        add     x14, x9, x11, lsl #3
        add     x15, x2, x11, lsl #2
        mov     w16, w3
        \load   {v1.\one, v2.\one}, [x13]
        \load   {v4.\one, v5.\one}, [x14]
1:
        .if     \lanes == 4
        ldr     q0, [x15]
        .else
        ldr     d0, [x15]
        .endif
        fmul    v6.4s, v1.4s, v16.s[1]
        fmla    v6.4s, v0.4s, v16.s[0]
        fmla    v6.4s, v2.4s, v16.s[2]
        fmla    v6.4s, v4.4s, v16.s[3]
        fmla    v6.4s, v5.4s, v17.s[0]
        mov     v2.16b, v1.16b
        mov     v1.16b, v0.16b
        mov     v5.16b, v4.16b
        mov     v4.16b, v6.16b
        .if     \lanes == 4
        str     q6, [x15]
        .else
        str     d6, [x15]
        .endif
        add     x15, x15, x17
        subs    w16, w16, #1
        b.ne    1b
        \store  {v1.\one, v2.\one}, [x13]
        \store  {v4.\one, v5.\one}, [x14]
        add     w11, w11, #\lanes
        .endm

side_by_side:
        cmp     w1, #1                          // mono: the game's own loop
        b.eq    BACK_TO_GAME
        add     x8, x0, #INPUTS
        add     x9, x8, x12, lsl #3
        cmp     w12, w1
        csel    w10, w12, w1, lo                // channels to filter
        ldr     q16, [x0, #FACTORS]
        ldr     s17, [x0, #FACTORS + 16]
        ubfiz   x17, x1, #2, #32                // bytes a frame
        mov     w11, wzr
        cbz     w3, 9f
4:      sub     w13, w10, w11
        cmp     w13, #4
        b.lo    2f
        channels 4, 4s, ld2, st2
        b       4b
2:      cmp     w13, #2
        b.lo    3f
        channels 2, 2s, ld2, st2
        sub     w13, w10, w11
3:      cbz     w13, silence

        // one channel is left of an odd number
        add     x13, x8, x11, lsl #3
        add     x14, x9, x11, lsl #3
        add     x15, x2, x11, lsl #2
        ldp     s1, s2, [x13]
        ldp     s4, s5, [x14]
1:      ldr     s0, [x15]
        fmul    s6, s1, v16.s[1]
        fmla    s6, s0, v16.s[0]
        fmla    s6, s2, v16.s[2]
        fmla    s6, s4, v16.s[3]
        fmla    s6, s5, v17.s[0]
        fmov    s2, s1
        fmov    s1, s0
        fmov    s5, s4
        fmov    s4, s6
        str     s6, [x15]
        add     x15, x15, x17
        subs    w3, w3, #1
        b.ne    1b
        stp     s1, s2, [x13]
        stp     s4, s5, [x14]
        add     w11, w11, #1
        b       silence
9:      mov     w11, w10
        b       silence
