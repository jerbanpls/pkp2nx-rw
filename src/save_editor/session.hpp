// PokoHexNX: one editing session over a JKSV backup, for the Settings pages
// (src/settings/save_tab.cpp). It opens the backup read-only, keeps the
// edits in memory with a list of pending changes in plain words, and writes
// them as a NEW backup next to the source (jksv_zip.hpp). The source and the
// live save are never written. No save content goes to the log.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "save_fields.hpp"
#include "tables.hpp"

namespace o2n::save
{
struct BackupFile {
    std::string path, name;
    int64_t mtime = 0;
    uint64_t size = 0;
    bool ours = false; // a copy PokoHexNX wrote ("-pokohexnx-N.zip")
};
// Every .zip in `dir`, newest first (then by name). Empty when the folder is missing.
std::vector<BackupFile> list_backups(const std::string& dir);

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

  private:
    const NameTables& n_;
};

// One open-time check that the save matches what the editor expects at its places (numbers
// only: nothing from the save but counts). A failed check turns its group off for this save.
struct LayoutCheck {
    std::string group; // a Group name ("Bag", "Catalogue", "Cooking", ...)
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
};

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

    // Edits. Each throws SaveError with a plain message when refused, and
    // records one pending line per field (back to the old value: no line).
    void set_life_coins(int32_t coins);
    void set_player_name(const std::string& name);
    void set_item(int slot, uint16_t id, int count);
    // The catalogue: counts per list, and "unlock all" as one pending line per list.
    CatalogueCount catalogue(CatalogueType t) const;
    void unlock_all(CatalogueType t);
    static const char* catalogue_name(CatalogueType t);
    // Abilities: one move, or every reaction the game lists (one pending line).
    void learn_skill(int skill);
    std::string reactions_text() const; // "28 of 100 learned"
    void learn_all_reactions();
    // Villagers: the indexes that hold one; friendship 0..max(170, current); the name talk.
    std::vector<int> villagers() const;
    static constexpr int kFriendshipMax = 170;
    void set_friendship(int villager, int value);
    void finish_name_talks(); // every villager's, one pending line

    const std::vector<PendingChange>& pending() const { return pending_; }
    // Drops every edit (the backup is read again).
    void discard();
    // The new backup's path if saved now (for the confirm dialog).
    std::string next_copy() const;
    // Writes the edits as a new backup; returns its path and clears the list.
    std::string save_copy();

  private:
    EditSession(std::string source, const NameTables& names);
    void load();
    void note(const std::string& key, const std::string& label, const std::string& before,
              const std::string& after);
    std::string item_text(uint16_t id, int count) const;
    std::string catalogue_text(CatalogueType t) const;
    void need_group(const char* group) const;

    std::string source_;
    std::string entry_; // the CMNDAT.BIN entry's name in the archive
    const NameTables& names_;
    TableFacts facts_;
    std::unique_ptr<CommonSave> common_;
    std::vector<LayoutCheck> checks_;
    std::vector<PendingChange> pending_;
    std::vector<std::string> first_; // the value before the first edit, per pending key
};
}
