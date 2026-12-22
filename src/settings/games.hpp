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

// One folder under games/ on the SD card.
struct Game {
    // game.ini, where the folder has one that reads.
    std::unique_ptr<O2nGameInfo> info;
    bool hasInfo = false;
    std::string folder;

    std::string dir() const;
    std::string logDir() const;
    std::string settingsPath() const;
    std::string displayName() const;
};

// ---- The games ----

void loadGames();
std::vector<Game>& games();
// The one that runs now, as an index into games().
int runningGame();

// ---- The running application, asked when refreshApp() is called ----

void refreshApp();
const O2nUiApp& runningApp();

// ---- The SD card and the logs ----

std::string root();
std::string logDir();
std::string readText(const std::string& path, size_t limit = 4096);
uint64_t folderBytes(const std::string& dir, int depth = 32);
int deleteLogs();
bool lastRun(std::string& summary, std::string& dir, std::string& game);

// ---- Writing numbers ----

std::string sizeText(uint64_t bytes);
std::string hex16(uint64_t v);
}
