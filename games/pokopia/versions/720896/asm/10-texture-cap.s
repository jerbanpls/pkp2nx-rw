// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The Texture detail row. The game loads most textures at their full size, too
// much for this console's memory. Its loader can leave out the largest levels
// of a texture, and takes a limit for that from whoever calls it; but it is told
// "no limit" for nearly all. Each choice of the row puts its own limit there:
// - 128 (default), 256, 512: for the longest side.
// - 256 colour, 512 colour: that for colour textures (BC1 and BC7), and half as
//   much for the others.
// - Full: the game's own code.
// Skies and masks (RGBA8 textures) keep 512. A long strip, four times as long as
// wide or more, has its short side limited, and 1024 for the long one: clouds
// are drawn on such strips, and at 128 there was little left of them.
// Memory for one world, 128 measured, the rest worked out from it: 100 MiB at
// 128, 215 at 256 colour, 300 at 256, 635 at 512 colour, 900 at 512, 2900 at
// Full. About 420 MiB are free, so the large ones can run out of memory.

//! base = 0x6a0
//! option = texcap:full off Texture detail: Full
//! option = texcap:512 off Texture detail: 512
//! option = texcap:512c off Texture detail: 512 colour
//! option = texcap:256 off Texture detail: 256
//! option = texcap:256c off Texture detail: 256 colour
//! option = texcap:128 on Texture detail: 128
//! note = texcap:full Nothing is left out. The memory can run out
//! note = texcap:512 Fine detail everywhere. The memory can run out
//! note = texcap:512c Fine colours; the surfaces' other textures have half of that
//! note = texcap:256 Finer than 128, for three times its memory
//! note = texcap:256c The colours of 256 with everything else as in 128
//! note = texcap:128 The softest, and the most memory stays free
//! patch = @texcap:128 main+0x18dde94 0x12b00008 b:{limit_128} a texture as it is stored
//! patch = @texcap:128 main+0x18ddea8 0x12b00008 b:{limit_128} after the caller left out levels
//! patch = @texcap:256 main+0x18dde94 0x12b00008 b:{limit_256} a texture as it is stored
//! patch = @texcap:256 main+0x18ddea8 0x12b00008 b:{limit_256} after the caller left out levels
//! patch = @texcap:512 main+0x18dde94 0x12b00008 b:{limit_512} a texture as it is stored
//! patch = @texcap:512 main+0x18ddea8 0x12b00008 b:{limit_512} after the caller left out levels
//! patch = @texcap:256c main+0x18dde94 0x12b00008 b:{limit_256_colour} a texture as it is stored
//! patch = @texcap:256c main+0x18ddea8 0x12b00008 b:{limit_256_colour} after the caller left out levels
//! patch = @texcap:512c main+0x18dde94 0x12b00008 b:{limit_512_colour} a texture as it is stored
//! patch = @texcap:512c main+0x18ddea8 0x12b00008 b:{limit_512_colour} after the caller left out levels

        .set    TEXTURE_CUT, main_18ddeb4
        .include "texture-cap.inc"
