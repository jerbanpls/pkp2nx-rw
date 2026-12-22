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
    .macro  entry name
    .global \name
    .type   \name, %function
    .balign 16
\name:
    .endm

// Pairs of x registers, stored or loaded in the order given: register n is at base + 8 * (n + skew).
    .macro  x_pairs op, base, skew, first, second, rest:vararg
    \op     x\first, x\second, [\base, #8 * (\first + \skew)]
    .ifnb   \rest
    x_pairs \op, \base, \skew, \rest
    .endif
    .endm

    entry   o2n_svc_trampoline
    .set    FRAME, 0xF0
    sub     sp, sp, #FRAME
    x_pairs stp, sp, 0,  0, 1,  2, 3,  4, 5,  6, 7,  8, 9,  10, 11,  12, 13,  14, 15,  16, 18
    mrs     x10, nzcv
    stp     x30, x10, [sp, #0x90]
    x_pairs stp, sp, 1,  19, 20,  21, 22,  23, 24,  25, 26,  27, 28
    mov     x0, sp
    mov     x1, x29             // the game's frame chain, for backtraces
    bl      o2n_gate_dispatch
    // The stall report knows gate calls by this return address.
    .global o2n_svc_trampoline_ret
o2n_svc_trampoline_ret:
    ldp     x30, x10, [sp, #0x90]
    msr     nzcv, x10
    x_pairs ldp, sp, 0,  16, 18,  14, 15,  12, 13,  10, 11,  8, 9,  6, 7,  4, 5,  2, 3,  0, 1
    add     sp, sp, #FRAME
    ret
    .size   o2n_svc_trampoline, . - o2n_svc_trampoline

// void o2n_svc_invoke(uint64_t regs[8], uint32_t num): num below 0x80; the results replace regs.
    entry   o2n_svc_invoke
    stp     x19, x30, [sp, #-0x10]!
    mov     x19, x0
    and     w1, w1, #0x7F
    adr     x17, .Lsvc_entries
    add     x17, x17, w1, uxtw #3
    x_pairs ldp, x19, 0,  0, 1,  2, 3,  4, 5,  6, 7
    br      x17
.Lsvc_epilogue:
    x_pairs stp, x19, 0,  0, 1,  2, 3,  4, 5,  6, 7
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
    entry   o2n_game_entry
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
