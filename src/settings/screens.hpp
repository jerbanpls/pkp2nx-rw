// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The settings app's pages: the activity around them, and what each file builds for it.
#pragma once

#include "kit.hpp"

#include <borealis.hpp>
#include <functional>
#include <string>

namespace o2n::ui
{
struct Game;
class Tile;

// ---- The screen (console_tab.cpp) ----

enum class Place
{
    Home,
    Picture,    // steady, sharp or custom
    AllPicture, // every picture setting
    Extras,
    Saves,
    Help,
    Repair, // of one game
    App,
};

// The one activity: a header, one page at a time, and what the buttons do.
brls::Activity* mainActivity();
// After something was removed: the games are read again, and the first page is shown, with the
// game of this number (or the last one).
void reloadTabs(int number);
// What was chosen under App colors.
Look savedLook();

// ---- The first page and the picture choice (home.cpp) ----

using Opener = std::function<void(Place)>;
// `from`: the page one comes back from, or Home.
brls::View* makeHome(const Game& game, const Opener& open, Place from);
brls::View* makePictureChoice(const Game& game, const Opener& open);

// ---- Installing the title that the PC app copied (install_page.cpp) ----

// The next step, for the first page. Null when no title waits.
Tile* installTile(const Game& game, const Opener& open);
// How it stands with the title, for Something wrong? Null when none was copied.
brls::View* titleCard(const Game& game, const Opener& open);

// ---- A game's settings (game_tab.cpp) ----

enum class GamePart
{
    Picture,
    Extras,
    Repair, // for bug reports; reset, details, remove
};
// `number` is the game's place in the list, for reloadTabs.
brls::View* makeGamePage(const Game& game, GamePart part, int number);
// Its last card: Remove files and Uninstall game (remove_page.cpp).
brls::View* removeCard(const Game& game, int tab);

// ---- The save editor (save_tab.cpp) ----

// The PokoHexNX page of a game that has one.
brls::View* makeSaveEditorTab(const std::string& gameDir);
// Looks into a JKSV backup without changing it.
brls::View* saveReaderCard(const std::string& gameDir);
// The editor's page for the game in gameDir.
void openSaveEditor(const std::string& gameDir);
} // namespace o2n::ui
