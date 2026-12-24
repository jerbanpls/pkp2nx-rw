// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The Smoother saving row, second part (the option is in 50-save-layout-hash.s).
// A save has a small map of the world. To find what most of a spot consists of,
// the game counts 69 kinds of terrain for every cell, one after another. Here a
// kind that a cell has nothing of is passed over (map-summary.inc).

//! base = 0x3a0
//! patch = @fast_layout main+0x116601c 0x14000005 b:{map_summary} counting for the map

        .set    SUMMARY_DONE, main_1165944
        .set    KINDS, 69
        .set    GROUP_FIRST, 59
        .set    GROUP_KINDS, 26
        .include "map-summary.inc"
