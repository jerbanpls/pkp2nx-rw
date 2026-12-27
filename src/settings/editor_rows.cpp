// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The parts that the pages of the save editor share (editor_rows.hpp).

#include "editor_rows.hpp"

#include <algorithm>
#include <cctype>

using namespace o2n::ui;

static constexpr int ON_A_SHEET = 40;

std::string o2n::ui::outOf(int part, int whole) { return std::to_string(part) + " of " + std::to_string(whole); }

std::string o2n::ui::lower(std::string words)
{
    for (char& c : words)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return words;
}

bool o2n::ui::hasWords(const std::string& name, const std::string& words)
{
    return lower(name).find(lower(words)) != std::string::npos;
}

int o2n::ui::sheetsFor(size_t rows)
{
    return std::max(1, static_cast<int>((rows + ON_A_SHEET - 1) / ON_A_SHEET));
}

std::vector<int> o2n::ui::onSheet(const Editor& editor, Topic topic, const std::vector<int>& all)
{
    const size_t from = std::min(all.size(), static_cast<size_t>(editor.sheetOf(topic)) * ON_A_SHEET);
    const size_t to   = std::min(all.size(), from + ON_A_SHEET);
    return {all.begin() + static_cast<long>(from), all.begin() + static_cast<long>(to)};
}

std::string o2n::ui::sheetTitle(const Editor& editor, Topic topic, const std::string& name, size_t rows)
{
    const int sheets = sheetsFor(rows);
    return sheets > 1 ? name + ", Page " + outOf(editor.sheetOf(topic) + 1, sheets) : name;
}

void o2n::ui::nextRow(Editor& editor, Rows& page, Topic topic)
{
    const int sheets = sheetsOf(editor, topic);
    if (sheets < 2)
        return;
    const int next = editor.sheetOf(topic) + 1; // counted from 0
    page.row(next < sheets ? "Next Page" : "Back to the First Page",
             "Page " + outOf(next < sheets ? next + 1 : 1, sheets),
             [&editor](brls::DetailCell*) { editor.turn(1); });
}

void o2n::ui::searchRow(Editor& editor, Rows& page, Topic topic, const std::string& all)
{
    const std::string now = editor.wordsOf(topic);
    page.row("Search", now.empty() ? all : now, [&editor, topic, now](brls::DetailCell*) {
        editor.askText("Search", "A part of the name. Empty shows all", 32, now,
                       [&editor, topic](const std::string& words) {
                           editor.wanted[topic] = words;
                           editor.sheet[topic]  = 0;
                           editor.again();
                       });
    });
}
