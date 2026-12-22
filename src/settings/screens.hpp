// The settings app's pages: the activity around them, its tabs, and the cards
// and views that other files build for them.
#pragma once

#include <borealis.hpp>
#include <string>

namespace o2n::ui
{
// ---- The screen ----

// The one activity: header, tabs at the left, footer.
brls::Activity* mainActivity();
// After something was removed: the games are read again and the tabs made anew,
// with the focus on tab `focus` (or on the last game's).
void reloadTabs(int focus);

// ---- Tabs ----

brls::View* makeNoGamesTab();
brls::View* makeGameTab(int index);
brls::View* makeConsoleTab();
brls::View* makeAboutTab();

// ---- A game tab's cards ----

// Remove files and Uninstall game (remove_page.cpp).
brls::View* removeCard(int index);

// ---- The save editor (save_tab.cpp) ----

// The PokoHexNX tab of a game that has one.
brls::View* makeSaveEditorTab(const std::string& gameDir);
// Looks into a JKSV backup without changing it.
brls::View* saveReaderCard(const std::string& gameDir);
// The editor's page for the game in gameDir.
void openSaveEditor(const std::string& gameDir);
}
