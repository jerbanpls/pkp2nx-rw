// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

// The save backups: files that PKP2NX or JKSV made on the console. Here they are only copied, from
// the console's card to this computer and back; the save itself is backed up and restored there.

#include "tasks.hpp"

#include <string>
#include <vector>

namespace o2n::gui
{

// All of it on the card is one task, "saves": its result has the backups on the card ("card")
// and here ("here"). "saves-here" has only those here, without the card.

std::string savesDir(); // where they are kept here
bool savesOffered();    // the engine can do it (protocol 1.14)

void listSaves();     // on the card and here
void listSavesHere(); // without the card
void fetchSaves(const AfterTask& then = {}, const std::vector<std::string>& cardPaths = {}); // none: all new ones
void sendSave(const std::string& name);

bool backsUpFirst(); // chosen: new backups are copied here before each copy to the console

} // namespace o2n::gui
