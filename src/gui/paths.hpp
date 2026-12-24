// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include <string>

// Paths as people type or paste them.
namespace o2n::gui
{
// Whether this runs under the Windows Subsystem for Linux.
bool inWsl();
// The path meant by the text, for this computer, or for one named by home and wsl.
std::string typedPath(const std::string& text);
std::string typedPath(const std::string& text, const std::string& home, bool wsl);
// The text with ~ wherever it names the home folder, whose name is often a person's.
std::string withoutHome(const std::string& text, const std::string& home);
} // namespace o2n::gui
