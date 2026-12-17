// Stand-in "game" code for the emulated mod hook test: small functions with the kinds of instruction a hook site holds.
// In a writable + executable section, so the test can install hooks into it as boot.c does into main.
    .section .gamecode,"awx",@progbits
    .balign 16
    .global g_entry, g_mid, g_mid_site, g_fmid, g_skip, g_b, g_bl, g_bl_site, g_adrp, g_chain, g_preserve, g_preserve_site
    .global g_blback, g_blback_site, g_bback
    .global g_plain, g_patch, g_out_ptr, g_data
g_entry:                        // long (long a, long b): a + b; its first instruction is the entry hook site
    stp  x29, x30, [sp, #-16]!
    mov  x29, sp
    add  x0, x0, x1
    ldp  x29, x30, [sp], #16
    ret
g_mid:                          // long (long a): a + 5 (x19 = 5; the add is the site)
    stp  x19, x20, [sp, #-16]!
    mov  x19, #5
g_mid_site:
    add  x0, x0, x19
    ldp  x19, x20, [sp], #16
    ret
g_fmid:                         // float (float a, float b): a + b (the fadd is the site)
    fadd s0, s0, s1
    ret
g_skip:                         // long (long a): a + 1 + 10 (the first add is the site)
    add  x0, x0, #1
    add  x0, x0, #10
    ret
g_b:                            // long (long a): a + 2 (a b over an add of 100 is the site)
    b    1f
    add  x0, x0, #100
1:  add  x0, x0, #2
    ret
g_bl:                           // long (long a): a * 3 + 1 (the bl is the site)
    stp  x29, x30, [sp, #-16]!
g_bl_site:
    bl   g_helper3
    add  x0, x0, #1
    ldp  x29, x30, [sp], #16
    ret
g_helper3:
    add  x1, x0, x0
    add  x0, x0, x1
    ret
g_adrp:                         // long (void): g_data (the adrp is the site)
    adrp x0, g_data
    ldr  x0, [x0, #:lo12:g_data]
    ret
g_helper5:                      // a backward target for the bl and b below
    add  x0, x0, #5
    ret
g_blback:                       // long (long a): a + 5 + 1 (a bl backwards is the site)
    stp  x29, x30, [sp, #-16]!
g_blback_site:
    bl   g_helper5
    add  x0, x0, #1
    ldp  x29, x30, [sp], #16
    ret
g_bback:                        // long (long a): a + 5 (a b backwards is the site)
    b    g_helper5
g_chain:                        // long (long a): a + 1 (two hooks on the add)
    add  x0, x0, #1
    ret
g_plain:                        // long (long a, long b): a + b, x1 = the sp it ran on (for the native call on a scratch stack)
    stp  x29, x30, [sp, #-16]!
    add  x0, x0, x1
    add  x1, sp, #16
    ldp  x29, x30, [sp], #16
    ret
// void (void): sets every register and NZCV to known values, runs the site (a nop), dumps x0..x30, NZCV and q0..q31 in
// O2nModCtx layout to *g_out_ptr. Keeps the C caller's x19..x30 and d8..d15.
g_preserve:
    sub  sp, sp, #0xa0
    stp  x19, x20, [sp, #0x00]
    stp  x21, x22, [sp, #0x10]
    stp  x23, x24, [sp, #0x20]
    stp  x25, x26, [sp, #0x30]
    stp  x27, x28, [sp, #0x40]
    stp  x29, x30, [sp, #0x50]
    stp  d8, d9, [sp, #0x60]
    stp  d10, d11, [sp, #0x70]
    stp  d12, d13, [sp, #0x80]
    stp  d14, d15, [sp, #0x90]
    sub  sp, sp, #0x310
    .irp n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    mov  x9, #(0x1000 + \n)
    dup  v\n\().2d, x9
    .endr
    .irp n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29
    mov  x\n, #(0x100 + \n)
    .endr
    mov  x30, #0x11e
    mov  x9, #0xa0000000
    msr  nzcv, x9
    mov  x9, #0x109
g_preserve_site:
    nop
    stp  x0, x1, [sp, #0x00]
    stp  x2, x3, [sp, #0x10]
    stp  x4, x5, [sp, #0x20]
    stp  x6, x7, [sp, #0x30]
    stp  x8, x9, [sp, #0x40]
    stp  x10, x11, [sp, #0x50]
    stp  x12, x13, [sp, #0x60]
    stp  x14, x15, [sp, #0x70]
    stp  x16, x17, [sp, #0x80]
    stp  x18, x19, [sp, #0x90]
    stp  x20, x21, [sp, #0xa0]
    stp  x22, x23, [sp, #0xb0]
    stp  x24, x25, [sp, #0xc0]
    stp  x26, x27, [sp, #0xd0]
    stp  x28, x29, [sp, #0xe0]
    str  x30, [sp, #0xf0]
    mrs  x0, nzcv
    str  x0, [sp, #0x100]
    add  x0, sp, #0x110
    stp  q0, q1, [x0, #0]
    stp  q2, q3, [x0, #32]
    stp  q4, q5, [x0, #64]
    stp  q6, q7, [x0, #96]
    stp  q8, q9, [x0, #128]
    stp  q10, q11, [x0, #160]
    stp  q12, q13, [x0, #192]
    stp  q14, q15, [x0, #224]
    stp  q16, q17, [x0, #256]
    stp  q18, q19, [x0, #288]
    stp  q20, q21, [x0, #320]
    stp  q22, q23, [x0, #352]
    stp  q24, q25, [x0, #384]
    stp  q26, q27, [x0, #416]
    stp  q28, q29, [x0, #448]
    stp  q30, q31, [x0, #480]
    adrp x1, g_out_ptr
    ldr  x1, [x1, #:lo12:g_out_ptr]
    mov  x2, #0
1:  ldr  x3, [sp, x2]
    str  x3, [x1, x2]
    add  x2, x2, #8
    cmp  x2, #0x310
    b.lo 1b
    add  sp, sp, #0x310
    ldp  x19, x20, [sp, #0x00]
    ldp  x21, x22, [sp, #0x10]
    ldp  x23, x24, [sp, #0x20]
    ldp  x25, x26, [sp, #0x30]
    ldp  x27, x28, [sp, #0x40]
    ldp  x29, x30, [sp, #0x50]
    ldp  d8, d9, [sp, #0x60]
    ldp  d10, d11, [sp, #0x70]
    ldp  d12, d13, [sp, #0x80]
    ldp  d14, d15, [sp, #0x90]
    add  sp, sp, #0xa0
    ret
    .balign 8
g_patch:                        // the patch area the veneers go into
    .space 4096
    .data
    .balign 8
g_out_ptr: .quad 0
g_data:    .quad 0x5eed
    .text
    .global _start
_start:
    mov  x0, sp
    bl   test_main
    mov  x8, #93                // exit(x0)
    svc  #0
