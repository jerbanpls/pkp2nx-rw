// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "saves.hpp"

#include "engine.hpp"

using namespace o2n;
using namespace o2n::gui;

std::string gui::savesDir() { return dataDir() + "/saves"; }

bool gui::savesOffered() { return protocolMinor() >= 14; }

void gui::listSaves() { startTask("saves", {"saves", savesDir()}); }

void gui::listSavesHere() { startTask("saves-here", {"saves-here", savesDir()}); }

void gui::fetchSaves(const AfterTask& then, const std::vector<std::string>& cardPaths)
{
    std::vector<std::string> args{"save-get", savesDir()};
    args.insert(args.end(), cardPaths.begin(), cardPaths.end());
    startTask("saves", args, then);
}

void gui::sendSave(const std::string& name)
{
    startTask("saves", {"save-put", savesDir(), savesDir() + "/" + name});
}

bool gui::backsUpFirst() { return settings().savesFirst == "on" && savesOffered(); }
