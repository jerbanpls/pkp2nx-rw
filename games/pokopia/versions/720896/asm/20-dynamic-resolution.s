// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// Dynamic resolution, made to fit this console. The game keeps two times: how
// long frames were too slow (more than 98 % of the time a frame has) and how
// long they had room (less than 93 %). When one passes 1.25 seconds, the scene
// goes one size down or up. That is right for a console that hardly ever needs
// it. Here, while the player has dynamic resolution on:
// - a frame has as long as the player's frame limit gives it, not 1/60 s;
// - down after about 0.2 s of slow frames, up after about 0.6 s with room;
// - down by up to four sizes at once (dynamic-steps.inc);
// - one of the two lists for handheld play ends at size 11, too early here.
//   Its three users are given the other list, which goes down to 7, and its
//   length.
// scene_aim: how much of a frame's time the graphics may take, in percent.

//! base = 0x0
//! scene_aim = 90
//! scene_size = main+0x24842c 0xbd400101 0x1e2e1001 dyn frame time: 1.0 ..
//! scene_size = main+0x248430 0x52a84e08 0x52a00008 fpsf .. / the frame limit
//! scene_size = main+0x2478ac 0x1e2e9000 0x1e295000 dyn slow for 0.203 s: down (fmov s0)
//! scene_size = main+0x2478b8 0xbd409c01 0x2d53c001 dyn both times at once (ldp s1, s16)
//! scene_size = main+0x247910 0xbd40a261 0x1e2c9000 dyn room for 0.625 s: up (fmov s0)
//! scene_size = main+0x247914 0x1e202020 0x1e202200 dyn the second time (fcmp s16, s0)
//! scene_size = main+0x247a08 0x1a8b9569 b:{more_sizes} dyn how many sizes down
//! scene_size = main+0x2479e0 0x913a754a 0x913a514a dyn going down: the list to 7
//! scene_size = main+0x2479f0 0x5280012a 0x5280010a dyn going down: its last place
//! scene_size = main+0x247a64 0x913a754a 0x913a514a dyn going up: the list to 7
//! scene_size = main+0x247a74 0x5280012a 0x5280010a dyn going up: its last place
//! scene_size = main+0x247ee0 0x913a7739 0x913a5339 dyn the first size: the list to 7

        .set    SIZE_CHOSEN, main_247a0c
        .include "dynamic-steps.inc"
