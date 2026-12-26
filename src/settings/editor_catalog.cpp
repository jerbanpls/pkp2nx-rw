// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The save editor's catalog: its lists, and the entries of one.

#include "editor_rows.hpp"


using namespace o2n::ui;
namespace save = o2n::save;
using save::CatalogueType;
using save::EditSession;

namespace
{

constexpr CatalogueType LISTS[] = {CatalogueType::Pokedex, CatalogueType::Habitats,
                                   CatalogueType::Crafting, CatalogueType::Cooking};

std::string progress(const Editor& editor, CatalogueType list)
{
    const save::CatalogueCount count = editor.save().catalogue(list);
    const char* const done           = list == CatalogueType::Pokedex    ? " registered"
                                       : list == CatalogueType::Habitats ? " built"
                                       : list == CatalogueType::Crafting ? " learned"
                                                                         : " cooked";
    return outOf(count.full, count.total) + done;
}

} // namespace

void o2n::ui::catalogRows(Editor& editor, Rows& page)
{
    if (!editor.names().loaded())
    {
        page.part("");
        return page.line("The catalog needs the names from your game files.");
    }
    page.part("");
    for (const CatalogueType list : LISTS)
        if (list == CatalogueType::Cooking && !editor.save().available("Cooking"))
            page.line("Cooking: not for this save");
        else
            page.row(EditSession::catalogue_name(list), progress(editor, list),
                     [&editor, list](brls::DetailCell*) {
                         editor.list    = list;
                         editor.halfway = false;
                         editor.fromTheTop(Topic::Entries);
                         editor.open(Topic::Entries);
                     });
}

void o2n::ui::entryRows(Editor& editor, Rows& page)
{
    const CatalogueType list = editor.list;
    const std::string name   = EditSession::catalogue_name(list);
    page.part(name);
    page.row("Unlock Every Entry", progress(editor, list), [&editor, list](brls::DetailCell*) {
        if (editor.edit([list](EditSession& of) { of.unlock_all(list); }))
            editor.again();
    });
    if (list == CatalogueType::Pokedex || list == CatalogueType::Habitats)
    {
        const auto says = [&editor, list] {
            return !editor.halfway ? "Unlocks it" : list == CatalogueType::Pokedex ? "Marks it as seen" : "Marks it as found";
        };
        page.row("Choosing an Entry", says(), [&editor, says](brls::DetailCell* cell) {
            editor.halfway = !editor.halfway;
            cell->setDetailText(says());
        });
    }
    const std::vector<int> all = editor.save().catalogue_entries(list);
    page.part(sheetTitle(editor, Topic::Entries, "Entries", all.size()));
    for (const int id : onSheet(editor, Topic::Entries, all))
        page.row(editor.save().entry_name(list, id), editor.save().entry_state(list, id),
                 [&editor, list, id](brls::DetailCell*) {
                     if (!editor.save().can_unlock_entry(list, id, editor.halfway))
                         return toast("It is at this step already");
                     if (editor.edit([&editor, list, id](EditSession& of) {
                             of.unlock_entry(list, id, editor.halfway);
                         }))
                         editor.again();
                 });
}
