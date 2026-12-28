// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// Link Play over the home network needs ldn_mitm, a program by spacemeowx2 that the console starts by
// itself. The app carries the author's own build (third_party/ldn_mitm) and installs it, or a file of the
// player's own, but only when the player asks.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace o2n::ui
{
enum class LinkPlay
{
    Off,        // not on the SD card
    NotStarted, // on the SD card, but it does not start with the console
    Ours,       // this app installed it
    Another,    // it came some other way
};

LinkPlay linkPlayState();

// Only an Atmosphere version that this ldn_mitm was tested with: with another one the console may not start.
bool linkPlayFits(uint32_t atmosphere);

// Whether this is the file that PKP2NX was tested with.
bool linkPlayTested(const std::string& program);

// The files that the player put into the folder for own versions, by name. Reading gives nothing if it is no such file.
std::string linkPlayFolder();
std::vector<std::string> linkPlayFiles();
std::string readLinkPlayFile(const std::string& path);

// Both return what went wrong, or nothing. The change counts from the next restart of the console.
// `kept` names the folder that another version was moved to; it stays empty when there was none.
std::string installLinkPlay(const std::string& program, std::string& kept);
std::string removeLinkPlay();
} // namespace o2n::ui
