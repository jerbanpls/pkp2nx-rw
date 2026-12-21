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
struct Game {
    std::string folder;
    std::unique_ptr<O2nGameInfo> info;
    bool hasInfo = false;
    std::string displayName() const;
    std::string dir() const;
    std::string settingsPath() const;
    std::string logDir() const;
};

std::string root();
std::string logDir();
bool lastRun(std::string& summary, std::string& dir, std::string& game);
uint64_t folderBytes(const std::string& dir, int depth = 32);
std::string sizeText(uint64_t bytes);
int deleteLogs();
void loadGames();
std::vector<Game>& games();
const O2nUiApp& runningApp();
void refreshApp();
int runningGame();
std::string readText(const std::string& path, size_t limit = 4096);
std::string hex16(uint64_t v);
}
