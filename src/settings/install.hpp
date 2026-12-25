// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// Installs the title that the player's own PC app packed and copied to install/ on the card. It
// takes no other file: the receipt beside it (O2nReceipt) must fit to the byte, and the title must
// be the game's own. install_page.cpp draws it.
#pragma once

#include <atomic>
#include <cstdint>
#include <string>

namespace o2n::install
{

// The title of one game.
struct Wanted
{
    std::string root;  // the PKP2NX folder
    std::string name;  // its files in install/, without the endings
    std::string shown; // the game's name for the player
    uint64_t id = 0;
    std::string runtime; // where the console's own updater puts a runtime, which goes before the title's
};

enum class Offer
{
    Nothing,   // no title was copied
    NoReceipt, // one is there, copied by an older PC app or not to its end
    Refused,
    Ready,     // it differs from what is installed, or an install was cut off
    Same,      // it is installed
};

struct Look
{
    Offer offer = Offer::Nothing;
    std::string why;     // NoReceipt and Refused: a sentence for the player
    std::string version; // of PKP2NX in the title; may be empty
};

// Quick, for drawing a page: reads the receipt and the title's table of contents, no more.
Look look(const Wanted& wanted);

enum class Stage
{
    Checking,
    Copying,
    Comparing,
    Finishing, // from here on it cannot be cancelled
};

// Shared with the thread that installs.
struct Progress
{
    std::atomic<uint64_t> done{0}, total{0}; // bytes
    std::atomic<Stage> stage{Stage::Checking};
    std::atomic_bool cancel{false};
};

enum class Ending
{
    Installed,
    Same,
    Cancelled,
    Failed,
};

struct Outcome
{
    Ending ending;
    std::string title, text; // for the player
};

// Does all of it, on the thread that calls. The title that was there starts until the new one is
// complete and takes its place in one step; a run that was cut off is finished by the next one.
Outcome run(const Wanted& wanted, Progress& progress);

} // namespace o2n::install
