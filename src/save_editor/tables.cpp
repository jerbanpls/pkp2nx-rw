// PokoHexNX name pack loader (see tables.hpp; format in docs/pokohexnx.md).
#include "tables.hpp"

#include <cstdio>
#include <cstring>

namespace o2n::save
{
namespace
{
uint32_t le32(const uint8_t* p)
{
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

bool fail(std::string* why, const std::string& msg)
{
    if (why) {
        *why = msg;
    }
    return false;
}

// Strings body: u32 count, then each string ending in a 0 byte, nothing after.
bool read_strings(const uint8_t* b, size_t n, std::vector<std::string>& out)
{
    if (n < 4) {
        return false;
    }
    uint32_t count = le32(b);
    if (count > kMaxPackStrings || count > n - 4) { // each string takes at least its 0 byte
        return false;
    }
    out.clear();
    out.reserve(count);
    size_t at = 4;
    for (uint32_t i = 0; i < count; i++) {
        const void* end = std::memchr(b + at, 0, n - at);
        if (!end) {
            return false;
        }
        size_t len = size_t(static_cast<const uint8_t*>(end) - (b + at));
        if (len > kMaxPackString) {
            return false;
        }
        out.emplace_back(reinterpret_cast<const char*>(b + at), len);
        at += len + 1;
    }
    return at == n;
}

// Words body: u32 count, then exactly count u16 values.
bool read_words(const uint8_t* b, size_t n, std::vector<uint16_t>& out)
{
    if (n < 4) {
        return false;
    }
    uint32_t count = le32(b);
    if (count > kMaxPackStrings || n != 4 + size_t(count) * 2) {
        return false;
    }
    out.resize(count);
    for (uint32_t i = 0; i < count; i++) {
        out[i] = uint16_t(b[4 + 2 * i] | b[5 + 2 * i] << 8);
    }
    return true;
}

std::string pick(const std::vector<std::string>& v, int id, const char* what)
{
    if (id >= 0 && size_t(id) < v.size() && !v[size_t(id)].empty()) {
        return v[size_t(id)];
    }
    return std::string(what) + " " + std::to_string(id);
}
}

bool decode_pack(const std::vector<uint8_t>& p, GameTables& out, std::string* key, std::string* why)
{
    out = GameTables();
    if (key) {
        key->clear();
    }
    if (p.size() > kMaxPackBytes) {
        return fail(why, "name pack too large (" + std::to_string(p.size()) + " bytes)");
    }
    if (p.size() < 16 || std::memcmp(p.data(), "PKHXTBL1", 8) != 0) {
        return fail(why, "not a name pack");
    }
    uint32_t version = le32(p.data() + 8);
    if (version != kPackVersion) {
        return fail(why, "name pack format " + std::to_string(version) + ", this editor reads " +
                             std::to_string(kPackVersion));
    }
    GameTables t;
    t.entry_count = le32(p.data() + 12);
    std::string k;
    std::vector<std::string> seen;
    bool ended = false;
    size_t at = 16;
    while (!ended) {
        if (p.size() - at < 8) {
            return fail(why, "name pack cut short");
        }
        std::string tag(reinterpret_cast<const char*>(p.data() + at), 4);
        uint32_t n = le32(p.data() + at + 4);
        if (n > p.size() - at - 8) {
            return fail(why, "name pack cut short in " + tag);
        }
        const uint8_t* b = p.data() + at + 8;
        at += 8 + size_t(n);
        for (const std::string& s : seen) {
            if (s == tag) {
                return fail(why, "name pack has " + tag + " twice");
            }
        }
        seen.push_back(tag);
        bool ok = true;
        if (tag == "END.") {
            ok = n == 0;
            ended = true;
        } else if (tag == "KEY ") {
            k.assign(reinterpret_cast<const char*>(b), n);
            ok = n <= kMaxPackString;
        } else if (tag == "LANG") {
            t.language.assign(reinterpret_cast<const char*>(b), n);
            ok = language_index(t.language) >= 0;
        } else if (tag == "ITEM") {
            ok = read_strings(b, n, t.items);
        } else if (tag == "PANT") {
            t.item_paint.assign(b, b + n);
            ok = n <= kMaxPackStrings;
        } else if (tag == "KIND") {
            t.item_kinds.assign(b, b + n);
            ok = n <= kMaxPackStrings;
        } else if (tag == "MAPP") {
            t.map_parts.assign(b, b + n);
            ok = n == 4096 * 8;
        } else if (tag == "BLDG") {
            t.map_buildings.assign(b, b + n);
            ok = n == 128 * 6;
        } else if (tag == "DEXR") {
            ok = read_words(b, n, t.dex_rows);
        } else if (tag == "RECI") {
            ok = read_words(b, n, t.recipes);
        } else if (tag == "COOK") {
            ok = read_words(b, n, t.cooking);
        } else if (tag == "DEXN") {
            ok = read_strings(b, n, t.dex);
        } else if (tag == "HABN") {
            ok = read_strings(b, n, t.habitats);
        } else if (tag == "SKIL") {
            ok = read_strings(b, n, t.skills);
        } else if (tag == "REAC") {
            ok = read_strings(b, n, t.reactions);
        } else if (tag == "PHOT") {
            ok = read_strings(b, n, t.photo_ops);
        } else if (tag == "FRAM") {
            ok = read_strings(b, n, t.frames);
        } else if (tag == "FILT") {
            ok = read_strings(b, n, t.filters);
        } else if (tag == "VILL") {
            ok = read_strings(b, n, t.villagers);
        } else if (tag == "AREA") {
            ok = read_strings(b, n, t.areas);
        } else {
            return fail(why, "name pack has an unknown part " + tag);
        }
        if (!ok) {
            return fail(why, "name pack part " + tag + " is damaged");
        }
    }
    if (at != p.size()) {
        return fail(why, "name pack has bytes after its end");
    }
    if (t.items.empty()) {
        return fail(why, "name pack has no item names");
    }
    if (!t.item_paint.empty() && t.item_paint.size() != t.items.size()) {
        return fail(why, "name pack paint rows do not match its items");
    }
    if (!t.item_kinds.empty() && t.item_kinds.size() != t.items.size()) {
        return fail(why, "name pack item kinds do not match its items");
    }
    out = std::move(t);
    if (key) {
        *key = std::move(k);
    }
    return true;
}

NameTables NameTables::from_bytes(const std::vector<uint8_t>& pack)
{
    NameTables n;
    std::string why;
    if (decode_pack(pack, n.t_, &n.key_, &why)) {
        n.loaded_ = true;
        n.problem_.clear();
    } else {
        n.problem_ = why;
    }
    return n;
}

NameTables NameTables::from_file(const std::string& path)
{
    NameTables n;
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) {
        n.problem_ = "no name pack at " + path;
        return n;
    }
    std::vector<uint8_t> bytes;
    uint8_t buf[65536];
    size_t got;
    bool big = false;
    while ((got = std::fread(buf, 1, sizeof buf, f)) > 0) {
        if (bytes.size() + got > kMaxPackBytes) {
            big = true;
            break;
        }
        bytes.insert(bytes.end(), buf, buf + got);
    }
    bool err = std::ferror(f) != 0;
    std::fclose(f);
    if (big) {
        n.problem_ = "name pack too large";
        return n;
    }
    if (err) {
        n.problem_ = "could not read the name pack";
        return n;
    }
    return from_bytes(bytes);
}

std::string NameTables::item(int id) const
{
    const bool recipe = id >= 0 && size_t(id) < t_.item_kinds.size() && t_.item_kinds[size_t(id)] == kKindRecipe;
    return pick(t_.items, id, "Item") + (recipe ? " (Recipe)" : "");
}
std::string NameTables::dex(int slot) const { return pick(t_.dex, slot, "Pokedex"); }
std::string NameTables::habitat(int id) const { return pick(t_.habitats, id, "Habitat"); }
std::string NameTables::skill(int id) const { return pick(t_.skills, id, "Skill"); }
std::string NameTables::reaction(int id) const { return pick(t_.reactions, id, "Reaction"); }
std::string NameTables::photo_op(int id) const { return pick(t_.photo_ops, id, "Photo op"); }
std::string NameTables::frame(int id) const { return pick(t_.frames, id, "Frame"); }
std::string NameTables::filter(int id) const { return pick(t_.filters, id, "Filter"); }
std::string NameTables::villager(int id) const { return pick(t_.villagers, id, "Villager"); }
std::string NameTables::area(int stage) const { return pick(t_.areas, stage, "Area"); }
}
