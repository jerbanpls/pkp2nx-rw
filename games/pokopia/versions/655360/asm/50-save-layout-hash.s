// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The Smoother saving row, first part. A save is written field by field, and the
// game finds each field by a hash of its full name. Making those hashes took
// nearly all of the 0.3 to 1.8 seconds that the picture stood still. This does
// it in blocks of 16 characters (save-hash.inc), with the same result.
// The second part is 60-map-summary.s; the option is for both.

//! base = 0x210
//! option = fast_layout on Shorter pause when saving
//! note = fast_layout The game stands still for less time while it saves. The save itself is the same
//! patch = @fast_layout main+0x5a726c 0x91047fe0 b:{save_hash} the hash of a field

        .set    HASH_DONE, main_5a7340
        .include "save-hash.inc"
