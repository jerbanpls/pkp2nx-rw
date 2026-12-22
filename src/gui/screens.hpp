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
    Games = 0,
    Setup,
    Console,
    Activity,
    Settings,
};

brls::Activity* mainActivity();
void goTo(Screen s);

brls::View* makeGamesTab();
brls::View* makeSetupTab();
brls::View* makeConsoleTab();
brls::View* makeLogTab();
brls::View* makeSettingsTab();

// ---- The Games page, told from outside ----

void gamesChanged();
void gamesShowList();
// Also forgets which game was open.
void gamesForget();

// ---- Choosing the checkout ----

bool usingBundled();
void useBundled();
bool useRepo(const std::string& path, std::string& why, std::function<void()> after = nullptr);
void askTrust(const std::string& path, std::function<void()> then);

// ---- Wording ----

std::string joinAnd(const std::vector<std::string>& items);

} // namespace o2n::gui
