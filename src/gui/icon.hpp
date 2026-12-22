// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include <cstddef>
#include <string>
#include <vector>

// A game's home screen icon: any picture made into what the console takes.
namespace o2n::gui::icon
{

// What the console takes: a square JPEG of this side, no larger than this.
constexpr int kSide        = 256;
constexpr size_t kMaxBytes = 0x20000;

// The whole way for a picked file, see icon.cpp.
std::string fileFor(const std::string& path, const std::string& dir, const std::string& folder,
                    const std::string& keep, const std::string& ffmpeg, std::string& why);
// Any picture's bytes made into such a JPEG; empty with `why` when that fails.
std::vector<unsigned char> convert(const std::vector<unsigned char>& picture, std::string& why);
// What keeps these bytes from being used as they are, empty when nothing does.
std::string problem(const std::vector<unsigned char>& data);
// The turn a JPEG asks for in its Exif data.
int orientation(const std::vector<unsigned char>& jpeg);

} // namespace o2n::gui::icon
