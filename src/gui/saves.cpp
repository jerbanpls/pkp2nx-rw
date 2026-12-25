// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "saves.hpp"

#include "engine.hpp"

using namespace o2n;
using namespace o2n::gui;

std::string gui::savesDir() { return dataDir() + "/saves"; }

bool gui::savesOffered() { return protocolMinor() >= 14; }

bool gui::savesManaged() { return protocolMinor() >= 15; }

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

void gui::deleteSaveHere(const std::string& name)
{
    startTask("saves-here", {"save-delete-here", savesDir(), name});
}

void gui::deleteSaveOnCard(const std::string& cardPath, const std::string& nameHere)
{
    std::vector<std::string> args{"save-delete", savesDir(), cardPath};
    if (!nameHere.empty())
        args.push_back(nameHere);
    startTask("saves", args);
}

void gui::askForSave(bool wanted)
{
    std::vector<std::string> args{"save-ask", savesDir()};
    if (!wanted)
        args.push_back("no");
    startTask("saves", args);
}

bool gui::backsUpFirst() { return settings().savesFirst == "on" && savesOffered(); }
