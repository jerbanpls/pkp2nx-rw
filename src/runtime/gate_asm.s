/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

// AArch64 SVC gate entry, raw SVC dispatch table, and game entry stub.
// Matches O2nGateFrame (0xF0 bytes) and O2nGameBoot in include/o2n/gate.h.

    .section .text.o2n_gate, "ax", %progbits

// Where a rewritten SVC site lands, through its stub. On entry:
//   x0-x7  the SVC's arguments        w16  the SVC number
//   x30    back into the stub         sp   16-byte aligned
// All of x0-x18 except x17, and the flags, come back as the dispatcher left them in the frame.
// x19-x28 are stored for the dispatcher to read; it must not expect a change to them to stick.
    .global o2n_svc_trampoline
    .type   o2n_svc_trampoline, %function
    .balign 16
o2n_svc_trampoline:
    sub     sp, sp, #0xF0
    stp     x0,  x1,  [sp, #0x00]
    stp     x2,  x3,  [sp, #0x10]
    stp     x4,  x5,  [sp, #0x20]
    stp     x6,  x7,  [sp, #0x30]
    stp     x8,  x9,  [sp, #0x40]
    stp     x10, x11, [sp, #0x50]
    stp     x12, x13, [sp, #0x60]
    stp     x14, x15, [sp, #0x70]
    stp     x16, x18, [sp, #0x80]
    mrs     x10, nzcv
    stp     x30, x10, [sp, #0x90]
    stp     x19, x20, [sp, #0xA0]
    stp     x21, x22, [sp, #0xB0]
    stp     x23, x24, [sp, #0xC0]
    stp     x25, x26, [sp, #0xD0]
    stp     x27, x28, [sp, #0xE0]
    mov     x0, sp
    mov     x1, x29             // the game's frame chain, for backtraces
    bl      o2n_gate_dispatch
    // The stall report knows gate calls by this return address.
    .global o2n_svc_trampoline_ret
o2n_svc_trampoline_ret:
    ldp     x30, x10, [sp, #0x90]
    msr     nzcv, x10
    ldp     x16, x18, [sp, #0x80]
    ldp     x14, x15, [sp, #0x70]
    ldp     x12, x13, [sp, #0x60]
    ldp     x10, x11, [sp, #0x50]
    ldp     x8,  x9,  [sp, #0x40]
    ldp     x6,  x7,  [sp, #0x30]
    ldp     x4,  x5,  [sp, #0x20]
    ldp     x2,  x3,  [sp, #0x10]
    ldp     x0,  x1,  [sp, #0x00]
    add     sp, sp, #0xF0
    ret
    .size   o2n_svc_trampoline, . - o2n_svc_trampoline

// void o2n_svc_invoke(uint64_t regs[8], uint32_t num): num below 0x80; the results replace regs.
    .global o2n_svc_invoke
    .type   o2n_svc_invoke, %function
    .balign 16
o2n_svc_invoke:
    stp     x19, x30, [sp, #-0x10]!
    mov     x19, x0
    and     w1, w1, #0x7F
    adr     x17, .Lsvc_entries
    add     x17, x17, w1, uxtw #3
    ldp     x0, x1, [x19, #0x00]
    ldp     x2, x3, [x19, #0x10]
    ldp     x4, x5, [x19, #0x20]
    ldp     x6, x7, [x19, #0x30]
    br      x17
.Lsvc_epilogue:
    stp     x0, x1, [x19, #0x00]
    stp     x2, x3, [x19, #0x10]
    stp     x4, x5, [x19, #0x20]
    stp     x6, x7, [x19, #0x30]
    ldp     x19, x30, [sp], #0x10
    ret

    // Entries must stay 8 bytes each: the stall report turns a pc in here into an SVC number.
    .balign 8
    .global o2n_svc_table
.Lsvc_entries:
o2n_svc_table:
    .set svc_idx, 0
    .rept 0x80
    svc     #svc_idx
    b       .Lsvc_epilogue
    .set svc_idx, svc_idx + 1
    .endr
    .size   o2n_svc_invoke, . - o2n_svc_invoke

// First instruction of the game's main thread. x0 points to its O2nGameBoot and sp is its stack.
// The module starts as a new process does: x0 = 0, x1 = the main thread's handle.
    .global o2n_game_entry
    .type   o2n_game_entry, %function
    .balign 16
o2n_game_entry:
    ldr     x17, [x0, #0x00]
    ldr     x1,  [x0, #0x08]
    mov     x0,  #0
    mov     x29, #0
    adr     x30, .Lentry_returned
    br      x17
.Lentry_returned:
    bl      o2n_gate_on_return
    b       .
    .size   o2n_game_entry, . - o2n_game_entry
