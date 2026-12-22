// The Audio filters row: quicker versions of two float biquad filters that
// the sound engine runs on the audio thread for each playing voice, and rain
// or water mean many voices. After a change run scripts/o2n_cave.py on this
// file; it writes patches/80-audio.ini.
//
// A filter object holds five coefficients c0..c4 (feedback terms are added,
// not subtracted) at +0x08..+0x18, its channel count at +0x1c, then from +0x24
// two past inputs per channel and after all of those two past outputs per
// channel. A sample is
//     out = in*c0 + in1*c1 + in2*c2 + out1*c3 + out2*c4
// accumulated with fused multiply-adds, starting from the in1 term. Channels
// that a call does not filter get their history zeroed, as in the game.
//
// Both routines are leaves with no stack and no writable data (the cave is
// read-only) and use caller-saved registers only.

//! base = 0x700
//! option = audio:game off Audio filters: Game's code
//! option = audio:fast on Audio filters: Faster
//! patch = @audio:fast main+0x120ec24 0xbc424d00 b:{filter_single} one-channel filter
//! patch = @audio:fast main+0x120f264 0x91009008 b:{filter_interleaved} interleaved filter

    .text
    .global filter_single
    .global filter_interleaved

// ---- one channel, main+0x120ec20 -----------------------------------------
// The patch replaces the second instruction. x0 = filter, x1 = samples,
// overwritten in place, w2 = sample count. Here the out2 term is added before
// the out1 term (the game does the opposite), so that each sample depends on
// the previous output through one multiply-add only; the last bit of a result
// can differ.
object      .req x0
buffer      .req x1
count       .req w2
in_hist     .req x8
out_hist    .req x9
channels    .req w10
remain      .req w11
index       .req x11

// The sample at byte `at`: `new` receives it, `out` the result.
.macro biquad_sample new, prev1, prev2, out, back1, back2, at
    ldr     \new, [buffer, #\at]
    fmul    \out, \prev1, s17
    fmadd   \out, \new, s16, \out
    fmadd   \out, \prev2, s18, \out
    fmadd   \out, \back2, s20, \out
    fmadd   \out, \back1, s19, \out
    str     \out, [buffer, #\at]
.endm

// s0, s1, s4 take turns holding inputs and s2, s3, s5 outputs, so that a
// round of three samples leaves the newest where the round began, unmoved.
    .p2align 4
filter_single:
    ldr     channels, [object, #0x1c]
    add     in_hist, object, #0x24
    add     out_hist, in_hist, channels, uxtw #3
    ldp     s0, s1, [in_hist]
    ldp     s2, s3, [out_hist]
    ldp     s16, s17, [object, #0x08]
    ldp     s18, s19, [object, #0x10]
    ldr     s20, [object, #0x18]
    subs    remain, count, #3
    b.lo    .Ltail
.Lthree:
    biquad_sample s4, s0, s1, s5, s2, s3, 0
    biquad_sample s1, s4, s0, s3, s5, s2, 4
    biquad_sample s0, s1, s4, s2, s3, s5, 8
    add     buffer, buffer, #12
    subs    remain, remain, #3
    b.hs    .Lthree
// 0 to 2 samples are left. Each exit stores the history from the registers
// that hold it at that point.
.Ltail:
    adds    remain, remain, #3
    b.eq    .Lkeep_none_extra
    biquad_sample s4, s0, s1, s5, s2, s3, 0
    cmp     remain, #1
    b.eq    .Lkeep_one_extra
    biquad_sample s1, s4, s0, s3, s5, s2, 4
    stp     s1, s4, [in_hist]
    stp     s3, s5, [out_hist]
    b       .Lothers
.Lkeep_one_extra:
    stp     s4, s0, [in_hist]
    stp     s5, s2, [out_hist]
    b       .Lothers
.Lkeep_none_extra:
    stp     s0, s1, [in_hist]
    stp     s2, s3, [out_hist]
.Lothers:                           // zero every channel but the first
    cmp     channels, #2
    b.lo    .Lsingle_end
    mov     remain, #1
.Lzero_other:
    str     xzr, [in_hist, index, lsl #3]
    str     xzr, [out_hist, index, lsl #3]
    add     remain, remain, #1
    cmp     remain, channels
    b.lo    .Lzero_other
.Lsingle_end:
    ret

    .unreq  count
    .unreq  channels
    .unreq  remain
    .unreq  index

// ---- interleaved, main+0x120f260 ----------------------------------------
// The patch replaces the second instruction, with the object's channel count
// already in w12. x0 = filter, w1 = channels in the buffer, x2 = interleaved
// samples, overwritten in place, w3 = frames. The game runs the channels one
// after another; here four or two run side by side, a channel per vector
// lane, with the game's operations in its order, so every bit of the result
// matches. A mono buffer is handed back to the game.
stride_w    .req w1
samples     .req x2
frames      .req w3
in_at       .req x4             // the group's input history
out_at      .req x5             // the group's output history
reader      .req x6
writer      .req x7
left        .req w10
used        .req w11            // channels to filter
total       .req w12            // channels the object has
step        .req x13            // bytes per frame
first       .req w14            // first channel of the group
rest        .req w15

// One frame of `lanes` channels. v16 holds c0..c3 and s17 holds c4.
.macro frame_of lanes, new, prev1, prev2, out, back1, back2
  .if \lanes == 1
    ld1     {\new\().s}[0], [reader], step
    fmul    \out\().2s, \prev1\().2s, v16.s[1]
    fmla    \out\().2s, \new\().2s, v16.s[0]
    fmla    \out\().2s, \prev2\().2s, v16.s[2]
    fmla    \out\().2s, \back1\().2s, v16.s[3]
    fmla    \out\().2s, \back2\().2s, v17.s[0]
    st1     {\out\().s}[0], [writer], step
  .elseif \lanes == 2
    ld1     {\new\().2s}, [reader], step
    fmul    \out\().2s, \prev1\().2s, v16.s[1]
    fmla    \out\().2s, \new\().2s, v16.s[0]
    fmla    \out\().2s, \prev2\().2s, v16.s[2]
    fmla    \out\().2s, \back1\().2s, v16.s[3]
    fmla    \out\().2s, \back2\().2s, v17.s[0]
    st1     {\out\().2s}, [writer], step
  .else
    ld1     {\new\().4s}, [reader], step
    fmul    \out\().4s, \prev1\().4s, v16.s[1]
    fmla    \out\().4s, \new\().4s, v16.s[0]
    fmla    \out\().4s, \prev2\().4s, v16.s[2]
    fmla    \out\().4s, \back1\().4s, v16.s[3]
    fmla    \out\().4s, \back2\().4s, v17.s[0]
    st1     {\out\().4s}, [writer], step
  .endif
.endm

// Loads (ld2) or stores (st2) the histories of `lanes` channels: v0 and v1
// the two inputs, v2 and v3 the two outputs, newest first.
.macro history insn, lanes
  .if \lanes == 1
    \insn   {v0.s, v1.s}[0], [in_at]
    \insn   {v2.s, v3.s}[0], [out_at]
  .elseif \lanes == 2
    \insn   {v0.2s, v1.2s}, [in_at]
    \insn   {v2.2s, v3.2s}, [out_at]
  .else
    \insn   {v0.4s, v1.4s}, [in_at]
    \insn   {v2.4s, v3.4s}, [out_at]
  .endif
.endm

// Every frame for one group of channels, three to a round, with v0, v1, v4
// rotating as inputs and v2, v3, v5 as outputs. A leftover of one or two
// frames moves the newest values back to v0..v3 before the store.
.macro channel_group lanes
  .if \lanes == 1
    movi    v0.2d, #0               // the unused lanes must hold zero
    movi    v1.2d, #0
    movi    v2.2d, #0
    movi    v3.2d, #0
    movi    v4.2d, #0
    movi    v5.2d, #0
  .endif
    history ld2, \lanes
    mov     writer, reader
    subs    left, frames, #3
    b.lo    .Lshort\@
.Lthrice\@:
    frame_of \lanes, v4, v0, v1, v5, v2, v3
    frame_of \lanes, v1, v4, v0, v3, v5, v2
    frame_of \lanes, v0, v1, v4, v2, v3, v5
    subs    left, left, #3
    b.hs    .Lthrice\@
.Lshort\@:
    adds    left, left, #3
    b.eq    .Lstore\@
    frame_of \lanes, v4, v0, v1, v5, v2, v3
    cmp     left, #1
    b.eq    .Lsingle\@
    frame_of \lanes, v1, v4, v0, v3, v5, v2
    mov     v0.16b, v1.16b          // after two
    mov     v1.16b, v4.16b
    mov     v2.16b, v3.16b
    mov     v3.16b, v5.16b
    b       .Lstore\@
.Lsingle\@:
    mov     v1.16b, v0.16b          // after one
    mov     v0.16b, v4.16b
    mov     v3.16b, v2.16b
    mov     v2.16b, v5.16b
.Lstore\@:
    history st2, \lanes
.endm

    .p2align 4
filter_interleaved:
    cmp     stride_w, #1
    b.ne    .Lside_by_side
    add     in_hist, object, #0x24  // what the patched word did
    b       main_120f268
.Lside_by_side:
    ldr     total, [object, #0x1c]
    add     in_hist, object, #0x24
    add     out_hist, in_hist, total, uxtw #3
    cmp     total, stride_w
    csel    used, total, stride_w, lo   // the smaller of the two counts
    cbz     frames, .Lzero_rest
    cbz     used, .Lzero_rest
    add     in_at, object, #0x08
    ld1     {v16.4s}, [in_at]
    ldr     s17, [object, #0x18]
    ubfiz   step, x1, #2, #32
    mov     first, #0
.Lnext_group:
    sub     rest, used, first
    add     in_at, in_hist, x14, lsl #3
    add     out_at, out_hist, x14, lsl #3
    add     reader, samples, x14, lsl #2
    cmp     rest, #4
    b.hs    .Lquad
    cmp     rest, #2
    b.hs    .Lpair
    channel_group 1
    add     first, first, #1
    b       .Lgroup_done
.Lpair:
    channel_group 2
    add     first, first, #2
    b       .Lgroup_done
.Lquad:
    channel_group 4
    add     first, first, #4
.Lgroup_done:
    cmp     first, used
    b.lo    .Lnext_group
.Lzero_rest:                        // channels the buffer has no data for
    cmp     used, total
    b.hs    .Linterleaved_end
.Lzero_channel:
    str     xzr, [out_hist, x11, lsl #3]
    str     xzr, [in_hist, x11, lsl #3]
    add     used, used, #1
    cmp     used, total
    b.lo    .Lzero_channel
.Linterleaved_end:
    ret
