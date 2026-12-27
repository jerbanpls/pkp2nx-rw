// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The save editor's catalog and collection: their lists, and the entries of one.

#include "editor_rows.hpp"


using namespace o2n::ui;
namespace save = o2n::save;
using save::CatalogueType;
using save::EditSession;

namespace
{

std::string progress(const Editor& editor, CatalogueType list)
{
    const save::CatalogueCount count = editor.save().catalogue(list);
    const char* const done           = list == CatalogueType::Pokedex    ? " registered"
                                       : list == CatalogueType::Habitats ? " built"
                                       : list == CatalogueType::Crafting ? " learned"
                                       : list == CatalogueType::Cooking  ? " cooked"
                                       : list == CatalogueType::Items    ? " obtained"
                                                                         : " unlocked";
    return outOf(count.full, count.total) + done;
}

void listRow(Editor& editor, Rows& page, CatalogueType list, const std::string& about = "")
{
    const std::string name = EditSession::catalogue_name(list);
    if (!editor.save().available(EditSession::catalogue_group(list)))
        return page.line(name + ": not for this save");
    const auto press = [&editor, list](brls::DetailCell*) {
        editor.list    = list;
        editor.halfway = false;
        editor.fromTheTop(Topic::Entries);
        editor.open(Topic::Entries);
    };
    page.row(name, progress(editor, list), press, about);
}

// The lists need the names; else the page says so.
bool begun(const Editor& editor, Rows& page)
{
    page.part("");
    if (editor.names().loaded())
        return true;
    page.line("These lists need the names from your game files.");
    return false;
}

} // namespace

Topic o2n::ui::pageOf(CatalogueType list)
{
    return list == CatalogueType::Frames || list == CatalogueType::Filters || list == CatalogueType::Items
               ? Topic::Collection
               : Topic::Catalog;
}

void o2n::ui::catalogRows(Editor& editor, Rows& page)
{
    if (!begun(editor, page))
        return;
    for (const CatalogueType list : {CatalogueType::Pokedex, CatalogueType::Habitats, CatalogueType::Crafting,
                                     CatalogueType::Cooking})
        listRow(editor, page, list);
}

void o2n::ui::collectionRows(Editor& editor, Rows& page)
{
    if (!begun(editor, page))
        return;
    listRow(editor, page, CatalogueType::Frames);
    listRow(editor, page, CatalogueType::Filters);
    listRow(editor, page, CatalogueType::Items,
            "The items that count as obtained. This puts nothing in your bag. Recipes, outfits, and hairstyles "
            "are not in the list.");
}

std::vector<int> o2n::ui::entriesFound(const Editor& editor)
{
    std::vector<int> found;
    for (const int id : editor.save().catalogue_entries(editor.list))
        if (hasWords(editor.save().entry_name(editor.list, id), editor.wordsOf(Topic::Entries)))
            found.push_back(id);
    return found;
}

void o2n::ui::entryRows(Editor& editor, Rows& page)
{
    const CatalogueType list = editor.list;
    const std::string name   = EditSession::catalogue_name(list);
    page.part("");
    searchRow(editor, page, Topic::Entries, "All entries");
    page.row("Unlock Every Entry", progress(editor, list), [&editor, list, name](brls::DetailCell*) {
        editor.askFirst("Unlock every entry of this list?\n\n" + name + ": " + progress(editor, list), "Unlock",
                        [&editor, list] {
                            if (editor.edit([list](EditSession& of) { of.unlock_all(list); }))
                                editor.again();
                        });
    });
    if (list == CatalogueType::Pokedex || list == CatalogueType::Habitats)
    {
        const auto says = [&editor, list] {
            return !editor.halfway                    ? "It is unlocked"
                   : list == CatalogueType::Pokedex ? "It is marked as seen"
                                                    : "It is marked as found";
        };
        page.row("When You Choose an Entry", says(), [&editor, says](brls::DetailCell* cell) {
            editor.halfway = !editor.halfway;
            cell->setDetailText(says());
        });
    }
    const std::vector<int> found = entriesFound(editor);
    page.part(sheetTitle(editor, Topic::Entries, "Entries", found.size()));
    for (const int id : onSheet(editor, Topic::Entries, found))
        page.row(editor.save().entry_name(list, id), editor.save().entry_state(list, id),
                 [&editor, list, id](brls::DetailCell*) {
                     if (!editor.save().can_unlock_entry(list, id, editor.halfway))
                         return toast("It is at this step already");
                     if (editor.edit([&editor, list, id](EditSession& of) {
                             of.unlock_entry(list, id, editor.halfway);
                         }))
                         editor.again();
                 });
    nextRow(editor, page, Topic::Entries);
    if (found.empty())
        page.line("No entry has this in its name");
}
