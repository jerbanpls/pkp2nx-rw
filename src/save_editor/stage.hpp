// PokoHexNX: the map (G00/STGDAT01.BIN, 138 MB once inflated). Lists the
// placed objects, shows interiors, and moves beds, sofas, cushions and toys
// (the objects PokoHex edits); everything else is view-only.
//
// Translated from PokoHex (berichan, GPL-3.0), commit 2de36512:
// PokoHex.Core/Save/StageSave.cs and Structures/MapBounds.cs, MapPart.cs,
// MapInterior.cs, Strings/MapPartInfo.cs, MapBuildingInfo.cs.
//
// Only stage layout 0x0300018B (game 2.0.1) is known. The data is kept once
// (no second copy); edits are recorded byte by byte for undo.
#pragma once

#include <cstdint>
#include <map>
#include <vector>

#include "container.hpp"

namespace o2n::save
{
struct MapBounds {
    int x = 0, y = 0, z = 0, width = 0, height = 0, depth = 0;
    bool contains(int px, int py, int pz) const
    {
        return px >= x && px < x + width && py >= y && py < y + height && pz >= z && pz < z + depth;
    }
    bool intersects(const MapBounds& o) const
    {
        return x < o.x + o.width && x + width > o.x && y < o.y + o.height && y + height > o.y && z < o.z + o.depth &&
               z + depth > o.z;
    }
    bool operator==(const MapBounds& o) const
    {
        return x == o.x && y == o.y && z == o.z && width == o.width && height == o.height && depth == o.depth;
    }
};

// One map part variation from the game's tables (built on the console).
struct MapPartInfo {
    uint16_t base_part = 0, item = 0;
    uint8_t width = 0, height = 0, depth = 0;
    bool can_edit = false;
    // Throws SaveError for a direction outside 0..3.
    MapBounds bounds(int x, int y, int z, int direction) const;
};
struct MapBuildingInfo {
    uint16_t item = 0, floor_variation = 0, roof_variation = 0;
};

// The map tables; all zero (nothing editable, no interiors) when missing.
struct StageFacts {
    virtual ~StageFacts() = default;
    virtual MapPartInfo part(uint16_t variation) const = 0;
    virtual MapBuildingInfo building(uint8_t type) const = 0;
};
struct NoStageFacts final : StageFacts {
    MapPartInfo part(uint16_t) const override { return {}; }
    MapBuildingInfo building(uint8_t) const override { return {}; }
};

struct MapInterior {
    int id;
    uint8_t type;
    int chunk, floor;
    uint16_t item;
    bool upper_floor, gate;
    int ceiling() const { return floor + 10; }
};

class StageSave;

// A placed object; reads the save's data as it is now. Valid while its
// StageSave lives.
class MapPart
{
  public:
    static constexpr int kSize = 16;
    int index() const { return index_; }
    uint32_t link() const;
    int handle() const;
    int chunk() const;
    uint16_t variation() const;
    int direction() const;
    int x() const;
    int y() const;
    int z() const;
    MapBounds bounds() const;
    bool operator==(const MapPart& o) const { return index_ == o.index_; }

  private:
    friend class StageSave;
    // raw: the stage data (its buffer stays put when the StageSave moves).
    MapPart(const uint8_t* raw, const StageFacts* facts, int index) : raw_(raw), facts_(facts), index_(index) {}
    uint32_t location() const;
    const uint8_t* raw_;
    const StageFacts* facts_;
    int index_;
};

class StageSave
{
  public:
    static constexpr uint32_t kVersion = 0x0300018B;
    static constexpr size_t kDataSize = 0x83FFDB8;
    static constexpr size_t kChunkMap = 0x58571B, kChunkCount = 0x58771B, kPartCount = 0x58771F,
                            kPartPool = 0x587723, kPoints = 0x1207723, kGrid = 0x23FFEDC,
                            kBuildings = 0x4C6418;
    static constexpr int kPartCapacity = 0xC8000, kChunkCells = 0x20000, kBuildingSize = 18;

    // Throws SaveError for another version or a map it cannot follow.
    static StageSave open(const uint8_t* file, size_t size, const StageFacts& facts);
    StageSave(StageSave&&) = default;

    const std::vector<MapPart>& parts() const { return parts_; }
    const std::vector<int>& chunks() const { return chunks_; }
    const std::vector<MapInterior>& interiors() const { return interiors_; }
    const MapInterior* interior_of(const MapPart& p) const;
    bool can_edit(const MapPart& p) const;
    MapBounds display_bounds(const MapPart& p) const;
    uint32_t cell(int x, int y, int z) const;

    // Empty when the move is allowed, else the reason.
    std::string edit_error(const MapPart& p, uint16_t variation, int x, int y, int z, int direction) const;
    void set_part(const MapPart& p, uint16_t variation, int x, int y, int z, int direction);

    bool edited() const { return !changed_.empty(); }
    bool can_undo() const { return !undo_.empty(); }
    bool can_redo() const { return !redo_.empty(); }
    void undo();
    void redo();
    // The file to write (the original when nothing is changed).
    std::vector<uint8_t> write() const { return edited() ? c_.write() : c_.original(); }
    const std::vector<uint8_t>& data() const { return c_.data(); }

  private:
    friend class MapPart;
    StageSave(Container c, const StageFacts& f) : c_(std::move(c)), facts_(&f) {}
    const uint8_t* raw() const { return c_.data().data(); }
    int slot(int chunk) const;
    size_t cell_offset(int x, int y, int z) const;
    std::vector<std::pair<size_t, uint32_t>> cells(const MapBounds& b) const;
    std::map<size_t, uint8_t> prepare(const MapPart& p, uint16_t variation, int x, int y, int z, int direction) const;
    void read_interiors();

    struct Change {
        size_t off;
        uint8_t before, after;
    };
    void apply(const std::vector<Change>& changes, bool forward);

    Container c_;
    const StageFacts* facts_;
    std::vector<MapPart> parts_;
    std::vector<int> chunks_;
    std::vector<MapInterior> interiors_;
    std::map<size_t, uint8_t> changed_; // offset -> byte as opened
    std::vector<std::vector<Change>> undo_, redo_;
};
}
