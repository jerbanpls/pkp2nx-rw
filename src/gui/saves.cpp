// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "saves.hpp"

#include "engine.hpp"

#include <algorithm>

using namespace o2n;
using namespace o2n::gui;

std::vector<Backup> gui::backups()
{
    const Task &both = task("saves"), &here = task("saves-here");
    std::vector<Backup> all;
    // What is here is told by the newest list alone: the card's rows may be from before a delete.
    std::vector<std::string> keptAs;
    for (const json::Value& row : both.result["card"].list())
    {
        all.push_back({row["name"].str(), row["bytes"].num(), row["time"].num(), row["path"].str(),
                       row["place"].str() == "jksv", ""});
        const std::string& local = row["local"].str();
        keptAs.push_back(local.empty() ? all.back().name : local);
    }
    const bool newer = here.answered > both.answered;
    for (const json::Value& row : (newer ? here : both).result["here"].list())
    {
        const std::string name = row["name"].str();
        const double bytes     = row["bytes"].num();
        bool onCard            = false;
        // The card can have the same one in both of its folders.
        for (size_t i = 0; i < keptAs.size(); ++i)
        {
            if (keptAs[i] != name || all[i].bytes != bytes)
                continue;
            all[i].hereAs = name;
            onCard        = true;
        }
        if (!onCard)
            all.push_back({name, bytes, row["time"].num(), "", false, name});
    }
    std::stable_sort(all.begin(), all.end(), [](const Backup& a, const Backup& b) { return a.time > b.time; });
    return all;
}

bool gui::cardRead() { return task("saves").result.has("card"); }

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
