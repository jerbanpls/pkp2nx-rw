// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include <string>

namespace o2n::ui
{

// The game's mods.ini (mods/pokopia/pkp_settings.cpp), whose on/off lines this app reads, and one of
// which it sets. The game writes the whole file while it runs, so set a line only when it is closed.

// As the mod's settings::file_bool: on, true or 1; the last line wins; `fallback` without a line.
bool modSwitch(const std::string& dir, const std::string& name, bool fallback = false);
// Replaces the line, or adds it; every other line stays. False when the file could not be written.
bool setModSwitch(const std::string& dir, const std::string& name, bool on);

} // namespace o2n::ui
