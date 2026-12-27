// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The save editor's villagers: all of them, and the page of one.

#include "editor_rows.hpp"

#include <algorithm>
#include <set>

using namespace o2n::ui;
namespace save = o2n::save;
using save::EditSession;

namespace
{

const std::string MOST = std::to_string(EditSession::kFriendshipMax);

std::string areaName(const Editor& editor, int area)
{
    return area ? editor.names().area(area) : "All Areas";
}

// The areas in which somebody has a home.
void askArea(Editor& editor)
{
    std::set<int> homes{0};
    for (const int i : editor.save().villagers())
        if (const auto home = editor.save().common().villager_home(i); home.given())
            homes.insert(home.stage);
    const std::vector<int> areas(homes.begin(), homes.end());
    std::vector<std::string> names;
    for (const int area : areas)
        names.push_back(areaName(editor, area));
    const auto now = std::find(areas.begin(), areas.end(), editor.area);
    editor.choose("Show Villagers From", names, static_cast<int>(now - areas.begin()), [&editor, areas](int answer) {
        editor.area = areas[static_cast<size_t>(answer)];
        editor.sheet.erase(Topic::Villagers);
        editor.again();
    });
}

} // namespace

// By name: those from the chosen area, with the words searched for in their name.
std::vector<int> o2n::ui::villagersFound(const Editor& editor)
{
    std::vector<int> found;
    for (const int i : editor.save().villagers())
    {
        const save::CommonSave::Home home = editor.save().common().villager_home(i);
        if (editor.area && (!home.given() || home.stage != editor.area))
            continue;
        if (hasWords(editor.names().villager(i), editor.wordsOf(Topic::Villagers)))
            found.push_back(i);
    }
    std::stable_sort(found.begin(), found.end(), [&editor](int a, int b) {
        return editor.names().villager(a) < editor.names().villager(b);
    });
    return found;
}

void o2n::ui::villagerRows(Editor& editor, Rows& page)
{
    const EditSession& save = editor.save();
    page.part("");
    searchRow(editor, page, Topic::Villagers, "All villagers");
    page.row("Area", areaName(editor, editor.area), [&editor](brls::DetailCell*) { askArea(editor); });
    page.row("Max Friendship for All", save.friendships_text(), [&editor](brls::DetailCell*) {
        editor.askFirst("Raise the friendship of every villager to " + MOST + "?", "Raise", [&editor] {
            if (editor.edit([](EditSession& of) { of.max_friendships(); }))
                editor.again();
        });
    });
    page.row("Finish Every Name Talk", save.name_talks_text(), [&editor](brls::DetailCell*) {
        editor.askFirst("Mark the talk about names as done for every villager?", "Mark",
                        [&editor] {
                            if (editor.edit([](EditSession& of) { of.finish_name_talks(); }))
                                editor.again();
                        });
    });

    const std::vector<int> found = villagersFound(editor);
    page.part(sheetTitle(editor, Topic::Villagers, "Villagers", found.size()));
    for (const int i : onSheet(editor, Topic::Villagers, found))
        page.row(editor.names().villager(i), "Friendship " + std::to_string(save.common().friendship(i)),
                 [&editor, i](brls::DetailCell*) {
                     editor.villager = i;
                     editor.place.erase(Topic::Villager);
                     editor.open(Topic::Villager);
                 });
    nextRow(editor, page, Topic::Villagers);
    if (found.empty())
        page.line("No villager fits the search and the area");
}

void o2n::ui::oneVillagerRows(Editor& editor, Rows& page)
{
    const int i                    = editor.villager;
    const save::CommonSave& common = editor.save().common();
    const auto set                 = [&editor, i](long points) {
        if (editor.edit([i, points](EditSession& of) {
                of.set_friendship(i, static_cast<int>(std::clamp(points, -1L, 0xFFFFL)));
            }))
            editor.again();
    };
    page.part("");
    page.row("Friendship", std::to_string(common.friendship(i)) + " of " + MOST, [&editor, set](brls::DetailCell*) {
        editor.choose("Friendship", {"Max (" + MOST + ")", "Enter a Number"}, -1, [&editor, set](int answer) {
            if (answer == 0)
                set(EditSession::kFriendshipMax);
            else
                editor.askNumber("Friendship", "0 to " + MOST, 3, set);
        });
    });
    page.row("Name Talk", common.name_conversation_done(i) ? "Done" : "Mark as Done", [&editor, i](brls::DetailCell*) {
        if (editor.save().common().name_conversation_done(i))
            return toast("Done already");
        if (editor.edit([i](EditSession& of) { of.finish_name_talk(i); }))
            editor.again();
    });

    page.part("Details", "To read only.");
    const save::CommonSave::Home home = common.villager_home(i);
    page.fact("Area", home.given() ? editor.names().area(home.stage) : "No home yet");
    if (home.given())
        page.fact("Place of the Home", std::to_string(home.x) + ", " + std::to_string(home.y) + ", " +
                                           std::to_string(home.z));
    page.fact("Thank Points", std::to_string(common.thank_points(i)));
    page.fact("Present Level", std::to_string(common.present_level(i)));
    page.fact("Waiting for a Present", common.waiting_for_present(i) ? "Yes" : "No");
}
