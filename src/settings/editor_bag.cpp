// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The save editor's bag, the page of one of its slots, and the list of items to put in it.

#include "editor_rows.hpp"

#include <algorithm>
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

// The slots that the player has, and those with an item in any case.
std::vector<int> slotsBetween(const Editor& editor, int from, int to)
{
    std::vector<int> slots;
    for (int i = from; i < to; ++i)
        if (editor.save().common().slot_open(i) || !itemAt(editor, i).empty())
            slots.push_back(i);
    return slots;
}

int emptyOnes(const Editor& editor, const std::vector<int>& slots)
{
    return static_cast<int>(std::count_if(slots.begin(), slots.end(), [&editor](int i) { return itemAt(editor, i).empty(); }));
}

std::string slotName(const Editor& editor, int slot)
{
    const save::ItemSlot item = itemAt(editor, slot);
    return std::to_string(slot % save::kMainInventoryCount + 1) + ".  " +
           (item.empty() ? "Empty" : editor.names().item(item.id()));
}

void askHowMany(Editor& editor, int id)
{
    editor.askNumber("How Many? " + editor.names().item(id), "1 to " + std::to_string(save::kStackMax), 2,
                     [&editor, id](long count) {
        const bool added = slotIsEmpty(editor);
        const bool done  = editor.edit([&editor, id, count](EditSession& of) {
            if (count < 1 || count > save::kStackMax)
                throw save::SaveError("Enter a number from 1 to " + std::to_string(save::kStackMax) + ".");
            of.set_item(editor.slot, static_cast<uint16_t>(id), static_cast<int>(count));
        });
        if (done)
            editor.open(added ? Topic::Bag : Topic::Slot);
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

void openSlot(Editor& editor, int slot)
{
    editor.slot = slot;
    editor.place.erase(Topic::Slot);
    editor.open(Topic::Slot);
}

void askWhere(Editor& editor)
{
    std::vector<int> slots = slotsBetween(editor, 0, save::kInventoryCount);
    slots.erase(std::remove(slots.begin(), slots.end(), editor.slot), slots.end());
    std::vector<std::string> names;
    for (const int i : slots)
        names.push_back((i < save::kMainInventoryCount ? "" : "Handy Bag ") + slotName(editor, i));
    editor.choose("Move It Where? An item that is there comes to this slot", names, -1, [&editor, slots](int answer) {
        const int to = slots[static_cast<size_t>(answer)];
        if (!editor.edit([&editor, to](EditSession& of) { of.swap_slots(editor.slot, to); }))
            return;
        editor.slot = to;
        editor.again();
    });
}

// One part of the item's paint: a color, or the pattern in the place of the first one.
void paintRow(Editor& editor, Rows& page, const std::string& name, uint16_t save::ItemPaint::*part,
              const std::string& now, int last, std::string (*nameOf)(int))
{
    page.row(name, now, [&editor, name, part, last, nameOf](brls::DetailCell*) {
        std::vector<std::string> names;
        for (int i = 0; i <= last; ++i)
            names.push_back(nameOf(i));
        const save::ItemPaint paint = itemAt(editor, editor.slot).paint();
        const bool covered          = part == &save::ItemPaint::color1 && paint.pattern;
        editor.choose(name, names, covered ? -1 : paint.*part, [&editor, part, paint](int answer) {
            save::ItemPaint next = paint;
            next.*part           = static_cast<uint16_t>(answer);
            if (part == &save::ItemPaint::color1)
                next.pattern = 0;
            if (editor.edit([&editor, next](EditSession& of) { of.set_paint(editor.slot, next); }))
                editor.again();
        });
    });
}

void paintRows(Editor& editor, Rows& page)
{
    const save::ItemSlot item   = itemAt(editor, editor.slot);
    const save::ItemPaint paint = item.paint();
    const int parts             = item.paint_count();
    if (parts == 0)
        return;
    page.part("Paint", item.allows_pattern() ? "A pattern takes the place of the first color." : "");
    if (item.allows_pattern())
        paintRow(editor, page, "Pattern", &save::ItemPaint::pattern, EditSession::pattern_name(paint.pattern),
                 editor.save().common().layout().paint_patterns, EditSession::pattern_name);
    constexpr uint16_t save::ItemPaint::*COLORS[] = {&save::ItemPaint::color1, &save::ItemPaint::color2,
                                                    &save::ItemPaint::color3};
    for (int i = 0; i < parts; ++i)
        paintRow(editor, page, parts > 1 ? "Color " + std::to_string(i + 1) : "Color", COLORS[i],
                 i == 0 && paint.pattern ? "Pattern" : EditSession::color_name(paint.*COLORS[i]),
                 save::kPaintColors, EditSession::color_name);
}

} // namespace

void o2n::ui::bagRows(Editor& editor, Rows& page)
{
    const auto part = [&](const std::string& title, int from, int to) {
        const std::vector<int> slots = slotsBetween(editor, from, to);
        page.part(title + ", Page " + outOf(editor.sheetOf(Topic::Bag) + 1, BAG_SHEETS),
                  slots.empty() ? "You don't have it yet. It is on the Upgrades page."
                                 : "Choose an item to change it, or an empty slot to fill it.");
        for (const int i : slots)
        {
            const save::ItemSlot item = itemAt(editor, i);
            if (item.empty())
                page.row(slotName(editor, i), "", [&editor, i](brls::DetailCell*) { chooseItem(editor, i); });
            else
                page.row(slotName(editor, i), "x" + std::to_string(item.count()),
                         [&editor, i](brls::DetailCell*) { openSlot(editor, i); });
        }
    };
    page.part("");
    page.row("Add an Item", slotsUsed(editor), [&editor](brls::DetailCell*) {
        for (const int i : slotsBetween(editor, 0, save::kInventoryCount))
            if (itemAt(editor, i).empty())
                return chooseItem(editor, i);
        toast("The bag is full");
    });
    if (editor.sheetOf(Topic::Bag) == 0)
        part("Bag", 0, save::kMainInventoryCount);
    else
        part("Handy Bag", save::kMainInventoryCount, save::kInventoryCount);
    nextRow(editor, page, Topic::Bag);
}

bool o2n::ui::slotIsEmpty(const Editor& editor) { return itemAt(editor, editor.slot).empty(); }

std::string o2n::ui::slotTitle(const Editor& editor)
{
    const save::ItemSlot item = itemAt(editor, editor.slot);
    return item.empty() ? "Slot " + std::to_string(editor.slot + 1) : editor.names().item(item.id());
}

void o2n::ui::slotRows(Editor& editor, Rows& page)
{
    // Undo can take the item away while its page is open.
    page.part("");
    if (slotIsEmpty(editor))
    {
        page.row("Choose an Item", "This slot is empty", [&editor](brls::DetailCell*) { chooseItem(editor, editor.slot); });
        return;
    }
    const save::ItemSlot item = itemAt(editor, editor.slot);
    page.row("How Many", "x" + std::to_string(item.count()),
             [&editor, id = int(item.id())](brls::DetailCell*) { askHowMany(editor, id); });
    page.row("Move It to Another Slot", "", [&editor](brls::DetailCell*) { askWhere(editor); });
    page.row("Swap It for Another Item", "", [&editor](brls::DetailCell*) { chooseItem(editor, editor.slot); });
    page.row("Remove It", "", [&editor](brls::DetailCell*) {
        editor.askFirst("Remove " + slotTitle(editor) + " from the bag?", "Remove", [&editor] {
            if (editor.edit([&editor](EditSession& of) { of.set_item(editor.slot, 0, 0); }))
                editor.open(Topic::Bag);
        });
    });
    paintRows(editor, page);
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
    nextRow(editor, page, Topic::Items);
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
    const std::vector<int> slots = slotsBetween(editor, 0, save::kMainInventoryCount);
    const int all                = static_cast<int>(slots.size());
    return outOf(all - emptyOnes(editor, slots), all) + " slots used";
}
