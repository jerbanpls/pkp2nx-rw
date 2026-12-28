// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// Link Play over the home network needs ldn_mitm, a program by spacemeowx2 that the console starts by
// itself. The app brings the author's own build (third_party/ldn_mitm) and puts it on the SD card, but
// only when the player asks.
#pragma once

#include <cstdint>
#include <string>

namespace o2n::ui
{
enum class LinkPlay
{
    Off,     // not on the SD card, or it does not start with the console
    Ours,    // the version that the app brings
    Another, // some other version
};

LinkPlay linkPlayState();

// Only an Atmosphere version that this ldn_mitm was tested with: with another one the console may not start.
bool linkPlayFits(uint32_t atmosphere);

// Both return what went wrong, or nothing. The change counts from the next restart of the console.
// `kept` names the folder that another version was moved to; it stays empty when there was none.
std::string installLinkPlay(const std::string& from, std::string& kept);
std::string removeLinkPlay();
} // namespace o2n::ui
