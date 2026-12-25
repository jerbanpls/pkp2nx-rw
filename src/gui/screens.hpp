// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include <borealis.hpp>
#include <functional>
#include <string>
#include <vector>

namespace o2n::gui
{

// ---- The window and its pages, ----

enum class Screen
{
    Home,     // what to do next
    Games,    // every step of a dump
    Setup,    // this computer's tools
    Console,  // the connection
    Saves,
    Help,     // "Something wrong?"
    Activity, // what the app ran
    Settings,
};

brls::Activity* mainActivity();
void goTo(Screen screen);
void goBack();   // to the page before this one, the first page in the end
void showLook(); // the colors chosen in the settings, at once

brls::View* makeHomeTab();
brls::View* makeGamesTab();
brls::View* makeSetupTab();
brls::View* makeConsoleTab();
brls::View* makeSavesTab();
brls::View* makeHelpTab();
brls::View* makeLogTab();
brls::View* makeSettingsTab();

// ---- The Games page, told from outside ----

void gamesChanged(); // which ones are listed
void showGame(const std::string& folder); // the one it opens with
bool gamesBack(); // from a game to the list, when that has more than one; false: it stayed

// ---- Choosing the checkout ----

bool usingBundled(); // the version that comes with the app is the one in use
void useBundled(); // sets that version up, and changes to it when it is ready
// Why it cannot be used, or nothing. Even then the user may have to be asked first; `then` comes
// when it is in use, and at once if it was already.
std::string useRepo(const std::string& path, std::function<void()> then = {});
// Whether what was downloaded may run on this computer. `then` comes after a yes.
void askTrust(const std::string& path, std::function<void()> then);

// ---- Wording ----

std::string joinAnd(const std::vector<std::string>& items); // "One, two and three"

} // namespace o2n::gui
