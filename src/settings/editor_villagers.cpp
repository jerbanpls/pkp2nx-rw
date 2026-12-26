// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The save editor's villagers.

#include "editor_rows.hpp"

#include <algorithm>

using namespace o2n::ui;
namespace save = o2n::save;
using save::EditSession;

namespace
{

std::string friendshipOf(const Editor& editor, int villager)
{
    return "Friendship " + std::to_string(editor.save().common().friendship(villager));
}

void askFriendship(Editor& editor, int villager, brls::DetailCell* cell)
{
    const auto set = [&editor, villager, cell](long points) {
        editor.edit([villager, points](EditSession& of) {
            of.set_friendship(villager, static_cast<int>(std::clamp(points, -1L, 0xFFFFL)));
        });
        cell->setDetailText(friendshipOf(editor, villager));
    };
    const std::string most = std::to_string(EditSession::kFriendshipMax);
    editor.choose(editor.names().villager(villager), {"Best Friends (" + most + ")", "Enter a Number"}, -1,
                  [&editor, set, most](int answer) {
                      if (answer == 0)
                          set(EditSession::kFriendshipMax);
                      else
                          editor.askNumber("Friendship", "0 to " + most, 3, set);
                  });
}

} // namespace

void o2n::ui::villagerRows(Editor& editor, Rows& page)
{
    std::vector<int> all = editor.save().villagers();
    std::stable_sort(all.begin(), all.end(), [&editor](int a, int b) {
        return editor.names().villager(a) < editor.names().villager(b);
    });
    page.part("");
    page.row("Finish All Talks About Their Names", editor.save().name_talks_text(), [&editor](brls::DetailCell* cell) {
        editor.edit([](EditSession& of) { of.finish_name_talks(); });
        cell->setDetailText(editor.save().name_talks_text());
    });
    page.part("Friendship");
    for (const int i : all)
        page.row(editor.names().villager(i), friendshipOf(editor, i),
                 [&editor, i](brls::DetailCell* cell) { askFriendship(editor, i, cell); });
}

