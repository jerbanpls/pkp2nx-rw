// The Texture detail row: a size cap for the game's textures. After a change
// run scripts/o2n_cave.py on this file; it writes patches/10-texture-cap.ini.
//
// The loader of G1T textures (main+0x18ddd60) drops the top mip levels of a
// texture that is larger than a cap. Its arguments: x1 the texture header,
// x4 the extended header or 0, w3 the cap the caller asks for, as log2 of the
// side. It applies to textures with two or more levels. A resource's own
// properties replace the caller's cap with "none" (0x7fffffff), and then
// memory runs out on the way from the menu into the world. The loader reads
// that property in two places (main+0x18dde94 and main+0x18ddea8); each is
// sent here. The code puts the cap to use in w3 and joins the loader where it
// cuts the mip chain (main+0x18ddeb4). w0, x1 and x4 must survive; w8 to w14 are
// ours.
//
// The row's choices, as the cap on the longest side: 128 (default), 256,
// 512, and two mixed ones that give colour textures (BC1, G1T format 0x60,
// and BC7, 0x66) twice the cap of the rest: "256 colour" is 256/128, "512
// colour" is 512/256. Full is the game's own code and needs none of this.
// Memory of a world scene's mipped textures, 128 measured and the others
// estimated from it: about 100 MiB at 128, three times that at 256, 215 MiB
// for 256 colour, 635 MiB for 512 colour, 900 MiB at 512, 2.9 GB at Full.
// About 420 MiB were free, so the large ones are likely to run out.
//
// Two exceptions, both cheap:
// - RGBA8 (format 0x0a) is never capped below 512. The game compresses its
//   world textures; what it leaves as RGBA8 with mips is chiefly the sky
//   (cloud strips, domes, stars) and grey effect masks.
// - A texture at least four times as long as it is wide is capped on its
//   short side, with the long side held to 1024. Capping the long side of a
//   2048x256 cloud strip at 128 left a few texels per cloud.
// A smaller cap from the caller wins.

//! base = 0xb80
//! option = texcap:full off Texture detail: Full
//! option = texcap:512 off Texture detail: 512
//! option = texcap:512c off Texture detail: 512 colour
//! option = texcap:256 off Texture detail: 256
//! option = texcap:256c off Texture detail: 256 colour
//! option = texcap:128 on Texture detail: 128
//! note = texcap:full The game's own sizes, most memory
//! note = texcap:512 Sharper, much more memory
//! note = texcap:512c Colour textures at 512, the rest at 256
//! note = texcap:256 Sharper, more memory
//! note = texcap:256c Colour textures at 256, the rest at 128
//! note = texcap:128 Least memory
//! patch = @texcap:128 main+0x18dde94 0x12b00008 b:{limit_128} texture cap 128 (skip 0 path)
//! patch = @texcap:128 main+0x18ddea8 0x12b00008 b:{limit_128} texture cap 128 (skip path)
//! patch = @texcap:256 main+0x18dde94 0x12b00008 b:{limit_256} texture cap 256 (skip 0 path)
//! patch = @texcap:256 main+0x18ddea8 0x12b00008 b:{limit_256} texture cap 256 (skip path)
//! patch = @texcap:512 main+0x18dde94 0x12b00008 b:{limit_512} texture cap 512 (skip 0 path)
//! patch = @texcap:512 main+0x18ddea8 0x12b00008 b:{limit_512} texture cap 512 (skip path)
//! patch = @texcap:256c main+0x18dde94 0x12b00008 b:{limit_256_colour} texture cap 256 colour (skip 0 path)
//! patch = @texcap:256c main+0x18ddea8 0x12b00008 b:{limit_256_colour} texture cap 256 colour (skip path)
//! patch = @texcap:512c main+0x18dde94 0x12b00008 b:{limit_512_colour} texture cap 512 colour (skip 0 path)
//! patch = @texcap:512c main+0x18ddea8 0x12b00008 b:{limit_512_colour} texture cap 512 colour (skip path)

// What the registers hold.
header      .req x1             // G1T header
extended    .req x4             // extended header, or 0
asked       .req w3             // cap in, and the cap we give back
info        .req w8             // header word: levels, format, log2 sizes
log_width   .req w9
log_height  .req w10
format      .req w11
long_side   .req w11            // log2; reuses format once that is done with
short_side  .req w12
scratch     .req w12
aspect      .req w13            // log2 of long over short
strip_cap   .req w13
limit       .req w14            // log2 of the cap; bit 8: colour one up

    .equ    COLOUR_STEP, 0x100
    .equ    FMT_RGBA8, 0x0a
    .equ    FMT_BC1, 0x60
    .equ    FMT_BC7, 0x66

// An entry for one choice of the row: set its cap and go to the common code.
.macro choose value
    mov     limit, #\value
    b       apply_limit
.endm

    .text
    .global limit_128
    .global limit_256
    .global limit_512
    .global limit_256_colour
    .global limit_512_colour
    .p2align 4
limit_128:
    choose  7
limit_256:
    choose  8
limit_256_colour:
    choose  COLOUR_STEP+7
limit_512_colour:
    choose  COLOUR_STEP+8
limit_512:                          // last one: runs on into the common code
    mov     limit, #9
apply_limit:
    ldr     info, [header]
    cbz     extended, .Lfrom_header
    // Width and height from the extended header, as log2 rounded up.
    ldp     log_width, log_height, [extended, #0xc]
    sub     log_width, log_width, #1
    sub     log_height, log_height, #1
    clz     log_width, log_width
    clz     log_height, log_height
    mov     w11, #32
    sub     log_width, w11, log_width
    sub     log_height, w11, log_height
    b       .Lhave_size
.Lfrom_header:
    ubfx    log_width, info, #16, #4
    ubfx    log_height, info, #20, #4
.Lhave_size:
    ubfx    format, info, #8, #8
    tbz     limit, #8, .Lrgba_floor
    and     limit, limit, #0xff     // a mixed choice:
    mov     scratch, #FMT_BC7
    cmp     format, #FMT_BC1
    ccmp    format, scratch, #4, ne // BC1 or BC7
    cinc    limit, limit, eq        // gets the next size up
.Lrgba_floor:
    cmp     format, #FMT_RGBA8
    b.ne    .Lsides
    mov     scratch, #9             // 512 at the least
    cmp     limit, scratch
    csel    limit, limit, scratch, hs
.Lsides:
    cmp     log_width, log_height
    csel    long_side, log_width, log_height, hi
    csel    short_side, log_height, log_width, hi
    sub     aspect, long_side, short_side
    cmp     aspect, #2
    b.lo    .Lfinish                // narrower than 4:1
    add     strip_cap, limit, aspect    // cap the short side, seen from the long
    mov     scratch, #10
    cmp     strip_cap, scratch
    csel    strip_cap, strip_cap, scratch, ls   // long side 1024 at most
    cmp     strip_cap, limit
    csel    limit, strip_cap, limit, hi
.Lfinish:
    cmp     asked, limit
    csel    asked, asked, limit, lo
    b       main_18ddeb4
