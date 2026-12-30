// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include <filesystem>
#include <string>

// Paths as people type or paste them, and as they are shown.
namespace o2n::gui
{
// Every text of the app is UTF-8, on Windows too; these two go between it and the system's paths.
std::filesystem::path fromUtf8(const std::string& text);
std::string toUtf8(const std::filesystem::path& path);
// The text without blanks and line ends around it.
std::string trimmed(const std::string& text);
// The text with its plain letters small.
std::string lower(std::string text);

// Whether this runs under the Windows Subsystem for Linux.
bool inWsl();
// The user's own folder, bare; empty when the system does not say.
std::string homeFolder();
// The path meant by the text, for this computer unless another is described.
std::string typedPath(const std::string& text, const std::string& home = homeFolder(), bool wsl = inWsl());

// The path with ~ for the home folder, if it lies in there.
std::string underHome(const std::string& path, const std::string& home);
// The text with ~ wherever it names the home folder, whose name is often a person's.
std::string withoutHome(const std::string& text, const std::string& home);
// A folder's path without the slashes at its end, and whether two paths differ in nothing else.
std::string bare(std::string folder);
bool sameFolder(const std::string& a, const std::string& b);
} // namespace o2n::gui
