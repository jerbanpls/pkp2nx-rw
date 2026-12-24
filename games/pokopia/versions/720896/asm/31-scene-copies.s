// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The scene's size (30-render-size.ini) in two places that need more than
// another number: pictures that are not for the screen, such as the one for a
// save, and the copy with tone mapping, which smeared the title screen.

//! base = 0x50
//! scene_size = main+0xe4f9c8 0xb9417756 b:{off_screen} fixed a picture that is not for the screen
//! scene_size = main+0x2736380 0x1e241821 b:{tone_copy} fixed the copy with tone mapping
//! scene_size = {scene} 0x0 0x0 docked.w the scene for both: width
//! scene_size = {scene_high} 0x0 0x0 docked.h and height

        .set    OFF_SCREEN_SIZED, main_e4f9d0
        .set    TONE_COPY_SCALED, main_2736398
        .include "scene-copies.inc"
        .set    scene_high, scene + 4
