// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// What the player can do, in the save editor: moves, reactions, and the two wheels.

#include "editor_rows.hpp"

#include <algorithm>
#include <utility>

using namespace o2n::ui;
namespace save = o2n::save;
using save::EditSession;

namespace
{

template <class Test>
std::vector<int> movesThat(Test test)
{
    std::vector<int> all;
    for (int i = 1; i < save::kSkillCount; ++i)
        if (test(i))
            all.push_back(i);
    return all;
}

// ---- Moves ----

// One thing to get and never to lose again. `lacks` is empty when it can be had now.
void unlockRow(Editor& editor, Rows& page, const std::string& name, bool has, const std::string& lacks,
               std::function<void(EditSession&)> unlock)
{
    page.row(name, has ? "Unlocked" : lacks.empty() ? "Locked" : lacks,
             [&editor, has, unlock = std::move(unlock)](brls::DetailCell*) {
                 if (has)
                     return toast("Unlocked already");
                 if (editor.edit(unlock))
                     editor.again(); // another row may have waited for it
             });
}

} // namespace

std::string o2n::ui::movesLearned(const Editor& editor)
{
    const std::vector<int> moves = movesThat(save::CommonSave::skill_public);
    const auto learned           = std::count_if(moves.begin(), moves.end(), [&editor](int i) {
        return editor.save().common().skill_learned(i);
    });
    return outOf(static_cast<int>(learned), static_cast<int>(moves.size())) + " learned";
}

void o2n::ui::moveRows(Editor& editor, Rows& page)
{
    const EditSession& save        = editor.save();
    const save::CommonSave& common = save.common();
    page.part("Moves", "A new move also goes on the first empty place of the move wheel.");
    for (const int i : movesThat(save::CommonSave::skill_public))
        page.row(editor.names().skill(i), common.skill_learned(i) ? "Learned" : "Not learned",
                 [&editor, i](brls::DetailCell*) {
                     if (editor.save().common().skill_learned(i))
                         return toast("Learned already");
                     if (editor.edit([i](EditSession& of) { of.learn_skill(i); }))
                         editor.again();
                 });

    page.part("Reactions");
    page.row("Learn Every Reaction", save.reactions_text(), [&editor](brls::DetailCell* cell) {
        editor.edit([](EditSession& of) { of.learn_all_reactions(); });
        cell->setDetailText(editor.save().reactions_text());
    });

    page.part("What Moves Can Do", "Each needs its move first.");
    constexpr int WATER = 3, DIVE = 10;
    const auto needs = [&editor](bool has, int move) {
        return has ? std::string() : "Needs " + editor.names().skill(move);
    };
    unlockRow(editor, page, "Diving", save.dive_unlocked(), needs(common.skill_learned(DIVE), DIVE),
              [](EditSession& of) { of.unlock_dive(); });
    unlockRow(editor, page, "Soaking Up Liquids", save.liquid_absorption_unlocked(),
              needs(common.skill_bit(WATER), WATER), [](EditSession& of) { of.unlock_liquid_absorption(); });
    for (const int i : movesThat(save::CommonSave::has_food_boost))
        unlockRow(editor, page, "Stronger with Food: " + editor.names().skill(i), save.food_boost_unlocked(i),
                  save.can_unlock_food_boost(i) ? ""
                  : common.skill_learned(i)     ? "Needs diving"
                                                : needs(false, i),
                  [i](EditSession& of) { of.unlock_food_boost(i); });
}

// ---- Wheels ----

namespace
{

void wheelRow(Editor& editor, Rows& page, bool reactions, int slot)
{
    const EditSession& save = editor.save();
    const int is            = reactions ? save.reaction_wheel(slot) : save.skill_wheel(slot);
    page.row("Place " + std::to_string(slot + 1), is ? save.wheel_name(reactions, is) : "Empty",
             [&editor, reactions, slot, is](brls::DetailCell*) {
                 const save::CommonSave& common = editor.save().common();
                 std::vector<int> ids{0};
                 if (reactions)
                 {
                     for (int i = 1; i < common.layout().reactions; ++i)
                         if (common.reaction_public(i) && common.reaction_learned(i))
                             ids.push_back(i);
                 }
                 else
                     for (const int i : movesThat(save::CommonSave::skill_on_wheel))
                         if (common.skill_bit(i))
                             ids.push_back(i);
                 std::vector<std::string> names{"Empty"};
                 for (size_t i = 1; i < ids.size(); ++i)
                     names.push_back(editor.save().wheel_name(reactions, ids[i]));
                 const auto at = std::find(ids.begin(), ids.end(), is);
                 editor.choose("Place " + std::to_string(slot + 1), names,
                               at == ids.end() ? -1 : static_cast<int>(at - ids.begin()),
                               [&editor, reactions, slot, ids](int answer) {
                                   const int id = ids[static_cast<size_t>(answer)];
                                   if (editor.edit([=](EditSession& of) {
                                           if (reactions)
                                               of.set_reaction_wheel(slot, id);
                                           else
                                               of.set_skill_wheel(slot, id);
                                       }))
                                       editor.again(); // two places may have changed
                               });
             });
}

} // namespace

void o2n::ui::wheelRows(Editor& editor, Rows& page)
{
    page.part("Move Wheel", "What is on the wheel already changes places with what you choose.");
    for (int i = 0; i < EditSession::kSkillWheelSlots; ++i)
        wheelRow(editor, page, false, i);
    page.part("Reaction Wheel", "Only learned reactions can be chosen. Learn them on the Moves page.");
    for (int i = 0; i < EditSession::kReactionWheelSlots; ++i)
        wheelRow(editor, page, true, i);
}
