// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// What the pages of the save editor are made of: rows to choose, and lists that are cut into sheets.

#pragma once

#include "editor.hpp"

#include <algorithm>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace o2n::ui
{

std::string outOf(int part, int whole); // "3 of 10"
std::string lower(std::string words);
bool hasWords(const std::string& name, const std::string& words); // whatever is large or small

// A page of rows. It opens on the row that was chosen last.
class Rows : public Page
{
  public:
    using Press = std::function<void(brls::DetailCell*)>;

    Rows(Editor& of, Topic is) : editor(of), topic(is) {}

    void part(const std::string& title, const std::string& about = "")
    {
        if (!title.empty())
            add({section(title)});
        add({box = card()});
        if (about.empty())
            return;
        brls::Label* const words = note(about, 17.0f);
        words->setMarginBottom(14.0f); // the frame of a chosen row needs room
        box->addView(words);
    }

    void line(const std::string& words) { box->addView(spaced(8.0f, note(words, 17.0f))); }

    // Something to read, not to choose.
    void fact(const std::string& name, const std::string& value)
    {
        brls::Label* const says = text(value, 20.0f, color.secondary);
        says->setMarginLeft(BETWEEN);
        brls::Box* const line = o2n::ui::row({wrapped(name, 20.0f, color.text), gapFiller(), says});
        line->setPadding(12.0f, INSET, 12.0f, INSET);
        box->addView(line);
    }

    // `about` stands under it.
    brls::DetailCell* row(const std::string& name, const std::string& value, Press press,
                          const std::string& about = "")
    {
        auto* const cell = new brls::DetailCell();
        const int number = static_cast<int>(rows.size());
        cell->setText(name);
        cell->setDetailText(value);
        cell->registerClickAction([this, cell, number, press = std::move(press)](brls::View*) {
            editor.place[topic] = number;
            press(cell);
            return true;
        });
        if (about.empty())
            box->addView(cell);
        else
        {
            auto* const whole = new Setting(cell);
            whole->say(about);
            box->addView(whole);
        }
        rows.push_back(cell);
        return cell;
    }

    // The row that is chosen now, else the one that was pressed last time. The page scrolls to what
    // this gives, so it must follow the focus.
    brls::View* getDefaultFocus() override
    {
        brls::View* const chosen = brls::Application::getCurrentFocus();
        if (std::find(rows.begin(), rows.end(), chosen) != rows.end())
            return chosen;
        const auto last = editor.place.find(topic);
        if (last == editor.place.end() || last->second >= static_cast<int>(rows.size()))
            return Page::getDefaultFocus();
        return rows[static_cast<size_t>(last->second)];
    }

  private:
    Editor& editor;
    const Topic topic;
    brls::Box* box = nullptr;
    std::vector<brls::View*> rows;
};

// ---- Long lists ----

// How many sheets so many rows take, and the part of a list that is on the page now.
int sheetsFor(size_t rows);
std::vector<int> onSheet(const Editor& editor, Topic topic, const std::vector<int>& all);
// The title of its part: which sheet it is, when there are more.
std::string sheetTitle(const Editor& editor, Topic topic, const std::string& name, size_t rows);
// The row at the end of a sheet that goes on to the next one, when there are more.
void nextRow(Editor& editor, Rows& page, Topic topic);
// The row that asks for the words to look for among the names on this page.
void searchRow(Editor& editor, Rows& page, Topic topic, const std::string& all);

// ---- The pages by topic ----

constexpr int BAG_SHEETS = 2; // the bag, and the handy bag
void bagRows(Editor& editor, Rows& page);
void slotRows(Editor& editor, Rows& page);
std::string slotTitle(const Editor& editor);
bool slotIsEmpty(const Editor& editor); // the one that the items are for
void itemRows(Editor& editor, Rows& page);
std::vector<int> itemsFound(const Editor& editor);
std::string slotsUsed(const Editor& editor);

void villagerRows(Editor& editor, Rows& page);
void oneVillagerRows(Editor& editor, Rows& page);
std::vector<int> villagersFound(const Editor& editor);

void moveRows(Editor& editor, Rows& page);
void reactionRows(Editor& editor, Rows& page);
std::vector<int> reactionsFound(const Editor& editor);
void wheelRows(Editor& editor, Rows& page);

void upgradeRows(Editor& editor, Rows& page);

void catalogRows(Editor& editor, Rows& page);
void collectionRows(Editor& editor, Rows& page);
void entryRows(Editor& editor, Rows& page);
Topic pageOf(save::CatalogueType list); // the page that has this list
std::vector<int> entriesFound(const Editor& editor);

} // namespace o2n::ui
