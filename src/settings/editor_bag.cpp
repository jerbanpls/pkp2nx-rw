// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The save editor's bag, and the list of items to put in it.

#include "editor_rows.hpp"

#include <algorithm>
#include <tuple>
#include <utility>

using namespace o2n::ui;
namespace save = o2n::save;
using save::EditSession;

namespace
{

save::ItemSlot itemAt(const Editor& editor, int slot)
{
    // A slot can also be written, so the save gives it only to those who may; here it is read.
    return const_cast<save::CommonSave&>(editor.save().common()).item(slot);
}

// The empty slots of the bag that the player can use, the first one first.
std::vector<int> freeSlots(const Editor& editor)
{
    std::vector<int> free;
    for (int i = 0; i < editor.save().common().bag_open(); ++i)
        if (itemAt(editor, i).empty())
            free.push_back(i);
    return free;
}

void askHowMany(Editor& editor, int id)
{
    editor.askNumber("How Many? " + editor.names().item(id), "1 to " + std::to_string(save::kStackMax), 2,
                     [&editor, id](long count) {
        const bool done = editor.edit([&editor, id, count](EditSession& of) {
            if (count < 1 || count > save::kStackMax)
                throw save::SaveError("Enter a number from 1 to " + std::to_string(save::kStackMax) + ".");
            of.set_item(editor.slot, static_cast<uint16_t>(id), static_cast<int>(count));
        });
        if (done)
            editor.open(Topic::Bag);
    });
}

void askItemNumber(Editor& editor)
{
    editor.askNumber("Item Number", "", 4, [&editor](long id) {
        if (!editor.edit([&editor, id](EditSession& of) { of.need_item(editor.slot, id); }))
            return;
        // The keyboard is still closing.
        brls::sync([&editor, id] { askHowMany(editor, static_cast<int>(id)); });
    });
}

// The names to choose from, or without names the number.
void chooseItem(Editor& editor, int slot)
{
    editor.slot = slot;
    if (!editor.names().loaded())
        return askItemNumber(editor);
    editor.fromTheTop(Topic::Items);
    editor.open(Topic::Items);
}

void askAboutSlot(Editor& editor, int slot)
{
    const int id = itemAt(editor, slot).id();
    editor.choose(editor.names().item(id), {"Change How Many", "Swap It for Another Item", "Take It Out"}, -1,
                  [&editor, slot, id](int answer) {
                      editor.slot = slot;
                      if (answer == 0)
                          askHowMany(editor, id);
                      else if (answer == 1)
                          chooseItem(editor, slot);
                      else if (editor.edit([slot](EditSession& of) { of.set_item(slot, 0, 0); }))
                          editor.again();
                  });
}

} // namespace

void o2n::ui::bagRows(Editor& editor, Rows& page)
{
    const size_t free = freeSlots(editor).size();
    page.part("");
    page.row("Add an Item", free == 1 ? "1 slot free" : std::to_string(free) + " slots free",
             [&editor](brls::DetailCell*) {
                 const std::vector<int> slots = freeSlots(editor);
                 if (slots.empty())
                     return toast("The bag is full");
                 chooseItem(editor, slots.front());
             });
    // The game keeps ten slots more after those of the bag.
    for (const auto& [title, from, to] : {std::tuple{"In the Bag", 0, save::kMainInventoryCount},
                                          {"Outside the Bag", save::kMainInventoryCount, save::kInventoryCount}})
    {
        page.part(title);
        bool any = false;
        for (int i = from; i < to; ++i)
        {
            const save::ItemSlot item = itemAt(editor, i);
            if (item.empty())
                continue;
            any = true;
            page.row(editor.names().item(item.id()), "x" + std::to_string(item.count()),
                     [&editor, i](brls::DetailCell*) { askAboutSlot(editor, i); });
        }
        if (!any)
            page.line("Nothing");
    }
}

void o2n::ui::itemRows(Editor& editor, Rows& page)
{
    page.part("");
    searchRow(editor, page, Topic::Items, "All items");
    page.row("Enter an Item Number", "", [&editor](brls::DetailCell*) { askItemNumber(editor); });

    const std::vector<int> found = itemsFound(editor);
    page.part(sheetTitle(editor, Topic::Items, "Items", found.size()));
    for (const int id : onSheet(editor, Topic::Items, found))
        page.row(editor.names().item(id), "No. " + std::to_string(id),
                 [&editor, id](brls::DetailCell*) { askHowMany(editor, id); });
    if (found.empty())
        page.line("No item has this in its name");
}

// By name, those with the words searched for in it. Items without a name are none, and what the
// game itself calls ??? is not offered.
std::vector<int> o2n::ui::itemsFound(const Editor& editor)
{
    const std::vector<std::string>& all = editor.names().tables().items;
    const std::string wanted            = editor.wordsOf(Topic::Items);
    std::vector<std::pair<std::string, int>> found;
    for (size_t i = 1; i < all.size(); ++i)
        if (all[i].find_first_not_of('?') != std::string::npos && hasWords(all[i], wanted))
            found.emplace_back(lower(all[i]), static_cast<int>(i));
    std::sort(found.begin(), found.end());
    std::vector<int> ids;
    for (const auto& [name, id] : found)
        ids.push_back(id);
    return ids;
}

std::string o2n::ui::slotsUsed(const Editor& editor)
{
    const int open = editor.save().common().bag_open();
    return outOf(open - static_cast<int>(freeSlots(editor).size()), open) + " slots used";
}
