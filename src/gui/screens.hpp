// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include <borealis.hpp>
#include <functional>
#include <string>
#include <vector>

namespace o2n::gui
{

enum class Screen
{
    Games = 0,
    Setup,
    Console,
    Activity,
    Settings,
};

brls::View* makeSetupTab();
brls::View* makeGamesTab();
brls::View* makeConsoleTab();
brls::View* makeLogTab();
brls::View* makeSettingsTab();
brls::Activity* mainActivity();

void goTo(Screen s);
void gamesShowList();
void gamesChanged();
void gamesForget();

std::string joinAnd(const std::vector<std::string>& items);
bool useRepo(const std::string& path, std::string& why, std::function<void()> after = nullptr);
void askTrust(const std::string& path, std::function<void()> then);
void useBundled();
bool usingBundled();

} // namespace o2n::gui
