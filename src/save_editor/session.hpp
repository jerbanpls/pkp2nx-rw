// PokoHexNX: one editing session over a JKSV backup, for the Settings pages
// (src/settings/save_tab.cpp). It opens the backup read-only, keeps the
// edits in memory with a list of pending changes in plain words, and writes
// them as a NEW backup next to the source (jksv_zip.hpp). The source and the
// live save are never written. No save content goes to the log.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "save_fields.hpp"
#include "tables.hpp"

namespace o2n::save
{
// GameFacts from the name pack (tables.hpp): unknown facts while it is not loaded.
class TableFacts final : public GameFacts
{
  public:
    explicit TableFacts(const NameTables& n) : n_(n) {}
    bool loaded() const override { return n_.loaded(); }
    uint8_t paint(uint16_t item) const override;
    bool item_named(uint16_t item) const override;
    bool reaction_named(int index) const override;
    uint16_t dex_row(int index) const override;
    bool dex_named(int index) const override;
    bool habitat_named(int index) const override;
    uint16_t recipe_item(int index) const override;
    const std::vector<uint16_t>& cooking() const override { return n_.tables().cooking; }
    bool photo_op_named(int index) const override;
    bool frame_named(int index) const override;
    bool filter_named(int index) const override;
    bool item_listed(int item) const override;

  private:
    const NameTables& n_;
};

// One open-time check that the save matches what the editor expects at its places (numbers
// only: nothing from the save but counts). A failed check turns its group off for this save.
struct LayoutCheck {
    std::string group; // a Group name ("Bag", "Catalog", "Cooking", ...)
    bool ok;
    std::string detail; // "bag items not marked obtained: 0"
};
// Runs every check the save's version has places for.
std::vector<LayoutCheck> check_layout(const CommonSave& save, const GameFacts& facts);

struct CatalogueCount {
    int total = 0, partial = 0, full = 0;
};

struct PendingChange {
    std::string key;  // one per field ("coins", "name", "bag 12")
    std::string what; // "Life Coins: 1200 -> 5000"
    std::string label, first;         // "Life Coins", and its value before the first change
    std::function<std::string()> now; // its value now
};

// What the player gets in the story and keeps, apart from the moves.
enum class Upgrade { Jump, Strength, Waterfall, HandyBag, Painting, PaintAreas, Patterns };

class EditSession
{
  public:
    // Reads G00/CMNDAT.BIN of the backup (throws SaveError when the backup
    // is damaged or its save version is unknown). `names` must outlive it.
    static std::unique_ptr<EditSession> open(const std::string& backup, const NameTables& names);

    const std::string& source() const { return source_; }
    const CommonSave& common() const { return *common_; }
    const NameTables& names() const { return names_; }

    // Which editors this save version has (false: "not confirmed for this game version").
    struct Group {
        const char* name;
        bool available;
    };
    std::vector<Group> groups() const;
    bool available(const char* group) const;
    const std::vector<LayoutCheck>& checks() const { return checks_; }

    // Edits. Each throws SaveError with a plain message when refused, and then leaves the save as it
    // was. There is one pending line per field (back to the old value: no line), and each edit is one
    // step that undo() and drop() can take back.
    void set_life_coins(int32_t coins);
    void set_player_name(const std::string& name);
    // Refuses a number the game has no item for: one without a name, or without a name pack
    // one behind the save's list of items. What is in the slot already may stay.
    void need_item(int slot, long id);
    void set_item(int slot, uint16_t id, int count);
    // Moves an item to another slot; what is there comes back.
    void swap_slots(int from, int to);
    // The paint of the item in a slot, for one that can be painted. A pattern takes the place of the
    // first color. The colors have PokoHex's names; the patterns have none.
    void set_paint(int slot, const ItemPaint& paint);
    static std::string color_name(int color); // 0: "Default"
    static std::string pattern_name(int pattern); // 0: "None"
    // The catalogue: counts per list, and "unlock all" as one pending line per list.
    CatalogueCount catalogue(CatalogueType t) const;
    void unlock_all(CatalogueType t);
    static const char* catalogue_name(CatalogueType t);
    static const char* catalogue_group(CatalogueType t); // for available()
    // Abilities: one move or reaction, or every one the game lists (one pending line).
    void learn_skill(int skill);
    std::string skills_text() const; // "7 of 10 learned"
    void learn_all_skills();
    void learn_reaction(int reaction);
    std::string reactions_text() const; // "28 of 71 learned"
    void learn_all_reactions();
    // The wheels (8 move slots, 24 reaction slots; 0 / empty is allowed). A move or reaction already
    // on the wheel swaps places. One pending line per wheel.
    static constexpr int kSkillWheelSlots = 8, kReactionWheelSlots = 24;
    uint8_t skill_wheel(int slot) const;
    uint8_t reaction_wheel(int slot) const;
    void set_skill_wheel(int slot, int skill);
    void set_reaction_wheel(int slot, int reaction);
    std::string wheel_name(bool reactions, int id) const; // "empty" for 0
    // Dive, Liquid absorption and the food boosts (each needs its move first; the library says which).
    bool dive_unlocked() const;
    bool liquid_absorption_unlocked() const;
    bool food_boost_unlocked(int skill) const;
    bool can_unlock_food_boost(int skill) const;
    void unlock_dive();
    void unlock_liquid_absorption();
    void unlock_food_boost(int skill);
    // Upgrades: the steps of the bag and of the PP (0 to kUpgradeSteps, never down), and those that are
    // there or not. upgrade_needs() is empty when it can be had now.
    void set_bag_step(int step);
    void set_pp_step(int step);
    static const char* upgrade_name(Upgrade u);
    bool upgrade_unlocked(Upgrade u) const;
    std::string upgrade_needs(Upgrade u) const;
    void unlock_upgrade(Upgrade u);
    // One catalogue entry (ids are the game's; names come from the tables). `partial` marks it seen /
    // found only (Pokedex and Habitats).
    std::vector<int> catalogue_entries(CatalogueType t) const; // the ids the game lists
    std::string entry_name(CatalogueType t, int id) const;
    std::string entry_state(CatalogueType t, int id) const; // "not yet", "seen", "registered", ...
    bool can_unlock_entry(CatalogueType t, int id, bool partial = false) const;
    void unlock_entry(CatalogueType t, int id, bool partial = false);
    // Villagers: the indexes that hold one; friendship 0..max(170, current); the name talk.
    std::vector<int> villagers() const;
    static constexpr int kFriendshipMax = 170;
    void set_friendship(int villager, int value);
    std::string friendships_text() const; // "12 of 82 at 170"
    void max_friendships();               // every villager's, one pending line
    void finish_name_talk(int villager);
    std::string name_talks_text() const; // "12 of 82 done"
    void finish_name_talks(); // every villager's, one pending line

    const std::vector<PendingChange>& pending() const { return pending_; }
    // Takes back the last edit, whatever it was; returns the name of its field.
    bool can_undo() const { return !steps_.empty(); }
    std::string undo();
    // Takes back every edit of one pending line. What was only possible with it goes, too: the other
    // lines that are gone or different after it. goes_with() tells them without changing anything.
    std::vector<std::string> drop(const std::string& key);
    std::vector<std::string> goes_with(const std::string& key);
    // Takes back every edit since the backup was opened or saved.
    void discard();
    // Writes the edits as a new backup; returns its path and clears the list. Later edits begin there.
    std::string save_copy();

  private:
    EditSession(std::string source, const NameTables& names);
    void load();
    // An edit is kept as what it does, and taken back by doing the others again on the save as it was.
    struct Step {
        std::function<void()> act;
        std::vector<std::string> keys; // the lines it changed
        std::string label;             // of the first of them
    };
    void change(std::function<void()> act);
    // For the inside of an edit, before it changes a field: the field's line.
    void watch(const std::string& key, const std::string& label, std::function<std::string()> now);
    void run(Step& step);
    void do_again();
    void refresh_lines();
    std::string slot_text(int slot) const; // "Chair x1 (Red / Blue)"
    void watch_slot(int slot);
    void need_open_slot(int slot) const;
    void raise_step(int first_flag, int step);
    std::string catalogue_text(CatalogueType t) const;
    std::string wheel_text(bool reactions) const;
    void watch_wheels();
    void need_group(const char* group) const;
    void need_villager(int villager) const;

    std::string source_;
    std::string entry_; // the CMNDAT.BIN entry's name in the archive
    const NameTables& names_;
    TableFacts facts_;
    std::unique_ptr<CommonSave> common_;
    std::vector<LayoutCheck> checks_;
    std::vector<PendingChange> pending_;
    std::vector<uint8_t> base_; // the save's data without the steps
    std::vector<Step> steps_;
    std::vector<std::pair<std::string, std::string>> watched_; // of the step that runs: key, value before
};
}
