// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include <string>

extern "C" {
#include "o2n/config.h"
}

namespace o2n::ui
{

// What the next start does with the language pack in `dir`: how many files of the game it replaces,
// or why it is not used. `romfs` is the RomFS folder as o2n_dump_discover names it, which stands
// for a packed one, too. The runtime's own reading decides (src/runtime/romfs_list.c).
std::string langpackLine(const O2nGameInfo* info, const std::string& dir, const std::string& romfs);

} // namespace o2n::ui
