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

// GameArchive.cs: the LINKDATA pair.
class GameArchive
{
  public:
    static constexpr size_t kMaxEntry = 64u << 20;
    explicit GameArchive(ArchiveSource& src);
    int entry_count() const { return int(index_.size() / 32); }
    std::vector<uint8_t> read(int index);

  private:
    ArchiveSource& src_;
    std::vector<uint8_t> index_;
    uint64_t data_size_ = 0;
};

// The table numbers of one game version (PokoHex's constants).
struct ArchiveLayout {
    int entry_count;
    bool full; // false: item names only
    int item_table, item_version, item_stride, item_name_index;
    int item_names_jp; // name tables: +language order of ItemNames (see .cpp)
    int name_shift;
    int parts, variations, sizes, models, blocks, buildings;
    int dex, recipes, cooking;
    int dex_names, habitat_names, skill_names, reaction_names, photo_names, frame_names, filter_names;
};
const ArchiveLayout* archive_layout(int entry_count);

// The languages of the game's text: jp en fr it de es zht ko zhs.
int language_index(const std::string& lang); // -1 when unknown

// The built tables. Strings are UTF-8; an empty string means "no name".
struct GameTables {
    uint32_t entry_count = 0;
    std::string language;
    std::vector<std::string> items;     // 4600
    std::vector<uint8_t> item_paint;    // 4600 (empty: version without paint)
    std::vector<uint8_t> map_parts;     // 4096 * 8 (base u16, item u16, w, h, d, editable)
    std::vector<uint8_t> map_buildings; // 128 * 6 (item, floor, roof)
    std::vector<uint16_t> dex_rows;     // 1024 (0xFFFF none)
    std::vector<uint16_t> recipes;      // 1500
    std::vector<uint16_t> cooking;      // 101
    std::vector<std::string> dex, habitats, skills, reactions, photo_ops, frames, filters;
};

// Reads every table PokoHex reads, in one language. Throws SaveError.
GameTables build_tables(ArchiveSource& src, const std::string& language);

// The pack file the editor loads (docs/pokohexnx.md): "PKHXTBL1", u32
// format version, then sections. Returns its bytes.
constexpr uint32_t kPackVersion = 1;
std::vector<uint8_t> encode_pack(const GameTables& t);
}
