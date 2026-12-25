// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include <borealis.hpp>
#include <functional>
#include <string>
#include <vector>

namespace o2n::gui
{

// ---- The window and its pages, in the sidebar's order ----

enum class Screen
{
    Games,
    Setup,
    Console,
    Activity,
    Settings,
};

brls::Activity* mainActivity();
void goTo(Screen screen);

brls::View* makeGamesTab();
brls::View* makeSetupTab();
brls::View* makeConsoleTab();
brls::View* makeLogTab();
brls::View* makeSettingsTab();

// Why the console cannot be reached with what the Console page has; empty when it can be tried.
std::string consoleReason();

// ---- The Games page, told from outside ----

void gamesChanged(); // which ones are listed
void gamesShowList();

// ---- Choosing the checkout ----

bool usingBundled();
void useBundled();
// Why it cannot be used, or nothing. Even then the user may have to be asked first; `then` comes
// when it is in use, and at once if it was already.
std::string useRepo(const std::string& path, std::function<void()> then = {});
// Whether what was downloaded may run on this computer. `then` comes after a yes.
void askTrust(const std::string& path, std::function<void()> then);

// ---- Wording ----

std::string joinAnd(const std::vector<std::string>& items);

} // namespace o2n::gui
