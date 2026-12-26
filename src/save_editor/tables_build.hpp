// PokoHexNX: builds the editor's name and parameter tables on the console
// from the game's own files (LI_C0_R.IDX and LD_C0_R.BIN in its RomFS, which
// the user already put on the SD card). Nothing from the game ships with
// PKP2NX; the built pack stays on the user's card.
//
// Translated from PokoHex (berichan, GPL-3.0), commit 2de36512:
// PokoHex.Parsing/GameArchive.cs and the dumpers GameItemDumper,
// GamePaintDumper, GameMapDumper, GameBuildingDumper, GameCatalogueDumper,
// GameAbilityDumper, GamePhotoDumper.
//
// The table numbers depend on the game version, told apart by the archive's
// entry count. Known: 11783 (items only) and 12298 (everything). Any other
// count is refused; its numbers are not guessed.
#pragma once

#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "container.hpp" // SaveError

namespace o2n::save
{
// Where the two archive files are read from.
struct ArchiveSource {
    virtual ~ArchiveSource() = default;
    // The file's size; throws SaveError when it is missing.
    virtual uint64_t size(const std::string& name) = 0;
    virtual void read(const std::string& name, uint64_t off, uint8_t* out, size_t n) = 0;
};

// A folder holding the files (a loose RomFS on the SD card, or a dump on a PC).
class FolderSource final : public ArchiveSource
{
  public:
    explicit FolderSource(std::string folder) : folder_(std::move(folder)) {}
    ~FolderSource() override;
    uint64_t size(const std::string& name) override;
    void read(const std::string& name, uint64_t off, uint8_t* out, size_t n) override;

  private:
    std::FILE* open(const std::string& name);
    std::string folder_;
    std::string open_name_;
    std::FILE* f_ = nullptr;
};

// A packed RomFS (<romfs>.o2n-pack: "index" and data parts 0, 1, ...; see
// include/o2n/romfs.h), as scripts/sdftp.py push-romfs puts it on the card.
class PackSource final : public ArchiveSource
{
  public:
    explicit PackSource(std::string pack_folder);
    uint64_t size(const std::string& name) override;
    void read(const std::string& name, uint64_t off, uint8_t* out, size_t n) override;

  private:
    struct File {
        uint64_t offset = 0, size = 0;
        bool found = false;
    };
    File& file(const std::string& name);
    std::string folder_;
    std::vector<uint64_t> parts_;
    File idx_, ld_;
};

// The game's RomFS folder as dump discovery names it: its packed form when
// "<folder>.o2n-pack/index" exists, else the folder itself.
std::unique_ptr<ArchiveSource> open_romfs(const std::string& romfs_folder);

// GameArchive.cs: the LINKDATA pair.
class GameArchive
{
  public:
    static constexpr size_t kMaxEntry = 64u << 20;
    explicit GameArchive(ArchiveSource& src);
    int entry_count() const { return int(index_.size() / 32); }
    std::vector<uint8_t> read(int index);
    // Names what the tables are built from: changes when the game files do.
    std::string key(const std::string& language) const;

  private:
    ArchiveSource& src_;
    std::vector<uint8_t> index_;
    uint64_t data_size_ = 0;
};

// The table numbers of one game version (PokoHex's constants for 11783 and
// 12298; 12897 (game 3.0.0) found in a dump by table shape and
// checked against known item, move and Pokedex names, 2026-12-18; its
// reaction names 2026-12-26: the 71 named rows are exactly the ids that have a
// place in the reaction list, u16 +14 of the 24-byte rows of table 591).
struct ArchiveLayout {
    int entry_count;
    bool full; // false: item names only
    int item_table, item_count, item_version, item_stride, item_name_index, item_kind;
    int item_names_jp, item_name_count; // + language order (language_index)
    bool paint;     // the item paint rows are known
    bool map_moves; // the map part sizes and placement flags are known
    int parts, parts_stride, part_colors, part_patterns, variations, sizes, models, blocks, buildings;
    int dex, recipes, cooking;
    int dex_names, habitat_names, skill_names, reaction_names, photo_names, frame_names, filter_names;
    int villager_names; // its rows start at villager number 4
    int area_names;
    int reactions; // rows of the reaction names
};
const ArchiveLayout* archive_layout(int entry_count);

// The languages of the game's text: jp en fr it de es zht ko zhs.
int language_index(const std::string& lang); // -1 when unknown

// The built tables. Strings are UTF-8; an empty string means "no name".
struct GameTables {
    uint32_t entry_count = 0;
    std::string language;
    std::vector<std::string> items;     // the version's item count (4600 or 6000)
    std::vector<uint8_t> item_paint;    // one byte per item (empty: paint not known)
    std::vector<uint8_t> item_kinds;    // one byte per item, the game's own number (empty: not known)
    std::vector<uint8_t> map_parts;     // 4096 * 8 (base u16, item u16, w, h, d, editable);
                                        // w, h, d and editable 0 when map moves are not known
    std::vector<uint8_t> map_buildings; // 128 * 6 (item, floor, roof)
    std::vector<uint16_t> dex_rows;     // 1024 (0xFFFF none)
    std::vector<uint16_t> recipes;      // 1500
    std::vector<uint16_t> cooking;      // 101
    std::vector<std::string> dex, habitats, skills, reactions, photo_ops, frames, filters;
    std::vector<std::string> villagers; // by the number a save has for each
    std::vector<std::string> areas;     // by the stage number of a villager's home
};

// Reads every table PokoHex reads, in one language. Throws SaveError.
GameTables build_tables(ArchiveSource& src, const std::string& language);
GameTables build_tables(GameArchive& a, const std::string& language);

// Kinds of items (item_kinds), the same in 2.0.1 and 3.0.0.
constexpr uint8_t kKindRecipe = 15; // the item teaches a recipe, and often has the name of what it makes
// The kinds that the obtained list had in real saves (3.0.0): blocks, objects, what is worn, materials,
// food, music and tools, journals. Recipes, hints and upgrades are used up when they are picked up, and
// were never in it. Outfits (19) and hairstyles (20) are in it, but only change what the player can wear.
constexpr uint8_t kKindsListed[] = { 1, 2, 5, 6, 7, 8, 13 };

// The pack file the editor loads (docs/pokohexnx.md): "PKHXTBL1", u32
// format version, then sections. Returns its bytes.
constexpr uint32_t kPackVersion = 3;
// `key` (GameArchive::key) is stored in the pack, so a changed game rebuilds it.
std::vector<uint8_t> encode_pack(const GameTables& t, const std::string& key = "");
// The key stored in a pack's bytes; empty when they are not a pack of this format.
std::string pack_key(const std::vector<uint8_t>& pack);

// The pack of one game folder (/switch/pkp2nx/games/<folder>), built from
// the RomFS dump discovery picks there, in <game folder>/pokohex/pokohex.pack.
// Built when missing or when its key differs; written under a temporary name
// and renamed. Returns the pack's path; *rebuilt tells whether it was built.
// Throws SaveError (no RomFS, unknown version, damaged files, SD errors).
std::string ensure_pack(const std::string& game_folder, const std::string& language, bool* rebuilt = nullptr);
}
