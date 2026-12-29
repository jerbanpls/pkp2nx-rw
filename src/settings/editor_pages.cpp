// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The save editor's start page of tiles, the player, the changes, and which page is which.
// The other pages: editor_bag.cpp, editor_villagers.cpp, editor_moves.cpp,
// editor_upgrades.cpp, editor_catalog.cpp.

#include "editor_rows.hpp"

#include <algorithm>
#include <utility>

using namespace o2n::ui;
namespace save = o2n::save;
using save::EditSession;

namespace
{

// ---- The start ----

Tile* topicTile(Editor& editor, Topic topic, Mark mark, const char* group, const std::string& below)
{
    const bool there = editor.save().available(group);
    return smallTile(mark, titleOf(editor, topic), there ? below : "Not for this save", color.quiet,
                     [&editor, topic, there] {
                         editor.place[Topic::Start] = static_cast<int>(topic);
                         if (there)
                             return editor.open(topic);
                         alert("Not for This Save",
                               "Where the game keeps this isn't known for certain in this save, so the "
                               "editor leaves it alone.");
                     });
}

brls::View* startPage(Editor& editor)
{
    const EditSession& save = editor.save();
    const size_t changes    = save.pending().size();
    const Surface& on       = color.main;
    auto* const big         = new Tile(on, [&editor] { editor.open(Topic::Changes); });
    big->addView(new MarkPicture(90.0f, Mark::Save, on.ink));
    big->addView(gapFiller());
    big->addView(headline(changes ? "Save Changes" : "No Changes Yet", 34.0f, on.ink));
    big->addView(spaced(8.0f, wrapped(changes ? "Look them over, then save them"
                                              : "Choose what to edit",
                                      20.0f, on.soft)));

    // Only what this save has is asked for.
    const auto says = [&save](const char* group, const std::function<std::string()>& words) {
        return save.available(group) ? words() : std::string();
    };
    const auto last = static_cast<Topic>(editor.place[Topic::Start]); // the topic that was open
    brls::Box* const topics = column();
    std::vector<Tile*> above; // the line before
    const auto tiles = [&](std::vector<std::pair<Topic, Tile*>> side) {
        brls::Box* const line = row();
        for (size_t i = 0; i < side.size(); ++i)
        {
            if (i)
                side[i].second->setMarginLeft(BETWEEN);
            line->addView(side[i].second);
            if (side[i].first == last)
            {
                line->setDefaultFocusedIndex(static_cast<int>(i));
                topics->setDefaultFocusedIndex(static_cast<int>(topics->getChildren().size()));
            }
        }
        // Up and down go to the nearest one; borealis would go to the start of the other line.
        std::vector<Tile*> these;
        for (const auto& [topic, one] : side)
            these.push_back(one);
        const auto route = [](const std::vector<Tile*>& from, const std::vector<Tile*>& to,
                              brls::FocusDirection way) {
            for (size_t i = 0; i < from.size() && !to.empty(); ++i)
                from[i]->setCustomNavigationRoute(way, to[(2 * i + 1) * to.size() / (2 * from.size())]);
        };
        route(above, these, brls::FocusDirection::DOWN);
        route(these, above, brls::FocusDirection::UP);
        above = these;
        line->setAlignItems(brls::AlignItems::STRETCH);
        line->setGrow(1.0f);
        line->setHeight(0.0f);
        topics->addView(topics->getChildren().empty() ? line : spaced(BETWEEN, line));
    };
    const auto tile = [&editor](Topic topic, Mark mark, const char* group, const std::string& below) {
        return std::pair{topic, topicTile(editor, topic, mark, group, below)};
    };
    tiles({tile(Topic::Player, Mark::Person, "Player Name", "Name, Life Coins"),
           tile(Topic::Bag, Mark::Bag, "Bag", says("Bag", [&editor] { return slotsUsed(editor); }))});
    tiles({tile(Topic::Villagers, Mark::House, "Villagers",
                says("Villagers", [&save] { return std::to_string(save.villagers().size()) + " villagers"; })),
           tile(Topic::Moves, Mark::Bolt, "Abilities", says("Abilities", [&save] { return save.skills_text(); })),
           tile(Topic::Wheels, Mark::Wheel, "Abilities", "What is on them")});
    tiles({tile(Topic::Upgrades, Mark::Rise, "Function flags", "Bag size, PP"),
           tile(Topic::Catalog, Mark::Book, "Catalog", "Unlock entries"),
           tile(Topic::Collection, Mark::Picture, "Photo ops", "Photos, items")});
    topics->setGrow(2.2f);
    topics->setWidth(0.0f);
    topics->setMarginLeft(BETWEEN);

    brls::Box* const all = row({big, topics});
    all->setAlignItems(brls::AlignItems::STRETCH);
    all->setGrow(1.0f);
    all->setDefaultFocusedIndex(1);
    brls::Box* const page = tilePage();
    page->addView(all);
    return page;
}

// ---- Player ----

void playerRows(Editor& editor, Rows& page)
{
    page.part("");
    page.row("Name", editor.save().common().player_name(), [&editor](brls::DetailCell* cell) {
        const std::string now = editor.save().common().player_name();
        editor.askText("Player Name", "Up to 24 letters. Accented and Asian letters take the room of 2 or 3", 24, now,
                       [&editor, cell](const std::string& name) {
                           editor.edit([&name](EditSession& of) { of.set_player_name(name); });
                           cell->setDetailText(editor.save().common().player_name());
                       });
    });
    if (!editor.save().available("Life Coins"))
        return page.line("Life Coins: not for this save");
    page.row("Life Coins", std::to_string(editor.save().common().life_coins()),
             [&editor](brls::DetailCell* cell) {
                 editor.askNumber("Life Coins", "0 to " + std::to_string(save::kLifeCoinsMax), 6, [&editor, cell](long coins) {
                     editor.edit([coins](EditSession& of) {
                         // Too much for the field is too much for the game, too.
                         of.set_life_coins(static_cast<int32_t>(std::clamp(coins, -1L, save::kLifeCoinsMax + 1L)));
                     });
                     cell->setDetailText(std::to_string(editor.save().common().life_coins()));
                 });
             });
}

// ---- Changes ----

// A change can take more than one line of writing, so it is no cell.
brls::View* changeLine(Editor& editor, const save::PendingChange& change)
{
    brls::Box* const line = column({wrapped(change.what, 20.0f, color.text)});
    line->setPadding(12.0f, INSET, 12.0f, INSET);
    line->setBackgroundColor(color.raised);
    line->setCornerRadius(10.0f);
    line->setHighlightCornerRadius(10.0f);
    line->setFocusable(true);
    line->registerClickAction([&editor, change](brls::View*) {
        editor.takeBack(change);
        return true;
    });
    line->addGestureRecognizer(new brls::TapGestureRecognizer(line));
    return line;
}

brls::View* changesPage(Editor& editor)
{
    auto* const page = new Page();
    brls::Box* const list = card();
    if (editor.save().pending().empty())
    {
        page->add({list});
        list->addView(text("No Changes Yet", 24.0f));
        return page;
    }
    brls::Button* const drop = button("Discard All Changes", ButtonKind::Plain, [&editor] { editor.discard(); }, 300.0f);
    drop->setMarginLeft(BETWEEN);
    page->add({row({button("Save", ButtonKind::Primary, [&editor] { editor.saveCopy(); }, 340.0f), drop}),
               spaced(18.0f, note("Your changes are saved as a new backup. After that you choose whether to use "
                                  "it in the game. The log only says which fields changed, never names or values.", 17.0f)),
               section("Your Changes"), list});
    list->addView(note("Choose one to undo it.", 17.0f));
    for (const save::PendingChange& change : editor.save().pending())
        list->addView(spaced(10.0f, changeLine(editor, change)));
    return page;
}

} // namespace

std::string o2n::ui::titleOf(const Editor& editor, Topic topic)
{
    switch (topic)
    {
        case Topic::Player:    return "Player";
        case Topic::Bag:       return "Bag";
        case Topic::Slot:      return slotTitle(editor);
        case Topic::Items:     return "Choose an Item";
        case Topic::Villagers: return "Villagers";
        case Topic::Villager:  return editor.names().villager(editor.villager);
        case Topic::Moves:     return "Moves";
        case Topic::Reactions: return "Reactions";
        case Topic::Wheels:    return "Wheels";
        case Topic::Upgrades:  return "Upgrades";
        case Topic::Catalog:   return "Catalog";
        case Topic::Collection:
            return "Collection";
        case Topic::Entries:   return EditSession::catalogue_name(editor.list);
        case Topic::Changes:   return "Changes";
        case Topic::Start:     break;
    }
    return "Save Editor";
}

int o2n::ui::sheetsOf(const Editor& editor, Topic topic)
{
    switch (topic)
    {
        case Topic::Bag:       return BAG_SHEETS;
        case Topic::Items:     return sheetsFor(itemsFound(editor).size());
        case Topic::Villagers: return sheetsFor(villagersFound(editor).size());
        case Topic::Reactions: return sheetsFor(reactionsFound(editor).size());
        case Topic::Entries:   return sheetsFor(entriesFound(editor).size());
        default:               return 1;
    }
}

Topic o2n::ui::above(const Editor& editor, Topic topic)
{
    switch (topic)
    {
        case Topic::Slot:      return Topic::Bag;
        case Topic::Items:     return slotIsEmpty(editor) ? Topic::Bag : Topic::Slot;
        case Topic::Villager:  return Topic::Villagers;
        case Topic::Reactions: return Topic::Moves;
        case Topic::Entries:   return pageOf(editor.list);
        default:               return Topic::Start;
    }
}

brls::View* o2n::ui::makeEditorPage(Editor& editor, Topic topic)
{
    if (topic == Topic::Start)
        return startPage(editor);
    if (topic == Topic::Changes)
        return changesPage(editor);
    auto* const page = new Rows(editor, topic);
    switch (topic)
    {
        case Topic::Player:    playerRows(editor, *page); break;
        case Topic::Bag:       bagRows(editor, *page); break;
        case Topic::Slot:      slotRows(editor, *page); break;
        case Topic::Items:     itemRows(editor, *page); break;
        case Topic::Villagers: villagerRows(editor, *page); break;
        case Topic::Villager:  oneVillagerRows(editor, *page); break;
        case Topic::Moves:     moveRows(editor, *page); break;
        case Topic::Reactions: reactionRows(editor, *page); break;
        case Topic::Wheels:    wheelRows(editor, *page); break;
        case Topic::Upgrades:  upgradeRows(editor, *page); break;
        case Topic::Catalog:   catalogRows(editor, *page); break;
        case Topic::Collection:
            collectionRows(editor, *page);
            break;
        default:               entryRows(editor, *page); break;
    }
    return page;
}
