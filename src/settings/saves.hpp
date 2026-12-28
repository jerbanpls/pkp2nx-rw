// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// Backing up a game's save to the card and putting a backup back, apart from how it is shown. The
// backups are zips in the saves folder of PKP2NX, laid out and named so that the PC app
// (tools/engine/engine_saves.py), JKSV and the save editor can use them too. Nothing here writes
// over a backup, and only erase() deletes one.
#pragma once

#include "platform.h"

#include <cstdint>
#include <ctime>
#include <functional>
#include <string>
#include <vector>

namespace o2n::saves
{

// Where the backups are, and whose save it is about.
struct Place
{
    std::string root;   // the PKP2NX folder
    uint64_t title = 0; // no other title's save is ever opened
    // What happened, for the log: results and numbers, no names.
    std::function<void(const std::string&)> log;

    std::string folder() const { return root + "/saves"; }
};

enum class Kind
{
    Yours,
    BeforeRestore,
    Edited, // the save editor's
    Jksv,
};

struct Backup
{
    std::string path, name; // the name is the file's
    std::string player;     // empty when the name does not say it
    Kind kind        = Kind::Yours;
    std::time_t when = 0;
};

// Ours and JKSV's of this game, the newest first.
std::vector<Backup> list(const Place& place);
// When the backup with this file name was made, as the name says it; else `otherwise`.
std::time_t madeAt(const std::string& name, std::time_t otherwise);
// "Today, 3:10 AM", "Yesterday, 8:03 PM", "December 23, 7:05 AM"
std::string inWords(std::time_t when, std::time_t now);

// How something ended, to be shown as it is.
struct Answer
{
    bool done = false;
    std::string title, text;
    std::string path{}; // of the backup that was made
};

// The number of the save version in this backup, which grows with the game's; 0 when it is no whole
// backup of the game.
uint32_t versionOf(const std::string& backup);

// The accounts that have a save of the game.
// `listed` is false when the console could not say.
std::vector<O2nUiPlayer> players(const Place& place, bool* listed = nullptr);
bool gameRuns(const Place& place);

// A player as the names of their backups have it.
std::string nameInFiles(const O2nUiPlayer& player);

// These two take a while and call `tell` with what they do now.
using Tell = std::function<void(const std::string&)>;
Answer backUp(const Place& place, const O2nUiPlayer& player, const Tell& tell);
Answer restore(const Place& place, const std::string& backup, const O2nUiPlayer& player,
               const Tell& tell);

// Deletes this one backup, unless a restore that was cut off still needs it.
Answer erase(const Place& place, const std::string& backup);

// The PC app cannot read the save: it leaves a request for a backup on the card.
bool asked(const Place& place);
void forgetAsked(const Place& place);

// A restore that did not get to its end, because the app was closed or the power went.
struct CutOff
{
    enum class Is
    {
        None,
        Over, // nothing left to do: only `text` to show
        Open, // to be finished or dropped
    } is = Is::None;
    std::string text;
    std::string backup; // its path
    O2nUiPlayer player{};
    bool repair = false; // the save itself is not right until this is finished
};
CutOff lookForCutOff(const Place& place);
Answer finish(const Place& place, const CutOff& cut, const Tell& tell);
// Leaves the save as it is and forgets the restore.
Answer drop(const Place& place, const CutOff& cut);

} // namespace o2n::saves
