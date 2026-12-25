// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// The size limit for textures, for versions/*/asm/10-texture-cap.s, which
// describes what the choices do.
//
// In:  x1 the texture's header, x4 its extended header or 0, w3 the caller's
//      limit. Out: w3. w0, x1 and x4 stay; w8 to w14 are free. The loader goes
//      on at TEXTURE_CUT and drops levels until the longest side is 2^w3, but
//      always keeps one.
//
// Header, first word: bits 4..7 levels, 8..15 format, 16..19 and 20..23 the
// sides as powers of two. The extended header has the sides at +12 and +16.

        .set    BC1, 0x60
        .set    BC7, 0x66
        .set    RGBA8, 0x0a

        // w9: the limit for colour textures, w10: for the others (2^n)
        .macro  choice  name, colour, other
\name:  mov     w9, #\colour
        mov     w10, #\other
        b       texture_limit
        .endm

        choice  limit_128, 7, 7
        choice  limit_256, 8, 8
        choice  limit_512, 9, 9
        choice  limit_256_colour, 8, 7
        choice  limit_512_colour, 9, 8

texture_limit:
        ldr     w8, [x1]
        tst     w8, #0xe0                       // one level: nothing to drop
        b.eq    keep
        ubfx    w11, w8, #8, #8
        cmp     w11, #BC1
        mov     w12, #BC7
        ccmp    w11, w12, #4, ne
        csel    w9, w9, w10, eq
        cmp     w11, #RGBA8
        b.ne    sides
        mov     w9, #9                          // the least for skies and masks

sides:  mov     w12, #1                         // both sides in texels
        ubfx    w10, w8, #16, #4
        ubfx    w11, w8, #20, #4
        lsl     w10, w12, w10
        lsl     w11, w12, w11
        cbz     x4, 1f
        ldp     w10, w11, [x4, #12]
1:      cmp     w10, w11
        csel    w12, w10, w11, hi               // the long one
        csel    w13, w11, w10, hi               // the short one
        sub     w12, w12, #1                    // rounded up to 2^(32 - n)
        sub     w13, w13, #1
        clz     w12, w12
        clz     w13, w13
        sub     w12, w13, w12                   // the long one is 2^w12 times
        cmp     w12, #2                         // the short one
        b.lo    apply
        // A strip: the limit is for its short side. Written as one for the
        // long side it grows by what the sides differ, up to 1024.
        add     w9, w9, w12
        mov     w12, #10
        cmp     w9, w12
        csel    w9, w9, w12, lo

apply:  cmp     w3, w9
        csel    w3, w3, w9, lo                  // the caller's, if smaller
        b       TEXTURE_CUT
keep:   mov     w8, #0x7fffffff                 // as the game's own code
        cmp     w3, w8
        b.lo    2f
        ret
2:      b       TEXTURE_CUT

// Full: as much detail as there is memory for. The kernel says how much this
// process has left; of a console with more than 4 GB only what a normal one has
// counts. From 640 MiB on the game's own code goes on, below that the limit is
// 512, below 512 MiB 256, and below 384 MiB 128.
        .macro  memory_info type                // x1: the answer
        mov     x1, #\type
        mov     w2, #0x8001                     // this process
        movk    w2, #0xffff, lsl #16
        mov     x3, #0
        svc     #0x29                           // GetInfo
        .endm

limit_full:
        stp     x0, x1, [sp, #-112]!            // a system call keeps none of these
        stp     x2, x3, [sp, #16]
        stp     x4, x5, [sp, #32]
        stp     x6, x7, [sp, #48]
        stp     x15, x16, [sp, #64]
        stp     x17, x18, [sp, #80]
        memory_info 6                           // all there is
        str     x1, [sp, #96]
        memory_info 7                           // in use
        ldr     x9, [sp, #96]
        mov     x10, #0xcd500000                // 3285 MiB
        cmp     x9, x10
        csel    x9, x9, x10, lo
        subs    x9, x9, x1
        csel    x9, x9, xzr, hi
        lsr     x11, x9, #20
        ldp     x2, x3, [sp, #16]
        ldp     x4, x5, [sp, #32]
        ldp     x6, x7, [sp, #48]
        ldp     x15, x16, [sp, #64]
        ldp     x17, x18, [sp, #80]
        ldp     x0, x1, [sp], #112
        cmp     w11, #640
        b.hs    keep
        mov     w9, #9
        cmp     w11, #512
        b.hs    1f
        mov     w9, #8
        cmp     w11, #384
        b.hs    1f
        mov     w9, #7
1:      mov     w10, w9
        b       texture_limit
