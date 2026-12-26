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
//! option = shadist:game off Shadow Distance: Game's Choice
//! option = shadist:3q off Shadow Distance: 3/4
//! option = shadist:half on Shadow Distance: 1/2
//! note = shadist:game Shadows as far as in the game. No effect while Shadows is Off
//! note = shadist:3q Things far away have no shadow. Speed: little change. Needs Shadows
//! note = shadist:half Only things nearby have a shadow, a sharper one. Speed: little change. Needs Shadows
//! patch = @shadist:3q main+0x213fc00 0x2d3e07a1 b:{three_quarters_first} first setup
//! patch = @shadist:3q main+0x213fc3c 0xbd4dc663 b:{three_quarters_first_last} first setup, last split
//! patch = @shadist:3q main+0x213ff50 0x1e204004 b:{three_quarters_second} second setup
//! patch = @shadist:3q main+0x213ff9c 0xbd4dc661 b:{three_quarters_second_last} second setup, last split
//! patch = @shadist:3q main+0x21b02e8 0x97a164be bl:{three_quarters_near_call} end of the shadows
//! patch = @shadist:3q main+0x21b0364 0x97a16347 bl:{three_quarters_far_call} end of the shadows
//! patch = @shadist:3q main+0x21b04e0 0x97a162e8 bl:{three_quarters_far_call} end of the shadows
//! patch = @shadist:3q main+0x21b0558 0x97a162ca bl:{three_quarters_far_call} end of the shadows
//! patch = @shadist:3q main+0x21b05d0 0x97a162ac bl:{three_quarters_far_call} end of the shadows
//! patch = @shadist:3q main+0x21b0684 0x97a1627f bl:{three_quarters_far_call} end of the shadows
//! patch = @shadist:3q main+0x21b06fc 0x97a16261 bl:{three_quarters_far_call} end of the shadows
//! patch = @shadist:3q main+0x21b0774 0x97a16243 bl:{three_quarters_far_call} end of the shadows
//! patch = @shadist:3q main+0x21b07ec 0x97a16225 bl:{three_quarters_far_call} end of the shadows
//! patch = @shadist:half main+0x213fc00 0x2d3e07a1 b:{half_first} first setup
//! patch = @shadist:half main+0x213fc3c 0xbd4dc663 b:{half_first_last} first setup, last split
//! patch = @shadist:half main+0x213ff50 0x1e204004 b:{half_second} second setup
//! patch = @shadist:half main+0x213ff9c 0xbd4dc661 b:{half_second_last} second setup, last split
//! patch = @shadist:half main+0x21b02e8 0x97a164be bl:{half_near_call} end of the shadows
//! patch = @shadist:half main+0x21b0364 0x97a16347 bl:{half_far_call} end of the shadows
//! patch = @shadist:half main+0x21b04e0 0x97a162e8 bl:{half_far_call} end of the shadows
//! patch = @shadist:half main+0x21b0558 0x97a162ca bl:{half_far_call} end of the shadows
//! patch = @shadist:half main+0x21b05d0 0x97a162ac bl:{half_far_call} end of the shadows
//! patch = @shadist:half main+0x21b0684 0x97a1627f bl:{half_far_call} end of the shadows
//! patch = @shadist:half main+0x21b06fc 0x97a16261 bl:{half_far_call} end of the shadows
//! patch = @shadist:half main+0x21b0774 0x97a16243 bl:{half_far_call} end of the shadows
//! patch = @shadist:half main+0x21b07ec 0x97a16225 bl:{half_far_call} end of the shadows

        .set    FIRST_LOADED, main_213fc04
        .set    FIRST_LAST_LOADED, main_213fc40
        .set    SECOND_LOADED, main_213ff54
        .set    SECOND_LAST_LOADED, main_213ffa0
        .set    NEAR_CALL, main_a095e0
        .set    FAR_CALL, main_a09080
        .include "shadow-distance.inc"
