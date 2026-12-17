// Mod hooks (include/o2n/modhook.h): reached by blr from a mod veneer with
// w17 = hook index and the game's x16, x17, x30 at [sp], [sp, #8], [sp, #16].
// Builds an O2nModCtx on the stack (x0..x30, sp, nzcv, q0..q31), calls
// o2n_mod_dispatch(index, ctx), writes every register back (the game's x16,
// x17 and x30 into the veneer's slots, which it restores) and returns with
// x16 = the verdict and x17 = the context's sp (used by O2N_MOD_RETURN).
    .text
    .global o2n_mod_entry
    .type o2n_mod_entry, %function
    .balign 16
o2n_mod_entry:
    sub  sp, sp, #0x320
    stp  x0, x1, [sp, #0x0]
    stp  x2, x3, [sp, #0x10]
    stp  x4, x5, [sp, #0x20]
    stp  x6, x7, [sp, #0x30]
    stp  x8, x9, [sp, #0x40]
    stp  x10, x11, [sp, #0x50]
    stp  x12, x13, [sp, #0x60]
    stp  x14, x15, [sp, #0x70]
    add  x0, sp, #0x320
    ldp  x0, x1, [x0]           // the game's x16, x17
    stp  x0, x1, [sp, #0x80]
    stp  x18, x19, [sp, #0x90]
    stp  x20, x21, [sp, #0xa0]
    stp  x22, x23, [sp, #0xb0]
    stp  x24, x25, [sp, #0xc0]
    stp  x26, x27, [sp, #0xd0]
    stp  x28, x29, [sp, #0xe0]
    ldr  x0, [sp, #0x330]       // the game's x30
    add  x1, sp, #0x340         // the game's sp, above the veneer's 32 bytes
    stp  x0, x1, [sp, #0xf0]
    mrs  x0, nzcv
    str  x0, [sp, #0x100]
    str  x30, [sp, #0x310]
    add  x0, sp, #0x110
    stp  q0, q1, [x0, #0x0]
    stp  q2, q3, [x0, #0x20]
    stp  q4, q5, [x0, #0x40]
    stp  q6, q7, [x0, #0x60]
    stp  q8, q9, [x0, #0x80]
    stp  q10, q11, [x0, #0xa0]
    stp  q12, q13, [x0, #0xc0]
    stp  q14, q15, [x0, #0xe0]
    stp  q16, q17, [x0, #0x100]
    stp  q18, q19, [x0, #0x120]
    stp  q20, q21, [x0, #0x140]
    stp  q22, q23, [x0, #0x160]
    stp  q24, q25, [x0, #0x180]
    stp  q26, q27, [x0, #0x1a0]
    stp  q28, q29, [x0, #0x1c0]
    stp  q30, q31, [x0, #0x1e0]
    mov  w0, w17
    mov  x1, sp
    bl   o2n_mod_dispatch
    mov  w16, w0
    add  x0, sp, #0x110
    ldp  q0, q1, [x0, #0x0]
    ldp  q2, q3, [x0, #0x20]
    ldp  q4, q5, [x0, #0x40]
    ldp  q6, q7, [x0, #0x60]
    ldp  q8, q9, [x0, #0x80]
    ldp  q10, q11, [x0, #0xa0]
    ldp  q12, q13, [x0, #0xc0]
    ldp  q14, q15, [x0, #0xe0]
    ldp  q16, q17, [x0, #0x100]
    ldp  q18, q19, [x0, #0x120]
    ldp  q20, q21, [x0, #0x140]
    ldp  q22, q23, [x0, #0x160]
    ldp  q24, q25, [x0, #0x180]
    ldp  q26, q27, [x0, #0x1a0]
    ldp  q28, q29, [x0, #0x1c0]
    ldp  q30, q31, [x0, #0x1e0]
    ldr  x0, [sp, #0x100]
    msr  nzcv, x0
    ldp  x0, x1, [sp, #0x80]
    add  x2, sp, #0x320
    stp  x0, x1, [x2]           // the veneer restores x16, x17 from here
    ldr  x0, [sp, #0xf0]
    str  x0, [sp, #0x330]       // and x30
    ldr  x17, [sp, #0xf8]       // the context's sp, for O2N_MOD_RETURN
    ldr  x30, [sp, #0x310]
    ldp  x18, x19, [sp, #0x90]
    ldp  x20, x21, [sp, #0xa0]
    ldp  x22, x23, [sp, #0xb0]
    ldp  x24, x25, [sp, #0xc0]
    ldp  x26, x27, [sp, #0xd0]
    ldp  x28, x29, [sp, #0xe0]
    ldp  x2, x3, [sp, #0x10]
    ldp  x4, x5, [sp, #0x20]
    ldp  x6, x7, [sp, #0x30]
    ldp  x8, x9, [sp, #0x40]
    ldp  x10, x11, [sp, #0x50]
    ldp  x12, x13, [sp, #0x60]
    ldp  x14, x15, [sp, #0x70]
    ldp  x0, x1, [sp, #0x00]
    add  sp, sp, #0x320
    ret
    .size o2n_mod_entry, . - o2n_mod_entry
