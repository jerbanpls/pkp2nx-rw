// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The save editor's upgrades: a larger bag, more PP, and what else the story gives for good.

#include "editor_rows.hpp"

#include <utility>

using namespace o2n::ui;
namespace save = o2n::save;
using save::EditSession;
using save::Upgrade;

namespace
{

void askToUnlock(Editor& editor, const std::string& what, std::function<void(EditSession&)> unlock)
{
    editor.askFirst(what + "?\n\nThe game gives this in its story. It isn't known what a request does that "
                           "gives you something you already have.",
                    "Unlock", [&editor, unlock = std::move(unlock)] {
                        if (editor.edit(unlock))
                            editor.again(); // another row may have waited for it
                    });
}

// One with steps: only the larger ones are offered.
void stepRow(Editor& editor, Rows& page, const std::string& name, int step, const std::string& about,
             std::string (*nameOf)(int), void (EditSession::*set)(int))
{
    const auto press = [&editor, name, step, nameOf, set](brls::DetailCell*) {
        std::vector<std::string> larger;
        for (int i = step + 1; i <= save::kUpgradeSteps; ++i)
            larger.push_back(nameOf(i));
        if (larger.empty())
            return toast("This is the most already");
        editor.choose(name, larger, -1, [&editor, name, step, nameOf, set](int answer) {
            const int next = step + 1 + answer;
            // The list is still closing.
            brls::sync([&editor, name, nameOf, set, next] {
                askToUnlock(editor, name + ": " + nameOf(next), [set, next](EditSession& of) { (of.*set)(next); });
            });
        });
    };
    page.row(name, nameOf(step), press, about);
}

void upgradeRow(Editor& editor, Rows& page, Upgrade upgrade, const std::string& about)
{
    const std::string name  = EditSession::upgrade_name(upgrade);
    const bool has          = editor.save().upgrade_unlocked(upgrade);
    const std::string lacks = editor.save().upgrade_needs(upgrade);
    const auto press        = [&editor, upgrade, name, has, lacks](brls::DetailCell*) {
        if (has)
            return toast("Unlocked already");
        if (!lacks.empty())
            return toast("Needs " + lacks + " first");
        askToUnlock(editor, "Unlock " + name, [upgrade](EditSession& of) { of.unlock_upgrade(upgrade); });
    };
    page.row(name, has ? "Unlocked" : lacks.empty() ? "Locked" : "Needs " + lacks, press, about);
}

} // namespace

void o2n::ui::upgradeRows(Editor& editor, Rows& page)
{
    const save::CommonSave& common = editor.save().common();
    page.part("");
    stepRow(editor, page, "Bag Size", common.upgrade_step(save::kFlagBagSize), "How many slots the bag has.",
            [](int step) { return std::to_string(save::kBagSizes[step]) + " slots"; }, &EditSession::set_bag_step);
    upgradeRow(editor, page, Upgrade::HandyBag, "Ten more slots, for items you use without opening the bag.");
    stepRow(editor, page, "Max PP", common.upgrade_step(save::kFlagMaxPp), "How much PP you can have for your moves.",
            [](int step) { return "Upgrade " + outOf(step, save::kUpgradeSteps); }, &EditSession::set_pp_step);

    page.part("Getting Around");
    upgradeRow(editor, page, Upgrade::Jump, "Lets you jump.");
    upgradeRow(editor, page, Upgrade::Strength, "Lets you push heavy rocks. Hold A at one and push the stick.");
    upgradeRow(editor, page, Upgrade::Waterfall, "Lets you climb waterfalls while you surf.");

    page.part("Painting");
    upgradeRow(editor, page, Upgrade::Painting, "Lets you paint items.");
    upgradeRow(editor, page, Upgrade::PaintAreas, "Gives each part of an item its own color.");
    upgradeRow(editor, page, Upgrade::Patterns, "Lets you paint with patterns.");
}
