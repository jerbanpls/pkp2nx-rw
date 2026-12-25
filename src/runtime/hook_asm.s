/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

// Code that game code reaches directly: hooks and NVN functions without an implementation, the
// game's debug print, probes in the middle of its functions, and the SDK's memset.

    .macro  entry name
    .global \name
    .type   \name, %function
    .balign 16
\name:
    .endm

    .macro  done name
    .size   \name, . - \name
    .endm

// The C function gets the number in w17, the game's return address and its frame.
    .macro  report_to function
    mov     w0, w17
    mov     x1, x30
    mov     x2, x29
    b       \function
    .endm

// Registers in one order for both ways; op is stp or ldp. x0-x15 from sp on:
    .macro  x0_to_x15 op
    \op     x0,  x1,  [sp, #0x00]
    \op     x2,  x3,  [sp, #0x10]
    \op     x4,  x5,  [sp, #0x20]
    \op     x6,  x7,  [sp, #0x30]
    \op     x8,  x9,  [sp, #0x40]
    \op     x10, x11, [sp, #0x50]
    \op     x12, x13, [sp, #0x60]
    \op     x14, x15, [sp, #0x70]
    .endm

// The q registers a C function may change. (Of q8-q15 only the upper halves: not saved here.)
    .macro  volatile_q op
    \op     q0,  q1,  [sp, #0x000]
    \op     q2,  q3,  [sp, #0x020]
    \op     q4,  q5,  [sp, #0x040]
    \op     q6,  q7,  [sp, #0x060]
    \op     q16, q17, [sp, #0x080]
    \op     q18, q19, [sp, #0x0A0]
    \op     q20, q21, [sp, #0x0C0]
    \op     q22, q23, [sp, #0x0E0]
    \op     q24, q25, [sp, #0x100]
    \op     q26, q27, [sp, #0x120]
    \op     q28, q29, [sp, #0x140]
    \op     q30, q31, [sp, #0x160]
    .endm

    .section .text.o2n_hook, "ax", %progbits

// From a hook veneer: w17 is the hook index, x29 and x30 are the game's. Does not return.
    entry   o2n_hook_missing_entry
    report_to o2n_hook_missing
    done    o2n_hook_missing_entry

// Stub i, of 8 bytes, stands for the i-th NVN name without an implementation (gfx_hooks.c).
    entry   o2n_nvn_missing_stubs
    .set    stub, 0
    .rept   1024                // O2N_NVN_STUBS
    movz    w17, #stub
    b       .Lmissing_nvn
    .set    stub, stub + 1
    .endr
    done    o2n_nvn_missing_stubs

.Lmissing_nvn:
    report_to o2n_nvn_missing

// The game's debug print. The game's call is still in place: x0 is the format, x1-x7 and the
// stack hold the arguments. x19-x28 go along because callers keep useful values there.
    entry   o2n_game_log_entry
    .set    FRAME, 0xA0         // x29, x30, then x1-x7 and x19-x28 without a gap
    .set    ARGS, 0x10
    .set    KEPT, ARGS + 7 * 8
    stp     x29, x30, [sp, #-FRAME]!
    mov     x29, sp
    stp     x1,  x2,  [sp, #ARGS]
    stp     x3,  x4,  [sp, #ARGS + 0x10]
    stp     x5,  x6,  [sp, #ARGS + 0x20]
    str     x7,       [sp, #ARGS + 0x30]
    stp     x19, x20, [sp, #KEPT]
    stp     x21, x22, [sp, #KEPT + 0x10]
    stp     x23, x24, [sp, #KEPT + 0x20]
    stp     x25, x26, [sp, #KEPT + 0x30]
    stp     x27, x28, [sp, #KEPT + 0x40]
    add     x1, sp, #ARGS
    add     x2, sp, #KEPT
    mov     x3, x30             // the caller
    add     x4, sp, #FRAME      // its stack arguments
    bl      o2n_game_log_frame
    ldp     x29, x30, [sp], #FRAME
    ret
    done    o2n_game_log_entry

// A probe in the middle of game code. The veneer calls it with the probe index in w17 and has the
// game's x16, x17 and x30 at [sp], [sp, #8] and [sp, #16], in 32 bytes. The game must not notice:
// flags, q registers that C may change, and every x register except x16, x17 and x30 (which the
// veneer puts back) leave as they came.
    entry   o2n_probe_entry
    .set    REGS, 0x110         // 8 bytes each: x0-x30, the game's sp, its flags, our x30
    .set    QREGS, 0x180
    sub     sp, sp, #REGS
    x0_to_x15 stp
    ldp     x9,  x10, [sp, #REGS]           // the game's x16 and x17
    stp     x9,  x10, [sp, #16 * 8]
    stp     x18, x19, [sp, #18 * 8]
    stp     x20, x21, [sp, #20 * 8]
    stp     x22, x23, [sp, #22 * 8]
    stp     x24, x25, [sp, #24 * 8]
    stp     x26, x27, [sp, #26 * 8]
    stp     x28, x29, [sp, #28 * 8]
    ldr     x9,       [sp, #REGS + 16]      // and its x30
    add     x10, sp,  #REGS + 32
    stp     x9,  x10, [sp, #30 * 8]
    mrs     x9, nzcv
    stp     x9,  x30, [sp, #32 * 8]
    sub     sp, sp, #QREGS
    volatile_q stp

    mov     w0, w17
    add     x1, sp, #QREGS      // x0-x30 and sp, which the C function reads
    bl      o2n_probe_frame

    volatile_q ldp
    add     sp, sp, #QREGS
    ldp     x9,  x30, [sp, #32 * 8]
    msr     nzcv, x9
    x0_to_x15 ldp
    ldr     x18,      [sp, #18 * 8]         // x19-x29 are as the C function found them
    add     sp, sp, #REGS
    ret
    done    o2n_probe_entry

// The SDK's memset. Large zero fills go to o2n_zero_fill while that is on. The veneer took the
// place of the original's first instruction (cbz x2), so it is repeated here and the original
// goes on from its second, whose address is the first word of g_o2n_zero_fill.
    entry   o2n_memset_entry
    cbz     x2, .Lnothing
    adrp    x16, g_o2n_zero_fill
    add     x16, x16, :lo12:g_o2n_zero_fill
    lsr     x17, x2, #17        // 0 below O2N_ZERO_FILL_MIN, 128 KiB
    tst     w1, #0xFF
    ccmp    x17, #0, #4, eq     // eq: not zeros, or not enough of them
    ldr     x17, [x16]
    b.eq    .Lsdk_memset
    ldr     w16, [x16, #8]      // on?
    cbz     w16, .Lsdk_memset
    b       o2n_zero_fill
.Lsdk_memset:
    br      x17
.Lnothing:
    ret
    done    o2n_memset_entry

// o2n_memset_orig(dst, c, n): the SDK's own memset, for the runtime.
    entry   o2n_memset_orig
    cbz     x2, .Lnothing_either
    adrp    x16, g_o2n_zero_fill
    ldr     x16, [x16, :lo12:g_o2n_zero_fill]
    br      x16
.Lnothing_either:
    ret
    done    o2n_memset_orig
