// The tabs of the settings app and the activity that holds them.
#pragma once

#include <borealis.hpp>
#include <string>

namespace o2n::ui
{
brls::View* makeGameTab(int index);
brls::View* makeConsoleTab();
brls::View* makeAboutTab();
// The PokoHexNX tab of a game that has a save editor (save_tab.cpp).
brls::View* makeSaveEditorTab(const std::string& gameDir);
brls::View* makeNoGamesTab();

// The app's one screen: a header, the tabs on the left and the footer.
brls::Activity* mainActivity();
// Reads the games again and makes the tabs anew (after a removal), with
// the focus on tab `focus` (or the last game's).
void reloadTabs(int focus);

// A game tab's Remove card: Remove files and Uninstall game (remove_page.cpp).
brls::View* removeCard(int index);
// Read-only JKSV backup inspector (save_tab.cpp).
brls::View* saveReaderCard(const std::string& gameDir);
// The PokoHexNX save editor page for the game in gameDir (save_tab.cpp).
void openSaveEditor(const std::string& gameDir);
}
