/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

// Shared AArch64 trampolines for missing hooks, missing NVN slots, game log
// interception, register-preserving probes, and SDK memset redirection.

    .section .text.o2n_hook, "ax", %progbits

// From a hook veneer: w17 is the hook index, x29 and x30 are the game's. Does not return.
    .global o2n_hook_missing_entry
    .type   o2n_hook_missing_entry, %function
    .balign 16
o2n_hook_missing_entry:
    mov     w0, w17
    mov     x1, x30
    mov     x2, x29
    b       o2n_hook_missing
    .size   o2n_hook_missing_entry, . - o2n_hook_missing_entry

// Stub i stands for the i-th NVN name without an implementation (gfx.c). 8 bytes each.
    .global o2n_nvn_missing_stubs
    .type   o2n_nvn_missing_stubs, %function
    .balign 16
o2n_nvn_missing_stubs:
    .set nvn_stub_id, 0
    .rept 1024                  // O2N_NVN_STUBS
    movz    w17, #nvn_stub_id
    b       .Lnvn_missing_tail
    .set nvn_stub_id, nvn_stub_id + 1
    .endr
    .size   o2n_nvn_missing_stubs, . - o2n_nvn_missing_stubs

.Lnvn_missing_tail:
    mov     w0, w17
    mov     x1, x30
    mov     x2, x29
    b       o2n_nvn_missing

// The game's debug print. The game's call is still in place: x0 is the format, x1-x7 and the
// stack hold the arguments. x19-x28 go along because callers keep useful values there.
    .global o2n_game_log_entry
    .type   o2n_game_log_entry, %function
    .balign 16
o2n_game_log_entry:
    stp     x29, x30, [sp, #-0xA0]!
    mov     x29, sp
    stp     x1,  x2,  [sp, #0x10]
    stp     x3,  x4,  [sp, #0x20]
    stp     x5,  x6,  [sp, #0x30]
    str     x7,       [sp, #0x40]
    stp     x19, x20, [sp, #0x48]
    stp     x21, x22, [sp, #0x58]
    stp     x23, x24, [sp, #0x68]
    stp     x25, x26, [sp, #0x78]
    stp     x27, x28, [sp, #0x88]
    add     x1, sp, #0x10       // x1-x7
    add     x2, sp, #0x48       // x19-x28
    mov     x3, x30             // the caller
    add     x4, sp, #0xA0       // its stack arguments
    bl      o2n_game_log_frame
    ldp     x29, x30, [sp], #0xA0
    ret
    .size   o2n_game_log_entry, . - o2n_game_log_entry

// A probe in the middle of game code. The veneer calls it with the probe index in w17 and has the
// game's x16, x17 and x30 at [sp], [sp, #8] and [sp, #16]. The game must not notice: flags, q
// registers that C may change, and every x register except x16, x17 and x30 (which the veneer
// puts back) leave as they came.
    .global o2n_probe_entry
    .type   o2n_probe_entry, %function
    .balign 16
o2n_probe_entry:
    // Save integer context (regs[0..30] = x0..x30, regs[31] = original sp).
    sub     sp, sp, #0x110
    stp     x0,  x1,  [sp, #0x00]
    stp     x2,  x3,  [sp, #0x10]
    stp     x4,  x5,  [sp, #0x20]
    stp     x6,  x7,  [sp, #0x30]
    stp     x8,  x9,  [sp, #0x40]
    stp     x10, x11, [sp, #0x50]
    stp     x12, x13, [sp, #0x60]
    stp     x14, x15, [sp, #0x70]
    ldp     x9,  x10, [sp, #0x110]
    stp     x9,  x10, [sp, #0x80]
    stp     x18, x19, [sp, #0x90]
    stp     x20, x21, [sp, #0xA0]
    stp     x22, x23, [sp, #0xB0]
    stp     x24, x25, [sp, #0xC0]
    stp     x26, x27, [sp, #0xD0]
    stp     x28, x29, [sp, #0xE0]
    ldr     x9,       [sp, #0x120]
    add     x10, sp,  #0x130    // the game's sp: above this frame and the veneer's 32 bytes
    stp     x9,  x10, [sp, #0xF0]
    mrs     x9, nzcv
    stp     x9,  x30, [sp, #0x100]

    // Preserve caller-saved SIMD/FP registers across C helper execution.
    sub     sp, sp, #0x180
    stp     q0,  q1,  [sp, #0x000]
    stp     q2,  q3,  [sp, #0x020]
    stp     q4,  q5,  [sp, #0x040]
    stp     q6,  q7,  [sp, #0x060]
    stp     q16, q17, [sp, #0x080]
    stp     q18, q19, [sp, #0x0A0]
    stp     q20, q21, [sp, #0x0C0]
    stp     q22, q23, [sp, #0x0E0]
    stp     q24, q25, [sp, #0x100]
    stp     q26, q27, [sp, #0x120]
    stp     q28, q29, [sp, #0x140]
    stp     q30, q31, [sp, #0x160]

    mov     w0, w17
    add     x1, sp, #0x180
    bl      o2n_probe_frame

    ldp     q0,  q1,  [sp, #0x000]
    ldp     q2,  q3,  [sp, #0x020]
    ldp     q4,  q5,  [sp, #0x040]
    ldp     q6,  q7,  [sp, #0x060]
    ldp     q16, q17, [sp, #0x080]
    ldp     q18, q19, [sp, #0x0A0]
    ldp     q20, q21, [sp, #0x0C0]
    ldp     q22, q23, [sp, #0x0E0]
    ldp     q24, q25, [sp, #0x100]
    ldp     q26, q27, [sp, #0x120]
    ldp     q28, q29, [sp, #0x140]
    ldp     q30, q31, [sp, #0x160]
    add     sp, sp, #0x180

    ldp     x9,  x30, [sp, #0x100]
    msr     nzcv, x9
    ldp     x0,  x1,  [sp, #0x00]
    ldp     x2,  x3,  [sp, #0x10]
    ldp     x4,  x5,  [sp, #0x20]
    ldp     x6,  x7,  [sp, #0x30]
    ldp     x8,  x9,  [sp, #0x40]
    ldp     x10, x11, [sp, #0x50]
    ldp     x12, x13, [sp, #0x60]
    ldp     x14, x15, [sp, #0x70]
    ldr     x18,      [sp, #0x90]
    add     sp, sp, #0x110
    ret
    .size   o2n_probe_entry, . - o2n_probe_entry

// The SDK's memset. Large zero fills go to o2n_zero_fill while that is on. The veneer took the
// place of the original's first instruction (cbz x2), so it is repeated here and the original
// goes on from its second.
    .global o2n_memset_entry
    .type   o2n_memset_entry, %function
    .balign 16
o2n_memset_entry:
    cbz     x2, .Lmemset_zero_len
    adrp    x16, g_o2n_zero_fill
    add     x16, x16, :lo12:g_o2n_zero_fill
    ldr     x17, [x16, #0x00]
    tst     w1, #0xFF
    b.ne    .Lmemset_fallback
    cmp     x2, #0x20, lsl #12  // O2N_ZERO_FILL_MIN
    b.lo    .Lmemset_fallback
    ldr     w16, [x16, #0x08]
    cbz     w16, .Lmemset_fallback
    b       o2n_zero_fill
.Lmemset_fallback:
    br      x17
.Lmemset_zero_len:
    ret
    .size   o2n_memset_entry, . - o2n_memset_entry

// o2n_memset_orig(dst, c, n): the SDK's own memset.
    .global o2n_memset_orig
    .type   o2n_memset_orig, %function
    .balign 16
o2n_memset_orig:
    cbz     x2, .Lorig_zero_len
    adrp    x16, g_o2n_zero_fill
    ldr     x16, [x16, :lo12:g_o2n_zero_fill]
    br      x16
.Lorig_zero_len:
    ret
    .size   o2n_memset_orig, . - o2n_memset_orig
