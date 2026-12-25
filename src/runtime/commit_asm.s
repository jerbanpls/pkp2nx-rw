/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Lazy memory: the exception entry (o2n/commit.h), and what goes with it.

   The kernel starts a user exception at the process's entry point, and libnx's
   crt0 passes it to __libnx_exception_entry (x0: the kind, x1: the kernel's
   frame), which the link leads here (--wrap). There are three ways out:

     resume     svcReturnFromException(0): the instruction runs again. The
                kernel takes x0..x8, lr, sp, pc and pstate from its frame, and
                the rest as it is at that SVC.
     crash      to libnx's entry, with x0, x1, x9..x30 and sp as they came. A
                second thread is sent to sleep instead (see crash below).
     fix-up     a read of o2n_safe_all_zero or o2n_safe_copy that faulted goes
                on where both answer that they could not read.

   An SVC clears x8..x17, so everything but x2..x8 (which the frame has) is
   saved on the way in, and kept values are in x19..x28. The stack is the
   kernel's: 0x140 bytes. The kernel lets in one thread of the process at a
   time, so what is here needs no lock and one save area is enough. The thread
   may hold any lock of the runtime's: nothing here takes one or logs. */

    /* The kernel's frame */
    .equ F_LR,  0x48
    .equ F_PC,  0x58
    .equ F_ESR, 0x6c
    .equ F_FAR, 0x70

    /* ESR: a data abort of the process's own, and the kinds of it that memory
       which comes and goes makes, at any table level */
    .equ EC_DATA_ABORT, 0x24
    .equ DFSC_MASK,     0x3c
    .equ DFSC_NOT_THERE, 0x04
    .equ DFSC_NO_WRITE,  0x0c

    .equ TLS_DISABLE, 0x100         /* the SDK's critical sections (o2n/pinfault.h) */

    /* O2nCommit; commit.h asserts the offsets */
    .equ C_BASE,       0x00         /* and limit */
    .equ C_BITMAP,     0x10
    .equ C_SHIFT,      0x18
    .equ C_ENABLED,    0x1c
    .equ C_CHUNKS,     0x20
    .equ C_FAULTS,     0x28
    .equ C_REPEATS,    0x30
    .equ C_FAIL_RC,    0x38
    .equ C_FAIL_COUNT, 0x3c
    .equ C_FAIL_ADDR,  0x40
    .equ C_PC_OTHER,   0x48
    .equ C_REPEAT_FAR, 0x50
    .equ C_REPEAT_RUN, 0x58
    .equ C_GAVE_UP,    0x5c
    .equ C_PCS,        0x60         /* 64 of these: */
    .equ PC_COUNT,     0x08
    .equ PC_LR,        0x10
    .equ PC_SIZE_LOG2, 5
    .equ C_OOM_WANT,   0x860
    .equ C_OOM_GEN,    0x864
    .equ C_OOM_WAITS,  0x868
    .equ C_ZREC,       0x870
    .equ C_HOLES,      0x878
    .equ C_FILLING,    0x880

    /* O2nGiveback; giveback.h asserts them */
    .equ GB_BASE,   0x00            /* and size */
    .equ GB_BITS,   0x10
    .equ GB_OUT,    0x18
    .equ GB_TAKEN,  0x30
    .equ GB_FAULTS, 0x38
    .equ GB_OWN,    0x40
    .equ GB_SHIFT,  16

    .equ RC_LIMIT,  0x10801         /* O2N_COMMIT_RC_* */
    .equ RC_NOMEM,  0xd001
    .equ RC_MOVED,  0xfa01
    .equ OOM_TRIES, 400
    .equ OOM_WAIT,  5000000         /* ns */
    .equ OOM_MOST,  6 * 19200000    /* O2N_COMMIT_OOM_MOST_NS, in the clock's ticks */

    .equ REPEATS_FAST, 8            /* resumed at once; the others after REPEAT_WAIT */
    .equ REPEATS_MAX,  520          /* about half a second */
    .equ REPEAT_WAIT,  1000000      /* ns */
    .equ PC_PROBES,    4

    .equ SVC_QUERY_MEMORY,  0x06
    .equ SVC_SLEEP,         0x0b
    .equ SVC_RETURN,        0x28
    .equ SVC_MAP_PHYSICAL,  0x2c
    .equ SVC_UNMAP_PHYSICAL, 0x2d
    .equ SVC_WAIT_ADDRESS,  0x34
    .equ SVC_SIGNAL_ADDRESS, 0x35
    .equ SVC_SYNC_PREEMPTION, 0x36

    .macro addr reg, symbol
    adrp    \reg, \symbol
    add     \reg, \reg, :lo12:\symbol
    .endm

    .macro load reg, symbol
    adrp    x6, \symbol
    ldr     \reg, [x6, :lo12:\symbol]
    .endm

    .macro const reg, value
    movz    \reg, #((\value) & 0xffff)
    movk    \reg, #((\value) >> 16), lsl #16
    .endm

    /* *(uint64_t *)(base + offset) += by, atomically. x5..x7 lost. */
    .macro count base, offset, by=1
    add     x5, \base, #\offset
.Lcount\@:
    ldxr    x6, [x5]
    add     x6, x6, #\by
    stxr    w7, x6, [x5]
    cbnz    w7, .Lcount\@
    .endm

    /* x3: the word of bitmap \map (a register) with bit x25; x4: its mask. */
    .macro bit_x25 map
    lsr     x3, x25, #6
    add     x3, \map, x3, lsl #3
    mov     x4, #1
    lsl     x4, x4, x25             /* mod 64 */
    .endm

    /* The registers as they came, on the stack */
    .equ SAVED, 0xb0
    .macro saved_regs op
    \op     x0, x1, [sp, #0x00]
    \op     x9, x10, [sp, #0x10]
    \op     x11, x12, [sp, #0x20]
    \op     x13, x14, [sp, #0x30]
    \op     x15, x16, [sp, #0x40]
    \op     x17, x30, [sp, #0x50]
    \op     x19, x20, [sp, #0x60]
    \op     x21, x22, [sp, #0x70]
    \op     x23, x24, [sp, #0x80]
    \op     x25, x26, [sp, #0x90]
    \op     x27, x28, [sp, #0xa0]
    .endm

    /* A function that others call, too: from "entry", or with a section of its own
       from "function", to "done", which gives crash reports and scripts its size. */
    .macro entry name
    .global \name
    .type   \name, %function
    .balign 8
\name:
    .endm
    .macro function name
    .section .text.\name, "ax", %progbits
    entry   \name
    .endm
    .macro done name
    .size   \name, . - \name
    .endm

    /* --- the exception entry --- */

    /* Kept in all of it:
         x19  the kernel's frame     x20  g_o2n_commit
         x21  the address            x25  its chunk's number
         x22  its chunk, and x24 the size of that (map_chunk) */
    function __wrap___libnx_exception_entry
    cbz     x1, .Llibnx             /* no frame: libnx aborts */
    sub     sp, sp, #SAVED
    saved_regs stp
    mov     x19, x1
    addr    x20, g_o2n_commit
    ldr     x21, [x19, #F_FAR]
    ldr     w1, [x19, #F_ESR]
    lsr     w2, w1, #26
    cmp     w2, #EC_DATA_ABORT
    b.ne    crash

    ldr     x2, [x19, #F_PC]
    adr     x3, .Lcopy_read
    adr     x4, .Lzero_read
    cmp     x2, x3
    ccmp    x2, x4, #4, ne
    b.ne    .Lnot_ours
    adr     x4, .Lunreadable
    str     x4, [x19, #F_PC]
    b       resume
.Lnot_ours:

    /* In a critical section of the SDK the thread may be pinned, and then the
       only SVC it may call is ReturnFromException. o2n_pinned_fault has a
       helper thread do the work: 0, resume. */
    mrs     x2, tpidrro_el0
    ldrh    w2, [x2, #TLS_DISABLE]
    cbz     w2, .Lnot_pinned
    load    x2, g_o2n_zstack_top
    cbz     x2, crash               /* no stack to call it on */
    mov     x0, x19                 /* and w1 is the ESR */
    addr    x7, o2n_pinned_fault
    bl      run_c
    cbz     w0, resume
    b       crash
.Lnot_pinned:

    and     w2, w1, #DFSC_MASK
    cmp     w2, #DFSC_NOT_THERE
    ccmp    w2, #DFSC_NO_WRITE, #4, ne
    b.ne    crash

    /* --- the game's heap --- */
    ldr     w3, [x20, #C_ENABLED]
    cbz     w3, not_heap
    ldp     x3, x4, [x20, #C_BASE]
    sub     x5, x21, x3
    cmp     x5, x4
    b.hs    not_heap
    /* Memory that is there but read-only: a reclaim looks whether it is all
       zero (o2n_commit_reclaim). It is soon writable again, or gone. */
    cmp     w2, #DFSC_NO_WRITE
    b.eq    again

    ldr     w4, [x20, #C_SHIFT]
    lsr     x25, x5, x4
    lsl     x22, x25, x4
    add     x22, x22, x3
    mov     x24, #1
    lsl     x24, x24, x4
    /* With the heap aliased (o2n/heapalias.h) chunks are mapped by C code. */
    load    x2, g_o2n_heap_delta
    addr    x3, o2n_heap_map
    cmp     x2, #0
    csel    x27, xzr, x3, eq

    ldr     x2, [x20, #C_BITMAP]
    bit_x25 x2
    ldr     x2, [x3]
    tst     x2, x4
    b.eq    .Lfirst_touch

    /* The chunk is marked mapped. RAM compression (o2n/zram.h) may have its
       data: a record of ~0, another thread is at it. o2n_zram_fault brings it
       back: 0, done; 1, not now; else it cannot. */
    ldr     x2, [x20, #C_ZREC]
    cbz     x2, .Lhole
    ldr     w2, [x2, x25, lsl #2]
    cbz     w2, .Lhole
    cmn     w2, #1
    b.eq    again
    mov     x0, x25
    addr    x7, o2n_zram_fault
    bl      run_c
    cbz     w0, resume
    cmp     w0, #1
    b.eq    again
    b       not_heap

    /* A reclaim may have taken pages out of it, and a map puts back those that
       are not there. Or nothing is missing: another thread was first, or the
       kernel has the page away for a moment (it changes the caching of a
       range, or a request has the buffer). So the result does not matter, but
       for a lack of memory: the repeats would each wait for it again.
       The mark goes as in o2n_commit_refill: first the chunk counts as being
       filled, then the mark goes, and it is back if the map fails. */
.Lhole:
    ldr     x2, [x20, #C_HOLES]
    cbz     x2, .Lcomplete
    bit_x25 x2
    ldr     x2, [x3]
    tst     x2, x4
    b.eq    .Lcomplete
    count   x20, C_FILLING
1:  ldaxr   x5, [x3]
    bic     x6, x5, x4
    stlxr   w7, x6, [x3]
    cbnz    w7, 1b
    bl      map_chunk
    cbz     w0, 3f
    ldr     x2, [x20, #C_HOLES]
    bit_x25 x2
2:  ldaxr   x5, [x3]
    orr     x6, x5, x4
    stlxr   w7, x6, [x3]
    cbnz    w7, 2b
3:  dmb     ish
    count   x20, C_FILLING, -1
    b       .Lfilled
.Lcomplete:
    bl      map_chunk
.Lfilled:
    cbz     w1, again
    bl      note_failure
    b       not_heap

.Lfirst_touch:
    bl      map_chunk
    cbz     w0, .Lmark
    bl      note_failure
    b       not_heap

.Lmark:
    ldr     x2, [x20, #C_BITMAP]
    bit_x25 x2
1:  ldaxr   x5, [x3]
    orr     x6, x5, x4
    stlxr   w7, x6, [x3]
    cbnz    w7, 1b
    tst     x5, x4
    b.ne    .Lmarked                /* o2n_commit_range was first, and counted it */
    count   x20, C_CHUNKS
    count   x20, C_FAULTS

    /* Who touched it, for the status lines: a hash table by pc and lr, with
       PC_PROBES places for each pair. An lr that is no return address (a copy
       routine may keep data in x30) is 0, or it would fill the table. */
    ldr     x1, [x19, #F_PC]
    ldr     x2, [x19, #F_LR]
    ldp     x3, x4, [x20, #C_BASE]
    sub     x3, x2, x3
    cmp     x3, x4
    ccmp    x2, #0, #4, hs          /* in the heap: as if equal to 0 */
    csel    x2, xzr, x2, eq
    tst     x2, #3
    csel    x2, x2, xzr, eq
    eor     x3, x1, x2
    lsl     x3, x3, #(PC_SIZE_LOG2 - 2) /* the place in bytes; pcs are multiples of 4 */
    add     x9, x20, #C_PCS
    mov     w4, #PC_PROBES
2:  and     x3, x3, #(63 << PC_SIZE_LOG2)
    add     x10, x9, x3
    ldr     x6, [x10]
    cbz     x6, 3f
    ldr     x7, [x10, #PC_LR]
    cmp     x6, x1
    ccmp    x7, x2, #0, eq
    b.eq    4f
    add     x3, x3, #(1 << PC_SIZE_LOG2)
    subs    w4, w4, #1
    b.ne    2b
    count   x20, C_PC_OTHER
    b       .Lmarked
3:  str     x2, [x10, #PC_LR]       /* before the pc, by which a pair is found */
    str     x1, [x10]
4:  count   x10, PC_COUNT

.Lmarked:
    str     xzr, [x20, #C_REPEAT_FAR]
    b       resume

    /* --- memory given back from the GPU's pools (o2n/giveback.h) --- */

    /* The game should not touch it, but if it does it gets new zero pages. In
       a range where the game's own memory is given back too (own), a chunk can
       be back already, or be read-only while a reclaim looks at it. */
not_heap:
    addr    x23, g_o2n_gb
    ldr     x2, [x23, #GB_BITS]
    cbz     x2, crash
    ldp     x3, x4, [x23, #GB_BASE]
    sub     x5, x21, x3
    cmp     x5, x4
    b.hs    crash
    lsr     x25, x5, #GB_SHIFT
    ldr     w6, [x19, #F_ESR]
    and     w6, w6, #DFSC_MASK
    cmp     w6, #DFSC_NO_WRITE
    b.eq    .Lown_only
    bit_x25 x2
    ldr     x2, [x3]
    tst     x2, x4
    b.ne    .Ltake_back
.Lown_only:
    ldr     w2, [x23, #GB_OWN]
    cbnz    w2, again
    b       crash

.Ltake_back:
    mov     x24, #(1 << GB_SHIFT)
    and     x22, x21, #~((1 << GB_SHIFT) - 1)
    mov     x27, #0
    bl      map_chunk
    cbnz    w0, crash
    addr    x23, g_o2n_gb
    ldr     x2, [x23, #GB_BITS]
    bit_x25 x2
1:  ldaxr   x5, [x3]
    bic     x6, x5, x4
    stlxr   w7, x6, [x3]
    cbnz    w7, 1b
    tst     x5, x4
    b.eq    resume                  /* another thread was first, and counted it */
    add     x3, x23, #GB_OUT
2:  ldxr    x5, [x3]
    subs    x5, x5, x24
    csel    x5, xzr, x5, lo
    stxr    w7, x5, [x3]
    cbnz    w7, 2b
    count   x23, GB_TAKEN, (1 << GB_SHIFT)
    count   x23, GB_FAULTS
    b       resume

    /* --- the memory is about to be right: try again --- */

    /* Gives up when one address has come here REPEATS_MAX times in a row. */
again:
    ldr     x2, [x20, #C_REPEAT_FAR]
    ldr     w3, [x20, #C_REPEAT_RUN]
    cmp     x2, x21
    csel    w3, w3, wzr, eq
    add     w3, w3, #1
    str     x21, [x20, #C_REPEAT_FAR]
    str     w3, [x20, #C_REPEAT_RUN]
    cmp     w3, #REPEATS_MAX
    b.hi    .Lgive_up
    count   x20, C_REPEATS
    cmp     w3, #REPEATS_FAST
    b.ls    resume
    /* QueryMemory waits for the page table's lock, which who changes a range
       has. */
    addr    x0, save_info
    mov     x2, x21
    svc     #SVC_QUERY_MEMORY
    const   x0, REPEAT_WAIT
    svc     #SVC_SLEEP

resume:
    saved_regs ldp
    add     sp, sp, #SAVED
.Lreturn:
    mov     w0, #0
    svc     #SVC_RETURN
    brk     #0

.Lgive_up:
    ldr     w2, [x20, #C_GAVE_UP]
    add     w2, w2, #1
    str     w2, [x20, #C_GAVE_UP]

    /* --- the crash report --- */

    /* libnx leaves the exception before its handler runs, and that has one
       stack and one register dump for all threads. So the first thread here
       (g_o2n_crash_owner: its TLS address) has the report, also if it faults
       again in it. Any other is sent to a loop that sleeps, which leaves the
       exception too: the faults of lazy memory go on being served. */
crash:
    saved_regs ldp
    add     sp, sp, #SAVED
    mrs     x2, tpidrro_el0
    addr    x3, g_o2n_crash_owner
1:  ldaxr   x4, [x3]
    cbnz    x4, 2f
    stxr    w5, x2, [x3]
    cbnz    w5, 1b
    b       .Llibnx
2:  clrex
    cmp     x4, x2
    b.eq    .Llibnx
    /* Pinned threads have to unpin themselves first. The fault may also be
       from there: the kernel refused, as the thread was not pinned. */
    adr     x3, o2n_crash_park
    adr     x4, o2n_crash_park_pinned
    ldr     x5, [x1, #F_PC]
    sub     x5, x5, x4
    cmp     x5, #4
    b.ls    3f
    ldrh    w2, [x2, #TLS_DISABLE]
    cmp     w2, #0
    csel    x3, x3, x4, eq
    addr    x4, g_o2n_crash_parked
    count   x4, 0
3:  str     x3, [x1, #F_PC]
    b       .Lreturn

.Llibnx:
    b       __real___libnx_exception_entry
    done    __wrap___libnx_exception_entry

    /* --- what the entry calls --- */

    /* Maps x24 bytes at x22, with the C function x27 if there is one. Without
       memory it asks the supervisor for a reclaim pass (oom_want), waits for
       what that gives back (as o2n_commit_oom_wait does), and tries again: up
       to OOM_TRIES waits that ran their full time, and OOM_MOST in all (as
       o2n_commit_oom_again does). w0: the last result; w1: whether that was a
       lack of memory. x23, x26, x28 used. */
    .type   map_chunk, %function
    .balign 4
map_chunk:
    mov     x28, x30
    mov     w23, #0
1:  mov     x0, x22
    mov     x1, x24
    cbz     x27, 2f
    mov     x7, x27
    bl      run_c
    b       3f
2:  svc     #SVC_MAP_PHYSICAL
3:  const   w2, RC_LIMIT
    mov     w3, #RC_NOMEM
    cmp     w0, w2
    ccmp    w0, w3, #4, ne
    cset    w1, eq
    b.ne    6f
    cmp     w23, #OOM_TRIES
    b.hs    6f
    mrs     x2, cntpct_el0
    addr    x5, g_oom_from
    ldr     x3, [x5]
    cbnz    x3, 7f
    str     x2, [x5]                /* the first wait of this map */
    mov     x3, x2
7:  sub     x2, x2, x3
    const   x3, OOM_MOST
    cmp     x2, x3
    b.hs    8f

    mov     w2, #1
    str     w2, [x20, #C_OOM_WANT]
    count   x20, C_OOM_WAITS
    dmb     ish                     /* counted, then oom_gen is read (o2n_commit_oom_freed) */
    /* Read before the signal: the supervisor may run at once on this core, and
       give memory back before the wait. */
    ldr     w26, [x20, #C_OOM_GEN]
    adrp    x2, g_o2n_oom_wake
    ldrb    w2, [x2, :lo12:g_o2n_oom_wake]
    cbz     w2, 4f
    add     x0, x20, #C_OOM_WANT
    mov     w1, #0                  /* Signal */
    mov     w2, #0
    mov     w3, #1                  /* one thread: the supervisor */
    svc     #SVC_SIGNAL_ADDRESS
4:  add     x0, x20, #C_OOM_GEN
    mov     w1, #2                  /* WaitIfEqual */
    mov     w2, w26
    const   x3, OOM_WAIT
    svc     #SVC_WAIT_ADDRESS
    mov     w2, #RC_MOVED
    cmp     w0, #0
    ccmp    w0, w2, #4, ne
    b.eq    5f
    add     w23, w23, #1            /* also when it could not wait: this ends */
    b       1b
5:  addr    x2, g_o2n_oom_woken     /* memory came back: not a try */
    count   x2, 0
    b       1b
8:  addr    x2, g_o2n_oom_late
    count   x2, 0
6:  addr    x2, g_oom_from
    str     xzr, [x2]
    ret     x28
    done    map_chunk

    /* The map of x22 failed with w0. */
    .type   note_failure, %function
    .balign 4
note_failure:
    ldr     w2, [x20, #C_FAIL_RC]
    cbnz    w2, 1f                  /* the first one's are kept */
    str     w0, [x20, #C_FAIL_RC]
    str     x22, [x20, #C_FAIL_ADDR]
1:  ldr     w2, [x20, #C_FAIL_COUNT]
    add     w2, w2, #1
    str     w2, [x20, #C_FAIL_COUNT]
    ret
    done    note_failure

    /* The C function x7 with x0 and x1, on a stack of the runtime's. C keeps
       x19..x29; the entry has saved x9..x17; the rest that the thread needs
       is saved here. w0: its result. x26 used. */
    .type   run_c, %function
    .balign 4
run_c:
    mov     x26, x30
    addr    x5, save_c
    mov     x2, sp
    mrs     x3, fpsr
    mrs     x4, fpcr
    stp     x2, x18, [x5], #16
    stp     x3, x4, [x5], #16
    st1     {v0.2d-v3.2d}, [x5], #64
    st1     {v4.2d-v7.2d}, [x5], #64
    st1     {v8.2d-v11.2d}, [x5], #64
    st1     {v12.2d-v15.2d}, [x5], #64
    st1     {v16.2d-v19.2d}, [x5], #64
    st1     {v20.2d-v23.2d}, [x5], #64
    st1     {v24.2d-v27.2d}, [x5], #64
    st1     {v28.2d-v31.2d}, [x5]
    load    x2, g_o2n_zstack_top
    mov     sp, x2
    blr     x7
    addr    x5, save_c
    ldp     x2, x18, [x5], #16
    ldp     x3, x4, [x5], #16
    ld1     {v0.2d-v3.2d}, [x5], #64
    ld1     {v4.2d-v7.2d}, [x5], #64
    ld1     {v8.2d-v11.2d}, [x5], #64
    ld1     {v12.2d-v15.2d}, [x5], #64
    ld1     {v16.2d-v19.2d}, [x5], #64
    ld1     {v20.2d-v23.2d}, [x5], #64
    ld1     {v24.2d-v27.2d}, [x5], #64
    ld1     {v28.2d-v31.2d}, [x5]
    msr     fpsr, x3
    msr     fpcr, x4
    mov     sp, x2
    ret     x26
    done    run_c

    /* --- where other threads sleep during a crash report --- */

    /* A pinned thread may not sleep, and keeps its core from every other thread
       of the process, the reporting one too. This unpins it; the kernel refuses
       it to a thread that is not pinned, and that faults here. Then it is like
       any other and runs on into the next function. */
    entry   o2n_crash_park_pinned
    svc     #SVC_SYNC_PREEMPTION

    /* For good: the report ends the game. Uses no stack. */
    entry   o2n_crash_park
1:  mov     x0, #0x7fffffffffffffff
    svc     #SVC_SLEEP
    b       1b
    done    o2n_crash_park
    done    o2n_crash_park_pinned

    /* --- reads that may fault --- */

    /* Each has one instruction that reads, .L*_read. When that faults, the entry
       has it go on at .Lunreadable. No stack is used, so that serves both. */

    /* int o2n_safe_all_zero(const void *p, size_t n): whether n bytes are all
       zero; p and n are multiples of 8. */
    entry   o2n_safe_all_zero
    add     x1, x0, x1
    b       2f
.Lzero_read:
    ldr     x2, [x0], #8
    cbnz    x2, 3f
2:  cmp     x0, x1
    b.lo    .Lzero_read
    mov     w0, #1
    ret
3:  mov     w0, #0
    ret
.Lunreadable:
    mov     w0, #-1
    ret
    done    o2n_safe_all_zero

    /* int o2n_safe_copy(void *dst, const void *src, size_t n): 0; n is a
       multiple of 16. */
    entry   o2n_safe_copy
    mov     x3, #0                  /* how far both are */
    b       2f
.Lcopy_read:
    ldr     q0, [x1, x3]
    str     q0, [x0, x3]            /* dst is ours: this one cannot fault */
    add     x3, x3, #16
2:  cmp     x3, x2
    b.lo    .Lcopy_read
    mov     w0, #0
    ret
    done    o2n_safe_copy

    /* --- the SVCs for C, also on game threads --- */

    /* uint32_t o2n_commit_svc_map(uint64_t addr, uint64_t size), and _unmap */
    function o2n_commit_svc_map
    svc     #SVC_MAP_PHYSICAL
    ret
    done    o2n_commit_svc_map

    function o2n_commit_svc_unmap
    svc     #SVC_UNMAP_PHYSICAL
    ret
    done    o2n_commit_svc_unmap

    /* --- the self-test's fault --- */

    /* void o2n_commit_test_regs(uint64_t addr): gives every register a value of
       its own, stores to addr, which is not mapped, and then writes them there
       as commit_test.c reads them: x<n> at 8n, NZCV at 0x100, q<n> at
       0x200 + 16n. Not x18, which is the platform's. */
    .equ DUMP_NZCV, 0x100
    .equ DUMP_Q,    0x200
    .equ KEPT, 0xa0
    .macro kept_regs op
    \op     x29, x30, [sp, #0x00]
    \op     x19, x20, [sp, #0x10]
    \op     x21, x22, [sp, #0x20]
    \op     x23, x24, [sp, #0x30]
    \op     x25, x26, [sp, #0x40]
    \op     x27, x28, [sp, #0x50]
    \op     d8, d9, [sp, #0x60]
    \op     d10, d11, [sp, #0x70]
    \op     d12, d13, [sp, #0x80]
    \op     d14, d15, [sp, #0x90]
    .endm

    /* The macro \what for each register that is tested: q0 to q31, or the x
       registers but for x0, which has the address, and x18. */
    .macro each_q what
    .irp    n, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31
    \what   \n
    .endr
    .endm
    .macro each_x what
    .irp    n, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30
    \what   \n
    .endr
    .endm
    .macro q_value n
    mov     x1, #(0x5100 + \n)
    dup     v\n\().2d, x1
    .endm
    .macro x_value n
    mov     x\n, #(0xa500 + \n)
    .endm
    .macro q_dump n
    str     q\n, [x0, #(DUMP_Q + 16 * \n)]
    .endm
    .macro x_dump n
    str     x\n, [x0, #(8 * \n)]
    .endm

    function o2n_commit_test_regs
    sub     sp, sp, #KEPT
    kept_regs stp
    mov     w1, #0x60000000         /* Z and C; nothing below sets flags */
    msr     nzcv, x1
    each_q  q_value                 /* first: made in x1 */
    each_x  x_value

    str     x0, [x0]                /* the fault */

    each_x  x_dump
    mrs     x1, nzcv
    str     x1, [x0, #DUMP_NZCV]
    each_q  q_dump
    kept_regs ldp
    add     sp, sp, #KEPT
    ret
    done    o2n_commit_test_regs

    .section .bss.o2n_commit_save, "aw", %nobits
    .balign 16
save_c:                             /* run_c: sp, x18, fpsr, fpcr, q0..q31 */
    .space  0x220
g_oom_from:                         /* map_chunk: the tick of its first wait, 0: none yet */
    .space  0x8
    .balign 16
save_info:                          /* QueryMemory's MemoryInfo, not read */
    .space  0x30
