// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The settings app's pages: the activity around them, and what other files build for its tabs.
#pragma once

#include <borealis.hpp>
#include <string>

namespace o2n::ui
{
struct Game;

// ---- The screen (console_tab.cpp) ----

// The one activity: header, tabs at the left, footer.
brls::Activity* mainActivity();
// After something was removed: the games are read again and the tabs made anew,
// with the focus on tab `focus` (or on the last game's).
void reloadTabs(int focus);

// ---- A game's tab ----

// Everything about one game. `tab` is where it stands, for reloadTabs.
brls::View* makeGameTab(const Game& game, int tab);
// Its last card: Remove files and Uninstall game (remove_page.cpp).
brls::View* removeCard(const Game& game, int tab);

// ---- The save editor (save_tab.cpp) ----

// The PokoHexNX tab of a game that has one.
brls::View* makeSaveEditorTab(const std::string& gameDir);
// Looks into a JKSV backup without changing it.
brls::View* saveReaderCard(const std::string& gameDir);
// The editor's page for the game in gameDir.
void openSaveEditor(const std::string& gameDir);
} // namespace o2n::ui
