// Translated from PokoHex (berichan, GPL-3.0), commit 2de36512: see stage.hpp.
#include "stage.hpp"

#include <algorithm>
#include <cstring>
#include <set>
#include <string>

namespace o2n::save
{
namespace
{
uint16_t rd16(const uint8_t* p)
{
    return uint16_t(p[0] | p[1] << 8);
}
uint32_t rd32(const uint8_t* p)
{
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}
[[noreturn]] void fail(const std::string& why)
{
    throw SaveError(why);
}
void add_value(std::map<size_t, uint8_t>& w, size_t off, uint32_t v, int n)
{
    for (int i = 0; i < n; i++) {
        w[off + i] = uint8_t(v >> (8 * i));
    }
}
bool interior_area(int chunk, int y)
{
    return chunk >= 3961 && chunk <= 3965 && y >= 4 && y < 124;
}
bool interior_area(const MapBounds& b)
{
    return b.intersects(MapBounds{ 1824, 4, 1952, 160, 120, 32 });
}
}

MapBounds MapPartInfo::bounds(int x, int y, int z, int direction) const
{
    switch (direction) {
    case 0:
        return { x, y, z + 1 - depth, width, height, depth };
    case 1:
        return { x + 1 - depth, y, z + 1 - width, depth, height, width };
    case 2:
        return { x + 1 - width, y, z, width, height, depth };
    case 3:
        return { x, y, z, depth, height, width };
    default:
        fail("Choose a direction.");
    }
}

// ---- MapPart (Structures/MapPart.cs)

uint32_t MapPart::location() const
{
    return rd32(raw_ + StageSave::kPartPool + size_t(index_) * kSize + 4);
}
uint32_t MapPart::link() const
{
    return rd32(raw_ + StageSave::kPartPool + size_t(index_) * kSize);
}
int MapPart::handle() const
{
    return int((rd32(raw_ + StageSave::kPartPool + size_t(index_) * kSize + 8) >> 4) & 0xFFFFF);
}
int MapPart::chunk() const
{
    return int(rd32(raw_ + StageSave::kPoints + size_t(handle()) * 4) & 0xFFF);
}
uint16_t MapPart::variation() const
{
    return uint16_t(location() & 0xFFF);
}
int MapPart::direction() const
{
    return int(location() >> 30);
}
int MapPart::x() const
{
    return (chunk() & 63) * 32 + int((location() >> 13) & 31);
}
int MapPart::y() const
{
    return int((location() >> 18) & 127);
}
int MapPart::z() const
{
    return (chunk() >> 6) * 32 + int((location() >> 25) & 31);
}
MapBounds MapPart::bounds() const
{
    return facts_->part(variation()).bounds(x(), y(), z(), direction());
}

// ---- StageSave (Save/StageSave.cs)

StageSave StageSave::open(const uint8_t* file, size_t size, const StageFacts& facts)
{
    uint32_t v = peek_version(FileKind::Stage, file, size);
    if (v != kVersion) {
        fail("Map editing is not available for this stage version.");
    }
    // One copy of the 138 MB data only.
    StageSave s(Container::open(FileKind::Stage, file, size, kDataSize, false), facts);
    const uint8_t* raw = s.raw();
    int32_t count = int32_t(rd32(raw + kPartCount));
    int32_t chunks = int32_t(rd32(raw + kChunkCount));
    if (count < 1 || count > kPartCapacity || chunks < 1 || chunks > 256 ||
        kGrid + uint64_t(chunks) * kChunkCells * 3 > kDataSize) {
        fail("The map allocation is invalid.");
    }
    std::vector<int> slots;
    for (int c = 0; c < 4096; c++) {
        if (s.slot(c) != 0xFFFF) {
            s.chunks_.push_back(c);
            slots.push_back(s.slot(c));
        }
    }
    std::sort(slots.begin(), slots.end());
    bool dense = int(slots.size()) == chunks;
    for (size_t i = 0; dense && i < slots.size(); i++) {
        dense = slots[i] == int(i);
    }
    if (!dense) {
        fail("The map chunks are invalid.");
    }
    for (int i = 0; i < count; i++) {
        MapPart p(raw, &facts, i);
        int handle = p.handle();
        if (handle >= kPartCapacity) {
            fail("The map point reference is invalid.");
        }
        if ((rd32(raw + kPoints + size_t(handle) * 4) >> 12) != uint32_t(i)) {
            fail("The map part reference is invalid.");
        }
        if (p.variation() == 0) {
            continue;
        }
        if (s.slot(p.chunk()) == 0xFFFF) {
            fail("A map part is outside the allocated map.");
        }
        s.parts_.push_back(p);
    }
    // Saved links can be stale after pool compaction; the game rebuilds them
    // from the point references, so they are kept as they are, not followed.
    s.read_interiors();
    return s;
}

void StageSave::read_interiors()
{
    for (int id = 1; id <= 50; id++) {
        const uint8_t* row = raw() + kBuildings + size_t(id) * kBuildingSize;
        MapBuildingInfo info = facts_->building(row[7]);
        int slot = id - 1;
        int chunk = 3965 - slot / 10;
        int floor = 4 + slot % 10 * 12;
        if (row[8] != 3 || info.floor_variation == 0) {
            continue;
        }
        bool has_floor = std::any_of(parts_.begin(), parts_.end(), [&](const MapPart& p) {
            return p.chunk() == chunk && p.y() == floor && p.variation() == info.floor_variation;
        });
        if (!has_floor) {
            continue;
        }
        uint16_t item = info.item;
        bool upper = item == 0 && row[6] > 0 && row[6] < 110;
        if (upper) {
            const uint8_t* pair = raw() + kBuildings + size_t(row[6]) * kBuildingSize;
            if (pair[6] == id && std::memcmp(pair, row, 6) == 0) {
                item = facts_->building(pair[7]).item;
            }
        }
        interiors_.push_back({ id, row[7], chunk, floor, item, upper, id <= 4 && row[10] != 0xFF });
    }
}

const MapInterior* StageSave::interior_of(const MapPart& p) const
{
    for (const MapInterior& i : interiors_) {
        if (p.chunk() == i.chunk && p.y() >= i.floor && p.y() < i.floor + 12) {
            return &i;
        }
    }
    return nullptr;
}

bool StageSave::can_edit(const MapPart& p) const
{
    return facts_->part(p.variation()).can_edit && !interior_area(p.bounds());
}

MapBounds StageSave::display_bounds(const MapPart& p) const
{
    MapBounds b = p.bounds();
    if (b.width == 0 || b.height == 0 || b.depth == 0) {
        return { p.x(), p.y(), p.z(), 1, 1, 1 };
    }
    if (!interior_area(p.chunk(), p.y())) {
        return b;
    }
    int dx = (p.direction() == 1 || p.direction() == 2) ? b.width : 0;
    int dz = (p.direction() == 0 || p.direction() == 1) ? b.depth : 0;
    return { b.x - dx, b.y, b.z - dz, b.width * 2, b.height, b.depth * 2 };
}

int StageSave::slot(int chunk) const
{
    return rd16(raw() + kChunkMap + size_t(chunk) * 2);
}

size_t StageSave::cell_offset(int x, int y, int z) const
{
    if (unsigned(x) >= 2048 || unsigned(y) >= 128 || unsigned(z) >= 2048) {
        fail("The position is outside the map.");
    }
    int s = slot((z >> 5) * 64 + (x >> 5));
    if (s == 0xFFFF) {
        fail("The position is in an unallocated map chunk.");
    }
    size_t local = size_t(y) << 10 | size_t(z & 31) << 5 | size_t(x & 31);
    return kGrid + (size_t(s) * kChunkCells + local) * 3;
}

uint32_t StageSave::cell(int x, int y, int z) const
{
    const uint8_t* p = raw() + cell_offset(x, y, z);
    return uint32_t(p[0] | p[1] << 8 | p[2] << 16);
}

std::vector<std::pair<size_t, uint32_t>> StageSave::cells(const MapBounds& b) const
{
    if (b.width < 1 || b.width > 32 || b.depth < 1 || b.depth > 32 || b.height < 1 || b.height > 32) {
        fail("This object's footprint is not supported.");
    }
    std::vector<std::pair<size_t, uint32_t>> out;
    for (int y = b.y; y < b.y + b.height; y++) {
        for (int z = b.z; z < b.z + b.depth; z++) {
            for (int x = b.x; x < b.x + b.width; x++) {
                out.emplace_back(cell_offset(x, y, z), cell(x, y, z));
            }
        }
    }
    return out;
}

std::string StageSave::edit_error(const MapPart& p, uint16_t variation, int x, int y, int z, int direction) const
{
    try {
        (void)prepare(p, variation, x, y, z, direction);
        return "";
    } catch (const SaveError& e) {
        return e.what();
    }
}

std::map<size_t, uint8_t> StageSave::prepare(const MapPart& part, uint16_t variation, int x, int y, int z,
                                             int direction) const
{
    if (std::find(parts_.begin(), parts_.end(), part) == parts_.end() || part.raw_ != raw()) {
        fail("Select an object from this map.");
    }
    if (direction < 0 || direction > 3) {
        fail("Choose a direction.");
    }
    if (interior_area(part.chunk(), part.y()) ||
        (unsigned(x) < 2048 && unsigned(z) < 2048 && interior_area((z >> 5) * 64 + (x >> 5), y))) {
        fail("Interior furniture is view-only.");
    }
    MapPartInfo info = facts_->part(variation);
    if (variation >= 0x1000 || !facts_->part(part.variation()).can_edit || !info.can_edit) {
        fail("This pass edits beds, sofas, cushions and toys. Other objects are view-only.");
    }
    // Objects with position-based state stay out of a placement-only edit.
    uint8_t pos[6] = { uint8_t(part.x()), uint8_t(part.x() >> 8), uint8_t(part.y()), uint8_t(part.y() >> 8),
                       uint8_t(part.z()), uint8_t(part.z() >> 8) };
    if (std::search(raw(), raw() + kChunkMap, pos, pos + sizeof pos) != raw() + kChunkMap) {
        fail("This object has attached saved state and is view-only in this pass.");
    }
    MapBounds from = part.bounds();
    auto source = cells(from);
    MapBounds to = info.bounds(x, y, z, direction);
    if (interior_area(from) || interior_area(to)) {
        fail("Interior furniture is view-only.");
    }
    auto target = cells(to);
    uint32_t c = source.front().second;
    bool fits = (c & 0x7FF) == 0x7FF && (c & ~0x1F07FFu) == 0 && ((c >> 16) & 15) == uint32_t(part.handle() >> 16) &&
                std::all_of(source.begin(), source.end(), [&](const auto& s) { return s.second == c; });
    if (!fits) {
        fail("This object's occupied cells do not match its supported footprint.");
    }
    for (const MapPart& other : parts_) {
        if (other == part) {
            continue;
        }
        MapBounds ob = other.bounds();
        if (ob.width == 0 || ob.height == 0 || ob.depth == 0) {
            ob = { other.x(), other.y(), other.z(), 1, 1, 1 };
        }
        if (ob.intersects(from) || ob.intersects(to)) {
            fail("The footprint overlaps another object. Move the other object first.");
        }
    }
    std::set<size_t> own;
    for (const auto& s : source) {
        own.insert(s.first);
    }
    for (const auto& t : target) {
        if (!own.count(t.first) && t.second != 0) {
            fail("The destination is occupied. Choose empty cells for the whole footprint.");
        }
    }

    std::map<size_t, uint8_t> w;
    for (const auto& s : source) {
        add_value(w, s.first, 0, 3);
    }
    for (const auto& t : target) {
        add_value(w, t.first, c, 3);
    }
    size_t loc_at = kPartPool + size_t(part.index()) * MapPart::kSize + 4;
    uint32_t loc = (rd32(raw() + loc_at) & 0x1000) | variation | uint32_t(x & 31) << 13 | uint32_t(y) << 18 |
                   uint32_t(z & 31) << 25 | uint32_t(direction) << 30;
    add_value(w, loc_at, loc, 4);
    int chunk = (z >> 5) * 64 + (x >> 5);
    int old_chunk = part.chunk();
    if (chunk != old_chunk) {
        add_value(w, kPoints + size_t(part.handle()) * 4, uint32_t(part.index()) << 12 | uint32_t(chunk), 4);
        // The game rebuilds these chains on load; keep them valid in the copy too.
        for (int group : { old_chunk, chunk }) {
            uint32_t previous = 0xFFFFFFFF;
            for (const MapPart& e : parts_) { // in index order
                int ec = e == part ? chunk : e.chunk();
                if (ec != group) {
                    continue;
                }
                add_value(w, kPartPool + size_t(e.index()) * MapPart::kSize, previous, 4);
                previous = uint32_t(e.index());
            }
        }
    }
    return w;
}

void StageSave::set_part(const MapPart& p, uint16_t variation, int x, int y, int z, int direction)
{
    if (p.variation() == variation && p.x() == x && p.y() == y && p.z() == z && p.direction() == direction) {
        return;
    }
    auto w = prepare(p, variation, x, y, z, direction);
    std::vector<Change> changes;
    for (const auto& [off, val] : w) {
        if (raw()[off] != val) {
            changes.push_back({ off, raw()[off], val });
        }
    }
    apply(changes, true);
    undo_.push_back(std::move(changes));
    redo_.clear();
}

void StageSave::apply(const std::vector<Change>& changes, bool forward)
{
    std::vector<uint8_t>& d = c_.data();
    for (const Change& ch : changes) {
        changed_.emplace(ch.off, d[ch.off]); // keeps the byte as opened
        d[ch.off] = forward ? ch.after : ch.before;
        if (d[ch.off] == changed_[ch.off]) {
            changed_.erase(ch.off);
        }
    }
}

void StageSave::undo()
{
    if (undo_.empty()) {
        return;
    }
    apply(undo_.back(), false);
    redo_.push_back(std::move(undo_.back()));
    undo_.pop_back();
}

void StageSave::redo()
{
    if (redo_.empty()) {
        return;
    }
    apply(redo_.back(), true);
    undo_.push_back(std::move(redo_.back()));
    redo_.pop_back();
}
}
