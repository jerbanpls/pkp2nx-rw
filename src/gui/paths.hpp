// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include <string>

// Paths as people type or paste them, and as they are shown.
namespace o2n::gui
{
// Whether this runs under the Windows Subsystem for Linux.
bool inWsl();
// The path meant by the text, for this computer, or for one named by home and wsl.
std::string typedPath(const std::string& text);
std::string typedPath(const std::string& text, const std::string& home, bool wsl);

// The user's own folder, bare; empty when the system does not say.
std::string homeFolder();
// The path with ~ for the home folder, if it lies in there.
std::string underHome(const std::string& path, const std::string& home);
// A folder's path without the slashes at its end, and whether two paths differ in nothing else.
std::string bare(std::string folder);
bool sameFolder(const std::string& a, const std::string& b);
} // namespace o2n::gui
