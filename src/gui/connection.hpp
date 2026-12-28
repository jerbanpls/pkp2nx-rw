// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

// How the console is reached, and whether that worked the last time.

#include <string>
#include <vector>

namespace o2n::gui
{

// The ways there are here, in the order they are shown: "ftp", "usb", "folder".
const std::vector<std::string>& connectionWays();
std::string connectionWay(); // the one chosen
bool addressFromEnv();       // no address is chosen, but the checkout's .env has one

// What is missing before the console can be reached that way; empty when it can be tried.
std::string connectionMissing(const std::string& way, const std::string& folder);
std::string consoleReason(); // the same for what is chosen
std::string& lastCardFolder(); // the card's folder, kept while another way is chosen

enum class Reach
{
    NotSet,  // something is missing
    Unknown, // not tried since it was chosen
    Good,
    Bad,
};
Reach consoleReach();
bool cardLocked();       // Bad, because the card in this computer takes no files
std::string reachText(); // in a few words, for the top of the window

void watchConnection(); // once, at the start: follows every task that uses the console

} // namespace o2n::gui
