// PokoHexNX: loads the name pack that tables_build.* writes on the console
// (docs/pokohexnx.md, "Pack format"). Never throws: a missing, damaged or
// other-version pack leaves the names empty, and every lookup then gives a
// numeric name ("Item 1234"), so the editors keep working without names.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "tables_build.hpp" // GameTables, kPackVersion

namespace o2n::save
{
// Limits a pack must stay inside; anything bigger is refused as damaged.
constexpr size_t kMaxPackBytes = 16u << 20;
constexpr uint32_t kMaxPackStrings = 65536;
constexpr size_t kMaxPackString = 1024;

// Parses a pack's bytes into `out`. On failure returns false, leaves `out`
// empty and says why in *why (plain words, for the log and the editor).
bool decode_pack(const std::vector<uint8_t>& pack, GameTables& out, std::string* key = nullptr,
                 std::string* why = nullptr);

class NameTables
{
  public:
    // Empty: every lookup is numeric.
    NameTables() = default;
    // From a pack file; a missing or bad file gives the numeric fallback.
    static NameTables from_file(const std::string& path);
    static NameTables from_bytes(const std::vector<uint8_t>& pack);

    bool loaded() const { return loaded_; }
    // Why the names are not loaded (empty when they are).
    const std::string& problem() const { return problem_; }
    const GameTables& tables() const { return t_; }
    const std::string& key() const { return key_; }

    std::string item(int id) const; // one that teaches a recipe says so: "Test Chair (Recipe)"
    std::string dex(int slot) const;
    std::string habitat(int id) const;
    std::string skill(int id) const;
    std::string reaction(int id) const;
    std::string photo_op(int id) const;
    std::string frame(int id) const;
    std::string filter(int id) const;
    std::string villager(int id) const;
    std::string area(int stage) const;

    bool has_paint() const { return !t_.item_paint.empty(); }
    bool has_map() const { return !t_.map_parts.empty(); }

  private:
    bool loaded_ = false;
    std::string problem_ = "no name pack loaded";
    std::string key_;
    GameTables t_;
};
}
