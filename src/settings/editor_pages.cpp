// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The save editor's pages: a start page of tiles, and one page for each topic.

#include "editor.hpp"

#include <algorithm>
#include <cctype>
#include <tuple>
#include <utility>

using namespace o2n::ui;
namespace save = o2n::save;
using save::CatalogueType;
using save::EditSession;

namespace
{

constexpr int ON_A_SHEET = 40;
constexpr CatalogueType LISTS[] = {CatalogueType::Pokedex, CatalogueType::Habitats,
                                   CatalogueType::Crafting, CatalogueType::Cooking};

std::string outOf(int part, int whole) { return std::to_string(part) + " of " + std::to_string(whole); }

std::string lower(std::string words)
{
    for (char& c : words)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return words;
}

// ---- What the save says ----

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

template <class Test>
std::vector<int> movesThat(Test test)
{
    std::vector<int> all;
    for (int i = 1; i < save::kSkillCount; ++i)
        if (test(i))
            all.push_back(i);
    return all;
}

std::string movesLearned(const Editor& editor)
{
    const std::vector<int> moves = movesThat(save::CommonSave::skill_public);
    const auto learned           = std::count_if(moves.begin(), moves.end(), [&editor](int i) {
        return editor.save().common().skill_learned(i);
    });
    return outOf(static_cast<int>(learned), static_cast<int>(moves.size())) + " learned";
}

std::string progress(const Editor& editor, CatalogueType list)
{
    const save::CatalogueCount count = editor.save().catalogue(list);
    const char* const done           = list == CatalogueType::Pokedex    ? " registered"
                                       : list == CatalogueType::Habitats ? " built"
                                       : list == CatalogueType::Crafting ? " learned"
                                                                         : " cooked";
    return outOf(count.full, count.total) + done;
}

// By name, those with the words searched for in it. Items without a name are none, and what the
// game itself calls ??? is not offered.
std::vector<int> itemsFound(const Editor& editor)
{
    const std::vector<std::string>& all = editor.names().tables().items;
    const std::string wanted            = lower(editor.wanted);
    std::vector<std::pair<std::string, int>> found;
    for (size_t i = 1; i < all.size(); ++i)
        if (all[i].find_first_not_of('?') != std::string::npos)
            if (std::string name = lower(all[i]); name.find(wanted) != std::string::npos)
                found.emplace_back(std::move(name), static_cast<int>(i));
    std::sort(found.begin(), found.end());
    std::vector<int> ids;
    for (const auto& [name, id] : found)
        ids.push_back(id);
    return ids;
}

// The part of a long list that is on the page now.
std::vector<int> onSheet(const Editor& editor, const std::vector<int>& all)
{
    const size_t from = std::min(all.size(), static_cast<size_t>(editor.sheet) * ON_A_SHEET);
    const size_t to   = std::min(all.size(), from + ON_A_SHEET);
    return {all.begin() + static_cast<long>(from), all.begin() + static_cast<long>(to)};
}

// ---- A page of rows ----

// It opens on the row that was chosen last.
class Rows : public Page
{
  public:
    using Press = std::function<void(brls::DetailCell*)>;

    Rows(Editor& of, Topic is) : editor(of), topic(is) {}

    void part(const std::string& title, const std::string& about = "")
    {
        if (!title.empty())
            add({section(title)});
        add({box = card()});
        if (about.empty())
            return;
        brls::Label* const words = note(about, 17.0f);
        words->setMarginBottom(14.0f); // the frame of a chosen row needs room
        box->addView(words);
    }

    void line(const std::string& words) { box->addView(spaced(8.0f, note(words, 17.0f))); }

    brls::DetailCell* row(const std::string& name, const std::string& value, Press press)
    {
        auto* const cell = new brls::DetailCell();
        const int number = static_cast<int>(rows.size());
        cell->setText(name);
        cell->setDetailText(value);
        cell->registerClickAction([this, cell, number, press = std::move(press)](brls::View*) {
            editor.place[topic] = number;
            press(cell);
            return true;
        });
        box->addView(cell);
        rows.push_back(cell);
        return cell;
    }

    brls::View* getDefaultFocus() override
    {
        const auto last = editor.place.find(topic);
        if (last == editor.place.end() || last->second >= static_cast<int>(rows.size()))
            return Page::getDefaultFocus();
        return rows[static_cast<size_t>(last->second)];
    }

  private:
    Editor& editor;
    const Topic topic;
    brls::Box* box = nullptr;
    std::vector<brls::View*> rows;
};

// ---- The start ----

Tile* topicTile(Editor& editor, Topic topic, Mark mark, const char* group, const std::string& below)
{
    const bool there = editor.save().available(group);
    return smallTile(mark, titleOf(topic), there ? below : "Not for this save", color.quiet,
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

    const auto both = [&editor](Topic left, Mark leftMark, const char* leftGroup, const std::string& leftSays,
                                Topic right, Mark rightMark, const char* rightGroup,
                                const std::string& rightSays) {
        Tile* const one   = topicTile(editor, left, leftMark, leftGroup, leftSays);
        Tile* const other = topicTile(editor, right, rightMark, rightGroup, rightSays);
        other->setMarginLeft(BETWEEN);
        brls::Box* const line = row({one, other});
        line->setAlignItems(brls::AlignItems::STRETCH);
        line->setGrow(1.0f);
        line->setHeight(0.0f);
        if (editor.place[Topic::Start] == static_cast<int>(right))
            line->setDefaultFocusedIndex(1);
        return line;
    };
    // Only what this save has is asked for.
    const auto says = [&save](const char* group, const std::function<std::string()>& words) {
        return save.available(group) ? words() : std::string();
    };
    brls::Box* const topics = column({
        both(Topic::Player, Mark::Person, "Player Name", "Name, Life Coins", Topic::Bag, Mark::Bag, "Bag",
             says("Bag", [&editor] {
                 const int open = editor.save().common().bag_open();
                 return outOf(open - static_cast<int>(freeSlots(editor).size()), open) + " slots used";
             })),
        spaced(BETWEEN, both(Topic::Villagers, Mark::House, "Villagers",
                             says("Villagers", [&save] {
                                 return std::to_string(save.villagers().size()) + " moved in";
                             }),
                             Topic::Moves, Mark::Bolt, "Abilities",
                             says("Abilities", [&editor] { return movesLearned(editor); }))),
        spaced(BETWEEN, both(Topic::Wheels, Mark::Wheel, "Abilities", "Moves, reactions", Topic::Catalog,
                             Mark::Book, "Catalog", "Unlock entries")),
    });
    topics->setGrow(1.5f);
    topics->setWidth(0.0f);
    topics->setMarginLeft(BETWEEN);

    brls::Box* const all = row({big, topics});
    all->setAlignItems(brls::AlignItems::STRETCH);
    all->setGrow(1.0f);
    // On the topic that was open last.
    all->setDefaultFocusedIndex(1);
    switch (static_cast<Topic>(editor.place[Topic::Start]))
    {
        case Topic::Villagers:
        case Topic::Moves:     topics->setDefaultFocusedIndex(1); break;
        case Topic::Wheels:
        case Topic::Catalog:   topics->setDefaultFocusedIndex(2); break;
        default:               break;
    }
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

// ---- Bag ----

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
    editor.sheet = 0;
    editor.wanted.clear();
    editor.place.erase(Topic::Items);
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

void bagRows(Editor& editor, Rows& page)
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

void itemRows(Editor& editor, Rows& page)
{
    page.part("");
    page.row("Search", editor.wanted.empty() ? "All items" : editor.wanted, [&editor](brls::DetailCell*) {
        editor.askText("Search", "A part of the name. Empty shows all items", 32, editor.wanted,
                       [&editor](const std::string& words) {
                           editor.wanted = words;
                           editor.sheet  = 0;
                           editor.again();
                       });
    });
    page.row("Enter an Item Number", "", [&editor](brls::DetailCell*) { askItemNumber(editor); });

    const std::vector<int> found = itemsFound(editor);
    const int sheets             = sheetsOf(editor, Topic::Items);
    page.part(sheets > 1 ? "Items, Page " + outOf(editor.sheet + 1, sheets) : "Items");
    for (const int id : onSheet(editor, found))
        page.row(editor.names().item(id), "No. " + std::to_string(id),
                 [&editor, id](brls::DetailCell*) { askHowMany(editor, id); });
    if (found.empty())
        page.line("No item has this in its name");
}

// ---- Villagers ----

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

void villagerRows(Editor& editor, Rows& page)
{
    std::vector<int> all = editor.save().villagers();
    std::stable_sort(all.begin(), all.end(), [&editor](int a, int b) {
        return editor.names().villager(a) < editor.names().villager(b);
    });
    const auto talked = [&editor, all] {
        const auto done = std::count_if(all.begin(), all.end(), [&editor](int i) {
            return editor.save().common().name_conversation_done(i);
        });
        return outOf(static_cast<int>(done), static_cast<int>(all.size())) + " done";
    };
    page.part("");
    page.row("Finish All Talks About Their Names", talked(), [&editor, talked](brls::DetailCell* cell) {
        editor.edit([](EditSession& of) { of.finish_name_talks(); });
        cell->setDetailText(talked());
    });
    page.part("Friendship");
    for (const int i : all)
        page.row(editor.names().villager(i), friendshipOf(editor, i),
                 [&editor, i](brls::DetailCell* cell) { askFriendship(editor, i, cell); });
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

void moveRows(Editor& editor, Rows& page)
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

void wheelRows(Editor& editor, Rows& page)
{
    page.part("Move Wheel", "What is on the wheel already changes places with what you choose.");
    for (int i = 0; i < EditSession::kSkillWheelSlots; ++i)
        wheelRow(editor, page, false, i);
    page.part("Reaction Wheel", "Only learned reactions can be chosen. Learn them on the Moves page.");
    for (int i = 0; i < EditSession::kReactionWheelSlots; ++i)
        wheelRow(editor, page, true, i);
}

// ---- Catalog ----

void catalogRows(Editor& editor, Rows& page)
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
                         editor.sheet   = 0;
                         editor.halfway = false;
                         editor.place.erase(Topic::Entries);
                         editor.open(Topic::Entries);
                     });
}

void entryRows(Editor& editor, Rows& page)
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
    page.row("Take Back the Last Unlock", editor.save().can_undo_unlock() ? "" : "Nothing to take back",
             [&editor](brls::DetailCell*) {
                 if (!editor.save().can_undo_unlock())
                     return toast("Nothing to take back");
                 if (editor.edit([](EditSession& of) { of.undo_unlock(); }))
                     editor.again();
             });

    const int sheets = sheetsOf(editor, Topic::Entries);
    page.part(sheets > 1 ? "Entries, Page " + outOf(editor.sheet + 1, sheets) : "Entries");
    for (const int id : onSheet(editor, editor.save().catalogue_entries(list)))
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

// ---- Changes ----

brls::View* changesPage(Editor& editor)
{
    auto* const page = new Page();
    brls::Box* const list = card();
    for (const save::PendingChange& change : editor.save().pending())
        list->addView(spaced(list->getChildren().empty() ? 0.0f : 10.0f, wrapped(change.what, 20.0f, color.text)));
    if (editor.save().pending().empty())
        list->addView(text("No Changes Yet", 24.0f));
    page->add({list});
    if (editor.save().pending().empty())
        return page;
    brls::Button* const drop = button("Discard All Changes", ButtonKind::Plain, [&editor] { editor.discard(); }, 300.0f);
    drop->setMarginLeft(BETWEEN);
    page->add({spaced(20.0f, row({button("Save", ButtonKind::Primary,
                                         [&editor] { editor.saveCopy(); }, 340.0f), drop})),
               spaced(18.0f, note("Your changes are saved as a new backup. After that you choose whether to use "
                                  "it in the game. The log only says which fields changed, never names or values.", 17.0f))});
    return page;
}

} // namespace

const char* o2n::ui::titleOf(Topic topic)
{
    switch (topic)
    {
        case Topic::Player:    return "Player";
        case Topic::Bag:       return "Bag";
        case Topic::Items:     return "Choose an Item";
        case Topic::Villagers: return "Villagers";
        case Topic::Moves:     return "Moves";
        case Topic::Wheels:    return "Wheels";
        case Topic::Catalog:
        case Topic::Entries:   return "Catalog";
        case Topic::Changes:   return "Changes";
        case Topic::Start:     break;
    }
    return "Save Editor";
}

int o2n::ui::sheetsOf(const Editor& editor, Topic topic)
{
    const size_t count = topic == Topic::Items     ? itemsFound(editor).size()
                         : topic == Topic::Entries ? editor.save().catalogue_entries(editor.list).size()
                                                   : 0;
    return std::max(1, static_cast<int>((count + ON_A_SHEET - 1) / ON_A_SHEET));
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
        case Topic::Items:     itemRows(editor, *page); break;
        case Topic::Villagers: villagerRows(editor, *page); break;
        case Topic::Moves:     moveRows(editor, *page); break;
        case Topic::Wheels:    wheelRows(editor, *page); break;
        case Topic::Catalog:   catalogRows(editor, *page); break;
        default:               entryRows(editor, *page); break;
    }
    return page;
}
