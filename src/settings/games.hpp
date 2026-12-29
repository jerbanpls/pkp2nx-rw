// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

extern "C" {
#include "o2n/config.h"
#include "platform.h"
}

namespace o2n::ui {

// One folder under games/ on the SD card. A copy stays good when the list is read again.
struct Game {
    // Reads the game.ini of the folder with this name.
    explicit Game(const std::string& name);

    std::string folder;
    std::string dir; // the whole path of the folder
    // What game.ini says. Null when there is none, or a bad one: the game stays in the list by
    // its folder's name. Shared, as it is large.
    std::shared_ptr<const O2nGameInfo> info;

    std::string logDir() const;
    std::string settingsPath() const;
    std::string displayName() const;
};

// ---- The games ----

// The list as of the last loadGames, which also makes the folders it looks in.
const std::vector<Game>& games();
void loadGames();

// ---- The running application ----

// The console is only asked by refreshApp; the other two go by its last answer.
void refreshApp();
const O2nUiApp& runningApp();
// The game that runs, or null: none, an app, or not known.
const Game* runningGame();

// How a game's last-summary.txt begins after it was closed on the HOME Menu (src/runtime/boot.c).
inline constexpr char NO_LAST_WORD[] = "Game entered but the runtime did not write a final report";

// ---- The SD card and the logs ----

// A path in the PKP2NX folder.
std::string onCard(const std::string& below);
std::string logDir();
// The start of a file, without blanks and line ends at its end. Empty when there is no file.
std::string readText(const std::string& path, size_t most = 4096);
// One line with the time in `name`.log of the shared logs. The file starts over past 256 KiB.
void logLine(const std::string& name, const std::string& line);
uint64_t folderBytes(const std::string& dir, int depth = 32);
// How many logs could not be deleted.
int deleteLogs();
// What the runtime wrote at the end of the latest run, and the folder of its logs. False, with both as
// they were, when nothing has run.
bool lastRun(std::string& summary, std::string& dir);

// ---- Writing numbers ----

std::string sizeText(uint64_t bytes);
// 16 digits, as title IDs are written.
std::string hex16(uint64_t number);
}
