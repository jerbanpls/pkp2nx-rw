// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Two places where the game takes 1920x1080 for the size of its scene, for
// versions/*/asm/31-scene-copies.s. The two words behind this code are the
// scene's size in docked play, written by the runtime.

// A render that is not for the screen: w22 and w23 become the size of its
// targets, from its own data at x26. Only one as large as the game's scene
// gets the size of ours. w9 and x10 are free.
off_screen:
        ldr     w22, [x26, #0x174]
        ldr     w23, [x26, #0x178]
        mov     w9, #1080
        cmp     w22, #1920
        ccmp    w23, w9, #0, eq
        b.ne    1f
        adr     x10, scene
        ldp     w22, w23, [x10]
1:      b       OFF_SCREEN_SIZED

// The copy with tone mapping scales its rectangle (s0 wide, s3 high) by
// target / source, which for two pictures of the scene has to be 1. In: s1, s2
// the target's size, s4 the source's width, its height at x23 + 0x42.
// Out: s10, s8. A size that is our scene's counts as 1920x1080 here.
tone_copy:
        ldr     h5, [x23, #0x42]
        ucvtf   s5, s5
        ldr     d6, scene
        scvtf   v6.2s, v6.2s
        ldr     d7, full_scene
        zip1    v1.2s, v1.2s, v2.2s             // the target
        zip1    v4.2s, v4.2s, v5.2s             // the source
        fcmeq   v2.2s, v1.2s, v6.2s
        fcmeq   v5.2s, v4.2s, v6.2s
        uminp   v2.2s, v2.2s, v2.2s             // both sides have to match
        uminp   v5.2s, v5.2s, v5.2s
        bit     v1.8b, v7.8b, v2.8b
        bit     v4.8b, v7.8b, v5.8b
        fdiv    v1.2s, v1.2s, v4.2s
        fmul    s10, s0, v1.s[0]
        fmul    s8, s3, v1.s[1]
        b       TONE_COPY_SCALED

        .balign 8
full_scene:
        .float  1920.0, 1080.0
scene:                                          // two words, not part of this
