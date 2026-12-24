// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// The hash of a save field, for versions/*/asm/50-save-hash.s.
//
// The game names a field by its path and its own name, one after the other,
// cut at 256 characters, and looks for sum(c[i] * 31^(i+1)), with signed
// characters c and 32-bit arithmetic. It copies both parts into a buffer first
// and then goes over them character by character.
//
// Here nothing is copied. A block of up to 16 characters is multiplied by the
// powers 31^0..31^15 at once and the sum by the power that the block starts
// at; the end of the first part may lie anywhere in a block.
//
// In:  x23 the path (+0x198 number of parts, +0x19c text, +0x2a0 length of
//      each part), x22 the name or 0. Out: w0. All it uses is free there.

        .set    PATH_PARTS, 0x198
        .set    PATH_TEXT, 0x19c
        .set    PATH_LENGTHS, 0x2a0

save_hash:
        adr     x12, powers
        ldp     q20, q21, [x12]
        ldp     q22, q23, [x12, #32]
        ldr     q24, [x12, #80]                 // 0, 1, .. 15
        mov     w0, wzr
        mov     w11, #31                        // power of the next character
        mov     w10, #256                       // characters still allowed

        // how long the path is: the sum of its parts
        ldr     w13, [x23, #PATH_PARTS]
        add     x14, x23, #PATH_LENGTHS
        mov     w15, wzr
part:   subs    w13, w13, #1
        b.mi    path
        ldr     w16, [x14], #4
        add     w15, w15, w16
        b       part
path:   cmp     w15, w10
        csel    w13, w15, w10, lt
        add     x9, x23, #PATH_TEXT
        bl      add_text

        mov     w13, w10
        mov     x9, x22
        cbz     x22, hashed
        bl      add_text
hashed: b       HASH_DONE

// Adds the text at x9: up to its zero byte, w13 characters at most.
add_text:
        cmp     w13, #0
        b.le    3f
        and     w16, w9, #4095                  // 16 bytes may be read only
        cmp     w16, #4096 - 16                 // inside the page
        b.hi    4f

        ldr     q0, [x9], #16
        cmeq    v1.16b, v0.16b, #0
        shrn    v1.8b, v1.8h, #4                // four bits a character
        fmov    x16, d1
        rbit    x16, x16
        clz     x16, x16
        lsr     w16, w16, #2                    // characters before the zero
        cmp     w16, w13
        csel    w16, w16, w13, lo

        dup     v1.16b, w16                     // clear what lies behind
        cmhi    v1.16b, v1.16b, v24.16b
        and     v0.16b, v0.16b, v1.16b
        sxtl    v1.8h, v0.8b
        sxtl2   v2.8h, v0.16b
        sxtl    v3.4s, v1.4h
        sxtl2   v4.4s, v1.8h
        sxtl    v5.4s, v2.4h
        sxtl2   v6.4s, v2.8h
        mul     v3.4s, v3.4s, v20.4s
        mul     v4.4s, v4.4s, v21.4s
        mla     v3.4s, v5.4s, v22.4s
        mla     v4.4s, v6.4s, v23.4s
        add     v3.4s, v3.4s, v4.4s
        addv    s3, v3.4s
        fmov    w17, s3
        madd    w0, w17, w11, w0

        ldr     w17, [x12, w16, uxtw #2]
        mul     w11, w11, w17
        sub     w10, w10, w16
        sub     w13, w13, w16
        cmp     w16, #16
        b.eq    add_text
3:      ret

        // near the end of a page: single characters up to the next one
4:      ldrsb   w17, [x9], #1
        cbz     w17, 3b
        madd    w0, w17, w11, w0
        lsl     w17, w11, #5
        sub     w11, w17, w11
        sub     w10, w10, #1
        subs    w13, w13, #1
        b.eq    3b
        tst     w9, #4095
        b.ne    4b
        b       add_text

        .balign 16
powers:                                         // 31^0 .. 31^16
        .set    power, 1
        .rept   17
        .word   power
        .set    power, (power * 31) & 0xffffffff
        .endr
        .balign 16
        .byte   0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
