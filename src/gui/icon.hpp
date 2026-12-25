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

using Bytes = std::vector<unsigned char>;

// Where the icons made for a game are kept.
struct Shelf
{
    std::string folder;
    std::string game;
    std::string inUse; // the one it has now, which stays
};
// The whole way for a picked file, see icon.cpp.
std::string fileFor(const std::string& picked, const Shelf& shelf, const std::string& ffmpeg, std::string& why);
// Any picture's bytes made into such a JPEG; empty with `why` when that fails.
Bytes convert(const Bytes& picture, std::string& why);
// What keeps these bytes from being used as they are, empty when nothing does.
std::string problem(const Bytes& file);
// The turn a JPEG asks for in its Exif data, 1 (upright) without one.
int orientation(const Bytes& jpeg);

} // namespace o2n::gui::icon
