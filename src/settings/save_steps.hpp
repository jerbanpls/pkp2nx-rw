// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// What the Saves page, the Extras page and the save editor ask before they touch a save.
#pragma once

#include "games.hpp"
#include "saves.hpp"

#include <functional>
#include <optional>
#include <string>

namespace o2n::ui
{

saves::Place savesOf(const Game& game);

// Goes on when the game does not run; else offers to end it.
void withGameClosed(const saves::Place& place, const std::function<void()>& next);

// The account it is about: the only one with a save, or the chosen one. `likely`: whose it seems to
// be, as the names of the backups have it.
using PlayerChosen = std::function<void(const O2nUiPlayer&, const std::string& name)>;
void withPlayer(const saves::Place& place, const std::string& question, const std::string& likely,
                const PlayerChosen& next);

// Empty, or what to know before this backup goes to the game version on this console.
std::string tooNewFor(const std::string& backup);

// From the save in use to the save editor: the game closed, the player chosen, a backup made.
void editMySave(const Game& game, std::function<void()> closed);

// The save editor (save_tab.cpp) on this backup, or on a new one of this player's save; `closed`
// once it is gone.
void openSaveEditor(const Game& game, const saves::Backup& backup,
                    const std::optional<O2nUiPlayer>& player, std::function<void()> closed);

} // namespace o2n::ui
