// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// PokoHexNX, the save editor: its screen (save_tab.cpp), and its pages by topic (editor_pages.cpp,
// editor_rows.hpp).
#pragma once

#include "save_steps.hpp"
#include "tiles.hpp"

#include "../save_editor/session.hpp"

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace o2n::ui
{

enum class Topic
{
    Start,
    Player,
    Bag,
    Slot,  // one of the bag, with its item
    Items, // to choose one for the bag
    Villagers,
    Villager, // one of them
    Moves,
    Reactions,
    Wheels,
    Upgrades,
    Catalog,
    Collection,
    Entries, // of one list of the catalog or the collection
    Changes,
};

// Reads a backup, changes it in memory, and writes the changes as a new backup beside it
// (save_editor/session.hpp). The backup it began with is never written; the save in use only when the
// player wants the new backup in the game (saves::restore).
class Editor : public Screen
{
  public:
    // On this backup, or on one it makes first of this player's save.
    Editor(const Game& game, const saves::Backup& backup, const std::optional<O2nUiPlayer>& player,
           std::function<void()> closed);
    ~Editor() override;
    // Once its window is open.
    void start();

    // ---- For the pages ----

    const save::EditSession& save() const { return *session; }
    const save::NameTables& names() const { return known->names; }

    // From inside a row or a button: the page is changed on the next frame.
    void open(Topic topic);
    void again() { open(now); }
    // Goes on or back by a sheet of the list on this page; from the last one to the first.
    bool turn(int step);
    // Makes a change; a refused one is explained. False then.
    bool edit(const std::function<void(save::EditSession&)>& change);
    // Questions with a list or the keyboard. Closed without an answer, nothing follows.
    void choose(const std::string& question, const std::vector<std::string>& answers, int current,
                std::function<void(int)> then);
    void askNumber(const std::string& question, const std::string& hint, int digits,
                   std::function<void(long)> then);
    void askText(const std::string& question, const std::string& hint, int most,
                 const std::string& before, std::function<void(std::string)> then);
    void askFirst(const std::string& question, const std::string& yes, std::function<void()> then);
    void saveCopy();
    void discard();
    // One line of the changes, after a question.
    void takeBack(const save::PendingChange& change);

    std::map<Topic, int> place; // the row last chosen on each page
    int slot = 0;               // of the bag, for the item to come
    int villager = 0;           // the one on its page
    int area = 0;               // only those who live here; 0: all
    // Of a list too long for one page: the sheet that is open, and the words searched for in it.
    std::map<Topic, int> sheet;
    std::map<Topic, std::string> wanted;
    int sheetOf(Topic topic) const;
    std::string wordsOf(Topic topic) const;
    // On this page the list begins anew.
    void fromTheTop(Topic topic);
    save::CatalogueType list = save::CatalogueType::Pokedex;
    bool halfway = false; // the entries are marked as seen only

  private:
    struct Known // outlives the page while the names are made
    {
        std::string backup; // its path, once there is one
        save::NameTables names;
        std::unique_ptr<save::EditSession> opened;
        bool alive = true;
    };
    const std::shared_ptr<Known> known = std::make_shared<Known>();
    const std::string gameDir;
    const saves::Place saved;
    const std::string likely; // whose backup it is, as its name has it
    const std::optional<O2nUiPlayer> player;
    const std::function<void()> closed;
    std::unique_ptr<save::EditSession> session;
    Topic now    = Topic::Start;
    Topic before = Topic::Start; // where the changes were opened

    void show(Topic topic);
    void readBackup();
    void begin(const std::string& problem);
    void leaveWith(const std::string& title, const std::string& why);
    void askToUse(const std::string& copy);
    void use(const std::string& copy, const O2nUiPlayer& of);
    void sayChanges();
    bool goBack();
    void undo();
    void leaveApp();
    void guardTop();
};

// ---- Its pages (editor_pages.cpp) ----

brls::View* makeEditorPage(Editor& editor, Topic topic);
std::string titleOf(const Editor& editor, Topic topic);
// The page that B goes back to.
Topic above(const Editor& editor, Topic topic);
// How many sheets the list on this page has; 1 where there is none.
int sheetsOf(const Editor& editor, Topic topic);

} // namespace o2n::ui
