// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include <string>

namespace o2n::gui
{
std::string typedPath(const std::string& text, const std::string& home, bool wsl);
std::string typedPath(const std::string& text);
bool inWsl();
} // namespace o2n::gui
