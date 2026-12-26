// PokoHexNX: the fields of the common save (G00/CMNDAT.BIN) and the photo
// save (G00/SCSHDAT.BIN): player name, Life Coins, bag (with the obtained
// table and paint), villagers, abilities, function flags, catalogue, photo
// ops and photo styles.
//
// Translated from PokoHex (berichan, GPL-3.0), commit 2de36512:
// PokoHex.Core/Save/SaveFile.cs, SaveLayout.cs, PhotoOps.cs, ScreenshotSave.cs
// and PokoHex.Core/Structures/*.cs (Item, ItemPaint, Villager, VillagerHome,
// PlayerAbilities, Skill, Reaction, FunctionFlags, Catalogue, PhotoHistory,
// PhotoStyleHistory, PhotoEntry).
//
// Offsets are per layout version. A field whose offset is 0 for a version is
// not available there: reading or writing it throws SaveError. 3.0.0 fields
// stay at 0 until the developer's before and after backups prove them
// (PKP2NX-SAVE-02 S10).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "container.hpp"

namespace o2n::save
{
// Facts from the game's own tables, which PokoHexNX builds on the console
// from the user's game files (tables.hpp). Each answers false or 0 when the
// tables are missing, which keeps the editors that need them off.
struct GameFacts {
    virtual ~GameFacts() = default;
    virtual bool loaded() const = 0;
    // The paint byte of an item (bits 0-1: colour count, bit 2: patterns).
    virtual uint8_t paint(uint16_t item) const = 0;
    virtual bool item_named(uint16_t item) const = 0;
    virtual bool reaction_named(int index) const = 0;
    // The dex table's row for an entry (0xFFFF: none), the habitat names, the
    // recipe -> item table and the cooking variant -> item table.
    virtual uint16_t dex_row(int index) const = 0;
    virtual bool dex_named(int index) const = 0;
    virtual bool habitat_named(int index) const = 0;
    virtual uint16_t recipe_item(int index) const = 0;
    virtual const std::vector<uint16_t>& cooking() const = 0;
    virtual bool photo_op_named(int index) const = 0;
    virtual bool frame_named(int index) const = 0;
    virtual bool filter_named(int index) const = 0;
    // An item with a name that the game's list of items can have.
    virtual bool item_listed(int item) const = 0;
};

// No tables: every fact unknown.
struct NoFacts final : GameFacts {
    bool loaded() const override { return false; }
    uint8_t paint(uint16_t) const override { return 0; }
    bool item_named(uint16_t) const override { return false; }
    bool reaction_named(int) const override { return false; }
    uint16_t dex_row(int) const override { return 0xFFFF; }
    bool dex_named(int) const override { return false; }
    bool habitat_named(int) const override { return false; }
    uint16_t recipe_item(int) const override { return 0; }
    const std::vector<uint16_t>& cooking() const override
    {
        static const std::vector<uint16_t> none;
        return none;
    }
    bool photo_op_named(int) const override { return false; }
    bool frame_named(int) const override { return false; }
    bool filter_named(int) const override { return false; }
    bool item_listed(int) const override { return false; }
};

struct Layout {
    uint32_t version;
    const char* label;
    const char* game; // the build ID of the game's main program that writes it, "": not known
    size_t data_size;
    size_t name, inventory; // 0: not available
    int villager_count;
    size_t villager_home, abilities, flags, coins, photo_history;
    size_t pokedex, habitat, recipe, cooking, obtained;
    int obtained_count; // bytes of the obtained list, one per item id
    int paint_patterns; // paint patterns of the version; 0: its item paint is not known
    int reactions = 128; // reaction bytes in the abilities block (3.0.0: 255)
};
// The layout of a common save version; nullptr when unknown.
const Layout* layout_for(uint32_t version);
// The one of the game with this build ID; nullptr when unknown.
const Layout* layout_of_game(const std::string& build);
const std::vector<Layout>& layouts();

constexpr int kNameSize = 25, kNameCount = 9;
constexpr int kInventoryCount = 130, kMainInventoryCount = 120;
constexpr int kItemSize = 5;
constexpr uint32_t kItemIdMask = 0x1FFF;
constexpr int kVillagerSize = 374, kVillagerHomeSize = 21;
constexpr int kSkillCount = 64, kSkillSize = 8, kSkillWheel = 8, kReactionCount = 128,
              kReactionWheel = 24;
constexpr int kAbilitiesSize = kSkillCount * kSkillSize + kSkillWheel + kReactionCount + kReactionWheel * 2;
// The abilities block of a version (its reaction count differs).
inline size_t abilities_size(const Layout& l)
{
    return size_t(kSkillCount * kSkillSize + kSkillWheel + l.reactions + kReactionWheel * 2);
}
constexpr int kFlagCount = 250, kFlagsSize = 32;
// Flags of what the player gets in the story. The names are PokoHex's (FunctionFlagInfo.cs); Strength and
// Waterfall were tried in the game (3.0.0, 2026-12-23). A larger bag or more PP has the flags of the
// smaller steps, too.
constexpr int kFlagWaterfall = 58, kFlagStrength = 59, kFlagBagSize = 63, kFlagPatterns = 77,
              kFlagPaintAreas = 78, kFlagPainting = 79, kFlagJump = 82, kFlagMaxPp = 102, kFlagHandyBag = 107;
constexpr int kBagSizes[] = { 20, 30, 60, 90, 120 }; // the slots at each step
constexpr int kUpgradeSteps = 4;                     // of the bag and of the PP
constexpr int kPokedexCount = 1024, kHabitatCount = 512, kHabitatSize = 12, kRecipeCount = 1500,
              kRecipeSize = 6, kCookingCount = 101;
constexpr int kPhotoHistorySize = 128, kFrameCount = 64, kFilterCount = 16;
constexpr int kPaintColors = 18;
constexpr uint8_t kObtained = 0x43; // what the game puts in the obtained list for a new item
// The game's own limits: one for every item, and the one its Life Coins setter keeps to.
constexpr int kStackMax = 99;
constexpr int32_t kLifeCoinsMax = 999999;

struct ItemPaint {
    uint16_t color1 = 0, color2 = 0, color3 = 0, pattern = 0;
    bool operator==(const ItemPaint& o) const
    {
        return color1 == o.color1 && color2 == o.color2 && color3 == o.color3 && pattern == o.pattern;
    }
};

// One bag slot (5 bytes) over the save's data; `obtained` is the save's
// obtained table of `obtained_count` bytes (nullptr when the layout has none).
class ItemSlot
{
  public:
    ItemSlot(uint8_t* raw, uint8_t* obtained, int obtained_count, int paint_patterns, const GameFacts& facts)
        : raw_(raw), obtained_(obtained), obtained_count_(obtained_count), paint_patterns_(paint_patterns),
          facts_(facts)
    {
    }
    uint32_t raw_value() const;
    void set_raw_value(uint32_t v); // also registers a new item as obtained
    uint16_t id() const { return uint16_t(raw_value() & kItemIdMask); }
    void set_id(uint16_t id);
    uint8_t count() const { return raw_[4]; }
    void set_count(uint8_t c) { raw_[4] = c; }
    bool empty() const { return id() == 0; }
    // An item and count; 0 for either clears the slot. Another item drops
    // the old item's variant and placement bits. A stack above kStackMax may only stay as it is.
    void set(uint16_t id, int count);
    void swap_with(ItemSlot& other); // with paint and all
    int paint_count() const;
    bool allows_pattern() const;
    ItemPaint paint() const;
    void set_paint(const ItemPaint& p);

  private:
    uint8_t* raw_;
    uint8_t* obtained_;
    int obtained_count_;
    int paint_patterns_;
    const GameFacts& facts_;
};

// The last three are the collection: photo frames and filters, and every item that was ever obtained.
enum class CatalogueType { Pokedex, Habitats, Crafting, Cooking, Frames, Filters, Items };

class CommonSave
{
  public:
    // Opens a common save of a known version (throws SaveError otherwise).
    static CommonSave open(const uint8_t* file, size_t size, const GameFacts& facts);

    const Layout& layout() const { return *layout_; }
    Container& container() { return c_; }
    std::vector<uint8_t>& data() { return c_.data(); }
    bool edited() const { return c_.edited(); }
    std::vector<uint8_t> write() const { return c_.write(); }

    // Each field group: whether this version has it.
    bool has_coins() const { return layout_->coins != 0; }
    bool has_villagers() const { return layout_->villager_count != 0; }
    bool has_abilities() const { return layout_->abilities != 0 && layout_->flags != 0; }
    bool has_flags() const { return layout_->flags != 0; }
    bool has_catalogue() const { return layout_->pokedex != 0; }
    bool has_photo_history() const { return layout_->photo_history != 0; }

    std::string player_name() const;
    void set_player_name(const std::string& name);
    int32_t life_coins() const;
    void set_life_coins(int32_t coins);

    ItemSlot item(int slot);

    // Villagers (records from the start of the data, homes at villager_home).
    int villager_count() const { return layout_->villager_count; }
    bool villager_empty(int i) const;
    uint16_t friendship(int i) const;
    void set_friendship(int i, uint16_t v);
    uint16_t thank_points(int i) const;
    uint8_t present_level(int i) const;
    bool waiting_for_present(int i) const;
    bool name_conversation_done(int i) const;
    void set_name_conversation_done(int i, bool v);
    struct Home {
        uint8_t type, stage;
        uint16_t unique_id;
        int16_t x, y, z;
        bool given() const { return type != 0; }
    };
    Home villager_home(int i) const;

    // Function flags 1..249.
    bool flag(int index) const;
    void set_flag(int index, bool value);
    // How many of the bag's kMainInventoryCount slots the player can use: the first ones. All where
    // the flags of the larger bags are not known.
    int bag_open() const { return has_flags() ? kBagSizes[upgrade_step(kFlagBagSize)] : kMainInventoryCount; }
    // 0 to kUpgradeSteps, by the largest that was received: kFlagBagSize or kFlagMaxPp.
    int upgrade_step(int first_flag) const;
    // The handy bag is the last ten slots (kMainInventoryCount and up).
    bool handy_bag_open() const { return !has_flags() || flag(kFlagHandyBag); }
    bool slot_open(int slot) const
    {
        return slot >= kMainInventoryCount ? slot < kInventoryCount && handy_bag_open() : slot >= 0 && slot < bag_open();
    }

    // Abilities: skills 0..63, reactions 0..127, the wheels.
    static bool skill_public(int i) { return (i >= 1 && i <= 6) || (i >= 10 && i <= 13); }
    static bool skill_on_wheel(int i) { return (i >= 1 && i <= 6) || i == 12 || i == 13; }
    static bool has_food_boost(int i) { return i == 1 || i == 3 || i == 4 || i == 5 || i == 10; }
    bool reaction_public(int i) const;
    uint32_t skill_uses(int i) const;
    bool skill_bit(int i) const;    // the skill's own learned bit
    bool skill_learned(int i) const; // as the game counts it (Surf and Glide need their flags)
    void learn_skill(int i);
    bool reaction_learned(int i) const;
    void learn_reaction(int i);
    uint8_t skill_slot(int slot) const;
    void set_skill_slot(int slot, uint8_t skill);
    uint8_t reaction_slot(int slot) const;
    void set_reaction_slot(int slot, uint8_t reaction);
    bool dive_unlocked() const;
    void unlock_dive();
    bool liquid_absorption_unlocked() const;
    void unlock_liquid_absorption();
    bool food_boost_unlocked(int i) const;
    bool can_unlock_food_boost(int i) const;
    void unlock_food_boost(int i);

    // Catalogue: state 0 (none), 1 (seen / discovered), 2 (registered /
    // built / learned / known / unlocked / obtained). The ids of a list end before catalogue_end().
    int catalogue_end(CatalogueType t) const;
    bool catalogue_public(CatalogueType t, int i) const;
    std::vector<int> cooking_variants(int item) const;
    int catalogue_state(CatalogueType t, int i) const;
    bool can_unlock(CatalogueType t, int i, bool partial = false) const;
    void unlock(CatalogueType t, int i, bool partial = false);
    bool unlock_all(CatalogueType t); // whether anything was left to unlock

    // Photo history (1..127 completed) and styles (frames 0..63, filters 0..15).
    bool photo_completed(int i) const;
    void set_photo_completed(int i, bool v);
    bool style_unlocked(int i, bool filter) const;

  private:
    CommonSave(Container c, const Layout* l, const GameFacts& f) : c_(std::move(c)), layout_(l), facts_(&f) {}
    uint8_t* at(size_t off, size_t n);
    const uint8_t* at(size_t off, size_t n) const;
    void need(size_t off, const char* what) const;
    size_t name_offset() const;
    std::string read_name(size_t off) const;
    uint8_t* abil();
    const uint8_t* abil() const;
    uint8_t* flags_bytes();
    const uint8_t* flags_bytes() const;

    // The byte of a frame or filter, behind those of the photo ops.
    size_t style_at(int i, bool filter) const
    {
        return layout_->photo_history + kPhotoHistorySize + (filter ? kFrameCount : 0) + size_t(i);
    }
    void unlock_ids(CatalogueType t, const std::vector<int>& ids, bool partial);

    Container c_;
    const Layout* layout_;
    const GameFacts* facts_;
};

// The photo save (SCSHDAT.BIN): 187 entries of 26 bytes and a JPEG pool.
class PhotoSave
{
  public:
    static constexpr uint32_t kVersion = 0x04000006;
    static constexpr size_t kDataSize = 0x2DE7603;
    static constexpr int kSlots = 187, kEntrySize = 26, kImageSize = 256000;
    static PhotoSave open(const uint8_t* file, size_t size);

    Container& container() { return c_; }
    bool edited() const { return c_.edited(); }
    std::vector<uint8_t> write() const { return c_.write(); }

    bool entry_empty(int i) const;
    uint64_t entry_slot(int i) const;
    uint32_t entry_op(int i) const;
    uint8_t entry_kind(int i) const;
    bool entry_resettable(int i) const;
    std::vector<uint8_t> entry_bytes(int i) const;
    void set_entry(int i, const std::vector<uint8_t>& bytes);
    // The JPEG of an entry, or empty when it has none or it is not a JPEG.
    std::vector<uint8_t> image(int i) const;

  private:
    explicit PhotoSave(Container c) : c_(std::move(c)) {}
    Container c_;
};

// Photo ops over both files: resetting one clears its photo entries and its
// completed bit together; each reset is one undoable step.
class PhotoOps
{
  public:
    PhotoOps(CommonSave& common, PhotoSave& photos, const GameFacts& facts)
        : common_(common), photos_(photos), facts_(facts)
    {
    }
    std::vector<int> photos_of(int op) const;
    std::string reset_error(int op) const; // empty: can be reset
    bool can_reset(int op) const;
    void reset(int op);
    bool can_undo() const { return !undo_.empty(); }
    bool can_redo() const { return !redo_.empty(); }
    void undo();
    void redo();

  private:
    struct Edit {
        int op;
        bool completed;
        std::vector<std::pair<int, std::vector<uint8_t>>> entries;
    };
    void apply(const Edit& e, bool restore);
    CommonSave& common_;
    PhotoSave& photos_;
    const GameFacts& facts_;
    std::vector<Edit> undo_, redo_;
};
}
