// SPDX-License-Identifier: GPL-3.0-or-later
// void pkp_native_call(O2nModCtx *c, uint64_t fn, uint64_t sp): calls the game's function fn with x0..x8 and q0..q7 from c
// (x[0..8] at +0x00, v[0..7] at +0x110) and, when sp is nonzero, with that stack pointer; stores x0, x1 and q0..q3 back into c.
// A plain AAPCS64 call: the callee keeps x19..x29 and d8..d15.
    .text
    .global pkp_native_call
    .type pkp_native_call, %function
    .balign 16
pkp_native_call:
    stp  x29, x30, [sp, #-32]!
    mov  x29, sp
    stp  x19, x20, [sp, #16]
    mov  x19, x0
    mov  x16, x1
    mov  x20, sp
    cbz  x2, 1f
    mov  sp, x2
1:  add  x9, x19, #0x110
    ldp  q0, q1, [x9, #0x00]
    ldp  q2, q3, [x9, #0x20]
    ldp  q4, q5, [x9, #0x40]
    ldp  q6, q7, [x9, #0x60]
    ldr  x8, [x19, #0x40]
    ldp  x6, x7, [x19, #0x30]
    ldp  x4, x5, [x19, #0x20]
    ldp  x2, x3, [x19, #0x10]
    ldp  x0, x1, [x19, #0x00]
    blr  x16
    mov  sp, x20
    stp  x0, x1, [x19, #0x00]
    add  x9, x19, #0x110
    stp  q0, q1, [x9, #0x00]
    stp  q2, q3, [x9, #0x20]
    ldp  x19, x20, [sp, #16]
    ldp  x29, x30, [sp], #32
    ret
    .size pkp_native_call, . - pkp_native_call
