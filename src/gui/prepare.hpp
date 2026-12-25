// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

// Everything a dump needs before it can be copied, one step after the other from one click: the
// title, the shader pack and the movie pack.

#include "tasks.hpp"

#include <string>

namespace o2n::gui
{

void prepare(const std::string& folder); // goes on with the first step that is not done
bool preparing(const std::string& folder);
void stopPreparing(const std::string& folder);

// The task of a game's step, as its key: the one that runs, else the one that ended last.
std::string stepTask(const std::string& folder, const std::string& step);

} // namespace o2n::gui
