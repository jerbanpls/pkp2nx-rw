// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The Shadow distance row. The scene's settings say where the shadows end and
// where one cascade ends and the next begins. Two setups read them each frame,
// and nine calls get the end as an argument. All of these get 3/4 or 1/2 of it:
// shadows end sooner and those near the player get sharper. The settings stay
// as they are. In play the game used the second setup; the first has not been
// seen at work. What the far cascade costs depends on how much of the world
// lies in it, not on the size of its map.

//! base = 0x140
//! option = shadist:game off Shadow distance: Game's choice
//! option = shadist:3q off Shadow distance: 3/4
//! option = shadist:half on Shadow distance: 1/2
//! note = shadist:game Shadows as far as in the game. No effect while Shadows is Off
//! note = shadist:3q Things far away have no shadow. Speed: little change. Needs Shadows
//! note = shadist:half Only things nearby have a shadow, a sharper one. Speed: little change. Needs Shadows
//! patch = @shadist:3q main+0x2285ea0 0x2d3e07a1 b:{three_quarters_first} first setup
//! patch = @shadist:3q main+0x2285edc 0xbd4dc663 b:{three_quarters_first_last} first setup, last split
//! patch = @shadist:3q main+0x22861f0 0x1e204004 b:{three_quarters_second} second setup
//! patch = @shadist:3q main+0x228623c 0xbd4dc661 b:{three_quarters_second_last} second setup, last split
//! patch = @shadist:3q main+0x22f6468 0x979fcbe6 bl:{three_quarters_near_call} end of the shadows
//! patch = @shadist:3q main+0x22f64e4 0x979fca6f bl:{three_quarters_far_call} end of the shadows
//! patch = @shadist:3q main+0x22f6660 0x979fca10 bl:{three_quarters_far_call} end of the shadows
//! patch = @shadist:3q main+0x22f66d8 0x979fc9f2 bl:{three_quarters_far_call} end of the shadows
//! patch = @shadist:3q main+0x22f6750 0x979fc9d4 bl:{three_quarters_far_call} end of the shadows
//! patch = @shadist:3q main+0x22f6804 0x979fc9a7 bl:{three_quarters_far_call} end of the shadows
//! patch = @shadist:3q main+0x22f687c 0x979fc989 bl:{three_quarters_far_call} end of the shadows
//! patch = @shadist:3q main+0x22f68f4 0x979fc96b bl:{three_quarters_far_call} end of the shadows
//! patch = @shadist:3q main+0x22f696c 0x979fc94d bl:{three_quarters_far_call} end of the shadows
//! patch = @shadist:half main+0x2285ea0 0x2d3e07a1 b:{half_first} first setup
//! patch = @shadist:half main+0x2285edc 0xbd4dc663 b:{half_first_last} first setup, last split
//! patch = @shadist:half main+0x22861f0 0x1e204004 b:{half_second} second setup
//! patch = @shadist:half main+0x228623c 0xbd4dc661 b:{half_second_last} second setup, last split
//! patch = @shadist:half main+0x22f6468 0x979fcbe6 bl:{half_near_call} end of the shadows
//! patch = @shadist:half main+0x22f64e4 0x979fca6f bl:{half_far_call} end of the shadows
//! patch = @shadist:half main+0x22f6660 0x979fca10 bl:{half_far_call} end of the shadows
//! patch = @shadist:half main+0x22f66d8 0x979fc9f2 bl:{half_far_call} end of the shadows
//! patch = @shadist:half main+0x22f6750 0x979fc9d4 bl:{half_far_call} end of the shadows
//! patch = @shadist:half main+0x22f6804 0x979fc9a7 bl:{half_far_call} end of the shadows
//! patch = @shadist:half main+0x22f687c 0x979fc989 bl:{half_far_call} end of the shadows
//! patch = @shadist:half main+0x22f68f4 0x979fc96b bl:{half_far_call} end of the shadows
//! patch = @shadist:half main+0x22f696c 0x979fc94d bl:{half_far_call} end of the shadows

        .set    FIRST_LOADED, main_2285ea4
        .set    FIRST_LAST_LOADED, main_2285ee0
        .set    SECOND_LOADED, main_22861f4
        .set    SECOND_LAST_LOADED, main_2286240
        .set    NEAR_CALL, main_ae9400
        .set    FAR_CALL, main_ae8ea0
        .include "shadow-distance.inc"
