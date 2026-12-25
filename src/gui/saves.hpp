// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

// The save backups: files that PKP2NX or JKSV made on the console. Here they are copied, from the
// console's card to this computer and back, and deleted. The save itself is backed up and restored
// there: only a request for a backup can be left on the card.

#include "tasks.hpp"

#include <string>
#include <vector>

namespace o2n::gui
{

// All of it on the card is one task, "saves": its result has the backups on the card ("card")
// and here ("here"), and whether a backup is asked for ("asked"). "saves-here" has only those
// here, without the card.

// One backup, wherever it is.
struct Backup
{
    std::string name;
    double bytes = 0, time = 0;
    std::string cardPath; // empty: not on the card, as far as is known
    bool jksv = false;    // there it is in JKSV's folder
    std::string hereAs;   // its name here, which has a number when its own was taken; empty: not here

    bool here() const { return !hereAs.empty(); }
};

// From the newest lists there are, the last one made first.
std::vector<Backup> backups();
bool cardRead(); // the card's list was read

std::string savesDir(); // where they are kept here
bool savesOffered();    // the engine can do it (protocol 1.14)
bool savesManaged();    // it can delete backups and ask for one, too (1.15)

void listSaves();     // on the card and here
void listSavesHere(); // without the card
void fetchSaves(const AfterTask& then = {}, const std::vector<std::string>& cardPaths = {}); // none: all new ones
void sendSave(const std::string& name);
void deleteSaveHere(const std::string& name);
void deleteSaveOnCard(const std::string& cardPath, const std::string& nameHere = ""); // and the copy here
void askForSave(bool wanted); // the app on the console makes a backup when it is opened next

bool backsUpFirst(); // chosen: new backups are copied here before each copy to the console

} // namespace o2n::gui
