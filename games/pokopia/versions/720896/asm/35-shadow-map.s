// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The Shadow map row. A light has a number from 1 to 18 for the size of its
// shadow map; the lights of the scenes looked at have 2048x2048. The game takes
// the size from two tables at three places, and each of them makes it smaller
// here, always by the same factor. Less to clear and to fill each frame; the
// number of objects drawn into the map stays the same.
// Off: the smallest map, and the game is told that nothing throws a shadow, so
// the map is cleared and stays empty. (Not checked for a light whose shadow has
// two parts.) Switching off only one part made shadows appear suddenly.

//! base = 0xd0
//! option = shadow:full off Shadows: High (the Game's)
//! option = shadow:half off Shadows: Medium
//! option = shadow:small off Shadows: Low
//! option = shadow:off on Shadows: Off
//! note = shadow:full Sharp shadows. Speed: costs about 2 fps in busy places
//! note = shadow:half Softer shadows. Speed: costs about 2 fps in busy places
//! note = shadow:small Rough shadows. Speed: costs about 2 fps in busy places, like High
//! note = shadow:off People and things cast no shadow, only the clouds do. Speed: the fastest choice
//! patch = @shadow:half main+0x26b9308 0xf100037f b:{made_half} the map is made
//! patch = @shadow:half main+0x22780cc 0xb86ad929 b:{chosen_half} a light's shadow is chosen
//! patch = @shadow:half main+0x226f868 0xb9400123 b:{setup_half} the shadow is set up
//! patch = @shadow:small main+0x26b9308 0xf100037f b:{made_small} the map is made
//! patch = @shadow:small main+0x22780cc 0xb86ad929 b:{chosen_small} a light's shadow is chosen
//! patch = @shadow:small main+0x226f868 0xb9400123 b:{setup_small} the shadow is set up
//! patch = @shadow:off main+0x26b9308 0xf100037f b:{made_small} the map is made
//! patch = @shadow:off main+0x22780cc 0xb86ad929 b:{chosen_small} a light's shadow is chosen
//! patch = @shadow:off main+0x226f868 0xb9400123 b:{setup_small} the shadow is set up
//! patch = @shadow:off main+0x19f2efc 0xb9023008 0xb902301f nothing throws a shadow (str wzr)

        .set    MAP_MADE, main_26b930c
        .set    SIZE_CHOSEN, main_22780d0
        .set    SETUP_SIZED, main_226f708
        .include "shadow-map.inc"
