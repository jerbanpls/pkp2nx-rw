// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace o2n::gui::icon
{

constexpr size_t kMaxBytes = 0x20000;
constexpr int kSide        = 256;

std::string problem(const std::vector<unsigned char>& data);
int orientation(const std::vector<unsigned char>& jpeg);
std::vector<unsigned char> convert(const std::vector<unsigned char>& picture, std::string& why);
std::string fileFor(const std::string& path, const std::string& dir, const std::string& folder,
                    const std::string& keep, const std::string& ffmpeg, std::string& why);

} // namespace o2n::gui::icon
