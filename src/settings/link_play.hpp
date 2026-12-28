// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// Link Play over the home network needs ldn_mitm, a program by spacemeowx2 that the console starts by
// itself. The app downloads the author's own build, or takes a file that the player chose, and puts it on
// the SD card, but only when the player asks.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace o2n::ui
{
enum class LinkPlay
{
    Off,     // not on the SD card, or it does not start with the console
    Ours,    // this app installed it
    Another, // it came some other way
};

LinkPlay linkPlayState();

// Only an Atmosphere version that this ldn_mitm was tested with: with another one the console may not start.
bool linkPlayFits(uint32_t atmosphere);

// Whether this is the file that PKP2NX was tested with.
bool linkPlayTested(const std::string& program);

// The files that the player put into the folder for own versions, by name.
std::string linkPlayFolder();
std::vector<std::string> linkPlayFiles();
std::string readLinkPlayFile(const std::string& name);

// Both return what went wrong, or nothing. The change counts from the next restart of the console.
// `kept` names the folder that another version was moved to; it stays empty when there was none.
std::string installLinkPlay(const std::string& program, std::string& kept);
std::string removeLinkPlay();
} // namespace o2n::ui
