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
                     [&editor, i](brls::DetailCell*) { openSlot(editor, i); });
        }
        if (!any)
            page.line("Nothing");
    }
}

bool o2n::ui::slotIsEmpty(const Editor& editor) { return itemAt(editor, editor.slot).empty(); }

std::string o2n::ui::slotTitle(const Editor& editor)
{
    return editor.names().item(itemAt(editor, editor.slot).id());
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
