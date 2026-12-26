// Translated from PokoHex (berichan, GPL-3.0), commit 2de36512: see
// tables_build.hpp.
#include "tables_build.hpp"

#include <sys/stat.h>
#include <zlib.h>

#include <algorithm>
#include <cstring>
#include <limits>

extern "C" {
#include "o2n/dump.h"
#include "o2n/romfs.h"
}

namespace o2n::save
{
namespace
{
[[noreturn]] void fail(const std::string& why)
{
    throw SaveError(why);
}
uint16_t rd16(const uint8_t* p)
{
    return uint16_t(p[0] | p[1] << 8);
}
uint32_t rd32(const uint8_t* p)
{
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}
uint32_t rd32be(const uint8_t* p)
{
    return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | uint32_t(p[3]);
}
int64_t rd64(const uint8_t* p)
{
    return int64_t(uint64_t(rd32(p)) | uint64_t(rd32(p + 4)) << 32);
}
bool all_zero(const uint8_t* p, size_t n)
{
    return std::all_of(p, p + n, [](uint8_t b) { return b == 0; });
}

// UTF-8 check as .NET's strict decoder does it.
bool valid_utf8(const uint8_t* s, size_t n)
{
    for (size_t i = 0; i < n;) {
        uint8_t c = s[i];
        int k = c < 0x80 ? 0 : (c >> 5) == 6 ? 1 : (c >> 4) == 14 ? 2 : (c >> 3) == 30 ? 3 : -1;
        if (k < 0 || n - i <= size_t(k)) {
            return false;
        }
        uint32_t cp = k == 0 ? c : k == 1 ? (c & 0x1F) : k == 2 ? (c & 0x0F) : (c & 0x07);
        for (int j = 1; j <= k; j++) {
            if ((s[i + j] >> 6) != 2) {
                return false;
            }
            cp = cp << 6 | (s[i + j] & 0x3F);
        }
        static const uint32_t min[] = { 0, 0x80, 0x800, 0x10000 };
        if (cp < min[k] || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
            return false;
        }
        i += k + 1;
    }
    return true;
}

// A text table: `count` rows of `stride` bytes after a 64-byte header, each
// starting with a u32 offset (from the row) to a NUL-terminated string.
std::string text_at(const std::vector<uint8_t>& d, int count, int stride, int row, const char* what)
{
    size_t field = 64 + size_t(row) * stride;
    uint64_t off = uint64_t(field) + rd32(d.data() + field);
    if (off < 64 + uint64_t(count) * stride || off >= d.size()) {
        fail(std::string("The ") + what + " name offset is invalid.");
    }
    const uint8_t* s = d.data() + off;
    const void* end = std::memchr(s, 0, d.size() - off);
    if (!end) {
        fail(std::string("The ") + what + " name is not terminated.");
    }
    size_t n = size_t(static_cast<const uint8_t*>(end) - s);
    if (!valid_utf8(s, n)) {
        fail(std::string("The ") + what + " name is not valid text.");
    }
    return std::string(reinterpret_cast<const char*>(s), n);
}

std::vector<std::string> text_table(GameArchive& a, int index, int count, int stride, size_t capacity,
                                    const char* what)
{
    std::vector<uint8_t> d = a.read(index);
    if (d.size() < 64 + size_t(count) * stride || rd32(d.data()) != uint32_t(count) || rd32(d.data() + 4) != 2) {
        fail(std::string("The ") + what + " text table is not supported.");
    }
    std::vector<std::string> out(std::max(capacity, size_t(count)));
    for (int i = 0; i < count; i++) {
        out[i] = text_at(d, count, stride, i, what);
    }
    out.resize(capacity);
    return out;
}

std::vector<uint8_t> param_table(GameArchive& a, int index, int count, int version, int stride, int padding,
                                 const char* what)
{
    std::vector<uint8_t> d = a.read(index);
    if (d.size() != 64 + size_t(count) * stride + padding || rd32(d.data()) != uint32_t(count) ||
        rd32(d.data() + 4) != uint32_t(version)) {
        fail(std::string("The ") + what + " parameter table is not supported.");
    }
    return d;
}

// "<a:b>" -> "a" (GameCatalogueDumper's Regex.Replace("<([^<>:]+):[^<>]+>", "$1")).
std::string strip_tags(const std::string& s)
{
    std::string out;
    size_t i = 0;
    while (i < s.size()) {
        if (s[i] == '<') {
            size_t colon = i + 1;
            while (colon < s.size() && s[colon] != '<' && s[colon] != '>' && s[colon] != ':') {
                colon++;
            }
            if (colon > i + 1 && colon < s.size() && s[colon] == ':') {
                size_t close = colon + 1;
                while (close < s.size() && s[close] != '<' && s[close] != '>') {
                    close++;
                }
                if (close > colon + 1 && close < s.size() && s[close] == '>') {
                    out.append(s, i + 1, colon - i - 1);
                    i = close + 1;
                    continue;
                }
            }
        }
        out += s[i++];
    }
    return out;
}

// Table numbers per entry count (see ArchiveLayout).
const ArchiveLayout kLayouts[] = {
    { 11783, false, 853, 4600, 2, 64, 28, 0, 4453, 3001, false, false, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    { 12298, true, 983, 4600, 3, 68, 34, 0x3A, 4645, 3001, true, true, 40, 80, 0x41, 0x4D, 41, 42, 44, 34, 51, 1066,
      493, 490, 4933, 4537, 4942, 2332, 5059, 4870, 4141, 2260, 5086, 128 },
    { 12897, true, 1097, 6000, 3, 56, 34, 0x2E, 4914, 4000, true, false, 44, 84, 0x46, 0x52, 45, 46, 48, 38, 55, 1186,
      551, 548, 5211, 4797, 5220, 2538, 5337, 5148, 4356, 2439, 5364, 254 },
};
}

// ---- FolderSource

FolderSource::~FolderSource()
{
    if (f_) {
        std::fclose(f_);
    }
}

std::FILE* FolderSource::open(const std::string& name)
{
    if (f_ && open_name_ == name) {
        return f_;
    }
    if (f_) {
        std::fclose(f_);
        f_ = nullptr;
    }
    f_ = std::fopen((folder_ + "/" + name).c_str(), "rb");
    if (!f_) {
        fail("The game file " + name + " was not found. Copy the game's RomFS to the SD card first.");
    }
    open_name_ = name;
    return f_;
}

uint64_t FolderSource::size(const std::string& name)
{
    std::FILE* f = open(name);
    if (fseeko(f, 0, SEEK_END) != 0) {
        fail("Could not read the game file " + name + ".");
    }
    off_t n = ftello(f);
    if (n < 0) {
        fail("Could not read the game file " + name + ".");
    }
    return uint64_t(n);
}

void FolderSource::read(const std::string& name, uint64_t off, uint8_t* out, size_t n)
{
    std::FILE* f = open(name);
    if (off > uint64_t(std::numeric_limits<off_t>::max()) || fseeko(f, off_t(off), SEEK_SET) != 0 ||
        std::fread(out, 1, n, f) != n) {
        fail("Could not read the game file " + name + ".");
    }
}

// ---- GameArchive (GameArchive.cs)

GameArchive::GameArchive(ArchiveSource& src) : src_(src)
{
    uint64_t n = src.size("LI_C0_R.IDX");
    if (n == 0 || n % 32 != 0 || n > (8u << 20)) {
        fail("The game archive index is invalid.");
    }
    index_.resize(size_t(n));
    src.read("LI_C0_R.IDX", 0, index_.data(), index_.size());
    data_size_ = src.size("LD_C0_R.BIN");
}

std::vector<uint8_t> GameArchive::read(int index)
{
    if (index < 0 || index >= entry_count()) {
        fail("The game archive version is not supported.");
    }
    const uint8_t* e = index_.data() + size_t(index) * 32;
    int64_t offset = rd64(e), raw_size = rd64(e + 8), packed = rd64(e + 16), flag = rd64(e + 24);
    int64_t size = flag == 0 ? raw_size : packed;
    if ((flag != 0 && flag != 1) || raw_size < 0 || raw_size > int64_t(kMaxEntry) || packed < 0 ||
        packed > int64_t(kMaxEntry) || (flag == 0 && packed != raw_size) || (size == 0 && raw_size != 0) ||
        offset < 0 || uint64_t(offset) > data_size_ || uint64_t(size) > data_size_ - uint64_t(offset)) {
        fail("The game archive entry is invalid.");
    }
    if (size == 0) {
        return {};
    }
    std::vector<uint8_t> data(static_cast<size_t>(size));
    src_.read("LD_C0_R.BIN", uint64_t(offset), data.data(), data.size());
    if (flag == 0) {
        return data;
    }

    // Blocked zlib: block size, count, raw size, a u32 per block, then each
    // block at a 128-byte boundary (stored as is when its slot is full size).
    if (data.size() < 12 || int64_t(rd32(data.data() + 8)) != raw_size) {
        fail("The compressed archive header is invalid.");
    }
    uint32_t block = rd32(data.data());
    if (block != 0x10000 && block != 0x20000 && block != 0x80000) {
        fail("The archive block size is not supported.");
    }
    uint64_t count = rd32(data.data() + 4);
    if (count != (uint64_t(raw_size) + block - 1) / block) {
        fail("The archive block count is invalid.");
    }
    size_t head = 12 + size_t(count) * 4;
    size_t pos = (head + 127) & ~size_t(127);
    if (pos > data.size() || !all_zero(data.data() + head, pos - head)) {
        fail("The archive block table is invalid.");
    }
    std::vector<uint8_t> out(static_cast<size_t>(raw_size));
    size_t written = 0;
    for (uint64_t i = 0; i < count; i++) {
        uint32_t slot = rd32(data.data() + 12 + i * 4);
        if (int32_t(slot) <= 0 || slot > data.size() - pos) {
            fail("The archive block length is invalid.");
        }
        size_t expected = std::min<size_t>(block, out.size() - written);
        if (slot == expected) {
            std::memcpy(out.data() + written, data.data() + pos, expected);
        } else {
            if (slot <= 4) {
                fail("The archive block length is invalid.");
            }
            uint32_t len = rd32(data.data() + pos);
            if (len < 6 || len != slot - 4) {
                fail("The archive block length is invalid.");
            }
            std::vector<uint8_t> b = inflate_exact(data.data() + pos + 4, len, expected, MAX_WBITS, "game archive block");
            if (uint32_t(adler32(1L, b.data(), uInt(b.size()))) != rd32be(data.data() + pos + slot - 4)) {
                fail("The archive block checksum is invalid.");
            }
            std::memcpy(out.data() + written, b.data(), expected);
        }
        written += expected;
        size_t end = pos + slot;
        pos = (end + 127) & ~size_t(127);
        if (pos > data.size() || !all_zero(data.data() + end, pos - end)) {
            fail("The archive block padding is invalid.");
        }
    }
    if (pos != data.size()) {
        fail("The compressed archive length is invalid.");
    }
    return out;
}

const ArchiveLayout* archive_layout(int entry_count)
{
    for (const ArchiveLayout& l : kLayouts) {
        if (l.entry_count == entry_count) {
            return &l;
        }
    }
    return nullptr;
}

int language_index(const std::string& lang)
{
    static const char* const order[] = { "jp", "en", "fr", "it", "de", "es", "zht", "ko", "zhs" };
    for (int i = 0; i < 9; i++) {
        if (lang == order[i]) {
            return i;
        }
    }
    return -1;
}

// ---- The dumpers

namespace
{
// GameItemDumper.ReadItems
std::vector<std::string> items(GameArchive& a, const ArchiveLayout& l, int lang)
{
    std::vector<uint8_t> it = a.read(l.item_table);
    std::vector<uint8_t> names = a.read(l.item_names_jp + lang);
    if (it.size() < 64 || names.size() < 64 || rd32(it.data() + 4) != uint32_t(l.item_version) ||
        rd32(names.data() + 4) != 2) {
        fail("The item tables are not supported.");
    }
    uint32_t count = rd32(it.data()), name_count = rd32(names.data());
    if (count != uint32_t(l.item_count) || it.size() != 64 + size_t(count) * l.item_stride ||
        name_count != uint32_t(l.item_name_count) ||
        names.size() < 64 + size_t(name_count) * 32) {
        fail("The item table version is not supported.");
    }
    std::vector<std::string> out(count);
    for (uint32_t i = 1; i < count; i++) {
        uint16_t ni = rd16(it.data() + 64 + i * l.item_stride + l.item_name_index);
        if (ni == 0 || ni >= name_count) {
            continue;
        }
        out[i] = text_at(names, int(name_count), 32, ni, "item");
    }
    return out;
}

// What each item is, by the game's own number.
std::vector<uint8_t> item_kinds(GameArchive& a, const ArchiveLayout& l)
{
    auto it = param_table(a, l.item_table, l.item_count, l.item_version, l.item_stride, 0, "item");
    std::vector<uint8_t> out(size_t(l.item_count), 0);
    for (int i = 1; i < l.item_count; i++) {
        out[size_t(i)] = it[64 + size_t(i) * size_t(l.item_stride) + size_t(l.item_kind)];
    }
    return out;
}

// GamePaintDumper.GetPaintList
std::vector<uint8_t> paint(GameArchive& a, const ArchiveLayout& l)
{
    auto it = param_table(a, l.item_table, l.item_count, l.item_version, l.item_stride, 0, "paint");
    auto blocks = param_table(a, l.blocks, 2048, 3, 16, 0, "paint");
    auto parts = param_table(a, l.parts, 4096, 0, l.parts_stride, 0, "paint");
    auto vars = param_table(a, l.variations, 4096, 3, 16, 0, "paint");
    std::vector<uint8_t> out(size_t(l.item_count), 0);
    for (int i = 1; i < l.item_count; i++) {
        const uint8_t* item = it.data() + 64 + i * l.item_stride;
        uint32_t value = rd32(item + 12) & 0xFFFF;
        uint16_t part;
        if (item[l.item_kind] == 1 && value > 0 && value < 2048) {
            part = rd16(blocks.data() + 64 + value * 16 + 8);
        } else if (item[l.item_kind] == 2 && value > 0 && value < 4096) {
            part = rd16(vars.data() + 64 + value * 16 + 4);
        } else {
            continue;
        }
        if (part >= 4096) {
            fail("A paint definition is outside its table.");
        }
        if (part == 0) {
            continue;
        }
        const uint8_t* row = parts.data() + 64 + size_t(part) * l.parts_stride;
        // The four-area house path uses a different packed layout.
        uint8_t colors = row[l.part_colors];
        if (colors >= 2 && colors <= 4) {
            out[i] = uint8_t((colors - 1) | ((row[l.part_patterns] & 8) ? 4 : 0));
        }
    }
    return out;
}

// GameMapDumper.GetPartList
std::vector<uint8_t> map_parts(GameArchive& a, const ArchiveLayout& l)
{
    auto parts = param_table(a, l.parts, 4096, 0, l.parts_stride, 0, "map");
    auto vars = param_table(a, l.variations, 4096, 3, 16, 0, "map");
    auto sizes = a.read(l.sizes);
    auto models = param_table(a, l.models, 4096, 0, 100, 0, "map");
    if (sizes.size() != 1088 || rd32(sizes.data()) != 255 || rd32(sizes.data() + 4) != 0) {
        fail("The map size table is not supported.");
    }
    std::vector<uint8_t> out(4096 * 8, 0);
    for (int i = 1; i < 4096; i++) {
        const uint8_t* v = vars.data() + 64 + i * 16;
        uint16_t part_id = rd16(v + 4), model_id = rd16(v);
        if (part_id >= 4096 || model_id >= 4096) {
            fail("A map definition is outside its table.");
        }
        if (part_id == 0) {
            continue;
        }
        const uint8_t* part = parts.data() + 64 + size_t(part_id) * l.parts_stride;
        const uint8_t* model = models.data() + 64 + size_t(model_id) * 100;
        uint8_t shape = model[0x5B];
        uint16_t item = rd16(part + 6);
        if (shape >= 255 || item >= l.item_count) {
            fail("The map definition is invalid.");
        }
        const uint8_t* dim = sizes.data() + 64 + shape * 4;
        uint8_t* row = out.data() + i * 8;
        row[0] = uint8_t(part_id);
        row[1] = uint8_t(part_id >> 8);
        row[2] = uint8_t(item);
        row[3] = uint8_t(item >> 8);
        if (!l.map_moves) {
            continue; // sizes and placement flags not known for this version: nothing movable
        }
        std::memcpy(row + 4, dim, 3);
        // Soft furniture and toys use the rectangular, unconnected placement path.
        row[7] = part[0x26] == 1 && model[0x5F] == 2 && dim[0] && dim[1] && dim[2] ? 1 : 0;
    }
    return out;
}

// GameBuildingDumper.GetBuildingList
std::vector<uint8_t> buildings(GameArchive& a, const ArchiveLayout& l)
{
    auto b = param_table(a, l.buildings, 128, 0, 92, 0, "building");
    auto parts = param_table(a, l.parts, 4096, 0, l.parts_stride, 0, "building");
    auto vars = param_table(a, l.variations, 4096, 3, 16, 0, "building");
    std::vector<uint8_t> out(128 * 6, 0);
    for (int i = 0; i < 128; i++) {
        const uint8_t* row = b.data() + 64 + i * 92;
        uint16_t var = rd16(row + 0x32);
        if (var >= 4096) {
            fail("A building definition is outside its table.");
        }
        uint16_t part = rd16(vars.data() + 64 + var * 16 + 4);
        if (part >= 4096) {
            fail("A building definition is outside its table.");
        }
        uint16_t item = rd16(parts.data() + 64 + size_t(part) * l.parts_stride + 6);
        if (item >= l.item_count) {
            fail("A building item is outside its table.");
        }
        uint16_t floor = rd16(row + 0x14), roof = rd16(row + 0x12);
        uint8_t* o = out.data() + i * 6;
        o[0] = uint8_t(item);
        o[1] = uint8_t(item >> 8);
        o[2] = uint8_t(floor);
        o[3] = uint8_t(floor >> 8);
        o[4] = uint8_t(roof);
        o[5] = uint8_t(roof >> 8);
    }
    return out;
}

// GameCatalogueDumper.GetPokedexMap
std::vector<uint16_t> dex_rows(GameArchive& a, const ArchiveLayout& l)
{
    auto t = param_table(a, l.dex, 1024, 3, 104, 0, "catalog");
    std::vector<uint16_t> out(1024, 0xFFFF);
    for (int i = 0; i < 1024; i++) {
        const uint8_t* row = t.data() + 64 + i * 104;
        uint16_t slot = rd16(row + 40);
        if (slot == 0) {
            continue;
        }
        if (rd16(row + 24) != i || slot >= 1000 || out[slot] != 0xFFFF) {
            fail("The Pokedex slot is invalid or duplicated.");
        }
        out[slot] = uint16_t(i);
    }
    return out;
}

// GameCatalogueDumper.GetItemMap
std::vector<uint16_t> item_map(GameArchive& a, int index, int count, int stride, int offset, int padding,
                               int item_count)
{
    auto t = param_table(a, index, count, 0, stride, padding, "catalog");
    std::vector<uint16_t> out(count);
    for (int i = 0; i < count; i++) {
        uint16_t item = rd16(t.data() + 64 + size_t(i) * stride + offset);
        if (item >= item_count) {
            fail("The recipe item is outside the supported item table.");
        }
        out[i] = item;
    }
    return out;
}
}

std::string GameArchive::key(const std::string& language) const
{
    uLong crc = crc32(0L, index_.data(), uInt(index_.size()));
    char k[128];
    std::snprintf(k, sizeof k, "builder %u; index %u bytes crc %08lx; data %llu bytes; %s", kPackVersion,
                  unsigned(index_.size()), crc, (unsigned long long)data_size_, language.c_str());
    return k;
}

GameTables build_tables(ArchiveSource& src, const std::string& language)
{
    GameArchive a(src);
    return build_tables(a, language);
}

GameTables build_tables(GameArchive& a, const std::string& language)
{
    int lang = language_index(language);
    if (lang < 0) {
        fail("This language is not supported.");
    }
    const ArchiveLayout* l = archive_layout(a.entry_count());
    if (!l) {
        fail("This game version's tables are not known yet (archive with " + std::to_string(a.entry_count()) +
             " entries).");
    }
    GameTables t;
    t.entry_count = uint32_t(a.entry_count());
    t.language = language;
    t.items = items(a, *l, lang);
    if (!l->full) {
        return t;
    }
    if (l->paint) {
        t.item_paint = paint(a, *l);
    }
    t.item_kinds = item_kinds(a, *l);
    t.map_parts = map_parts(a, *l);
    t.map_buildings = buildings(a, *l);
    t.dex_rows = dex_rows(a, *l);
    t.recipes = item_map(a, l->recipes, 1500, 44, 18, 0, l->item_count);
    t.cooking = item_map(a, l->cooking, 101, 20, 0, 4, l->item_count);
    // GetPokedexList: names by table row, placed at each dex slot.
    auto dex_names = text_table(a, l->dex_names + lang, 1024, 8, 1024, "catalog");
    t.dex.assign(1024, "");
    for (int i = 0; i < 1024; i++) {
        if (t.dex_rows[i] != 0xFFFF) {
            t.dex[i] = strip_tags(dex_names[t.dex_rows[i]]);
        }
    }
    t.habitats = text_table(a, l->habitat_names + lang, 501, 12, 501, "catalog");
    for (std::string& h : t.habitats) {
        h = strip_tags(h);
    }
    t.skills = text_table(a, l->skill_names + lang, 61, 8, 64, "player ability");
    t.reactions = text_table(a, l->reaction_names + lang, l->reactions, 8, size_t(l->reactions), "player ability");
    t.photo_ops = text_table(a, l->photo_names + lang, 101, 8, 128, "photo");
    t.frames = text_table(a, l->frame_names + lang, 64, 8, 64, "photo");
    t.filters = text_table(a, l->filter_names + lang, 16, 8, 16, "photo");
    t.villagers = text_table(a, l->villager_names + lang, 1024, 8, 1024, "villager");
    for (std::string& v : t.villagers) {
        v = strip_tags(v);
    }
    t.villagers.insert(t.villagers.begin(), 4, "");
    t.areas = text_table(a, l->area_names + lang, 32, 8, 32, "area");
    for (std::string& v : t.areas) {
        v = strip_tags(v);
    }
    return t;
}

// ---- The pack

namespace
{
void put32(std::vector<uint8_t>& o, uint32_t v)
{
    for (int i = 0; i < 4; i++) {
        o.push_back(uint8_t(v >> (8 * i)));
    }
}
void section(std::vector<uint8_t>& o, const char tag[5], const std::vector<uint8_t>& body)
{
    o.insert(o.end(), tag, tag + 4);
    put32(o, uint32_t(body.size()));
    o.insert(o.end(), body.begin(), body.end());
}
std::vector<uint8_t> strings(const std::vector<std::string>& v)
{
    std::vector<uint8_t> b;
    put32(b, uint32_t(v.size()));
    for (const std::string& s : v) {
        b.insert(b.end(), s.begin(), s.end());
        b.push_back(0);
    }
    return b;
}
std::vector<uint8_t> words(const std::vector<uint16_t>& v)
{
    std::vector<uint8_t> b;
    put32(b, uint32_t(v.size()));
    for (uint16_t w : v) {
        b.push_back(uint8_t(w));
        b.push_back(uint8_t(w >> 8));
    }
    return b;
}
}

std::vector<uint8_t> encode_pack(const GameTables& t, const std::string& key)
{
    std::vector<uint8_t> o = { 'P', 'K', 'H', 'X', 'T', 'B', 'L', '1' };
    put32(o, kPackVersion);
    put32(o, t.entry_count);
    // Every section: 4-byte tag, u32 size, body. Empty tables are left out.
    auto add = [&](const char* tag, const std::vector<uint8_t>& body) {
        if (!body.empty()) {
            section(o, tag, body);
        }
    };
    add("KEY ", std::vector<uint8_t>(key.begin(), key.end()));
    add("LANG", std::vector<uint8_t>(t.language.begin(), t.language.end()));
    add("ITEM", strings(t.items));
    add("PANT", t.item_paint);
    add("KIND", t.item_kinds);
    add("MAPP", t.map_parts);
    add("BLDG", t.map_buildings);
    if (!t.dex_rows.empty()) {
        add("DEXR", words(t.dex_rows));
        add("RECI", words(t.recipes));
        add("COOK", words(t.cooking));
        add("DEXN", strings(t.dex));
        add("HABN", strings(t.habitats));
        add("SKIL", strings(t.skills));
        add("REAC", strings(t.reactions));
        add("PHOT", strings(t.photo_ops));
        add("FRAM", strings(t.frames));
        add("FILT", strings(t.filters));
        add("VILL", strings(t.villagers));
        add("AREA", strings(t.areas));
    }
    section(o, "END.", {});
    return o;
}

std::string pack_key(const std::vector<uint8_t>& p)
{
    if (p.size() < 16 || std::memcmp(p.data(), "PKHXTBL1", 8) != 0 || rd32(p.data() + 8) != kPackVersion) {
        return "";
    }
    size_t at = 16;
    while (p.size() - at >= 8) {
        uint32_t n = rd32(p.data() + at + 4);
        if (n > p.size() - at - 8) {
            return "";
        }
        if (std::memcmp(p.data() + at, "KEY ", 4) == 0) {
            return std::string(reinterpret_cast<const char*>(p.data() + at + 8), n);
        }
        at += 8 + n;
    }
    return "";
}

// ---- PackSource

PackSource::PackSource(std::string pack_folder) : folder_(std::move(pack_folder))
{
    FolderSource f(folder_);
    uint64_t n = f.size(O2N_ROMFS_PACK_INDEX);
    if (n > (64u << 20)) {
        fail("The packed RomFS index is too large.");
    }
    std::vector<uint8_t> ix(static_cast<size_t>(n));
    f.read(O2N_ROMFS_PACK_INDEX, 0, ix.data(), ix.size());
    O2nRomfsPack pi;
    if (!o2n_romfs_pack_begin(&pi, ix.data(), ix.size())) {
        fail(std::string("The packed RomFS cannot be read: ") + pi.wrong);
    }
    parts_.assign(pi.sizes, pi.sizes + pi.parts);
    O2nRomfsPackItem it;
    while (o2n_romfs_pack_item(&pi, &it)) {
        std::string path(it.path, it.path_len);
        File* dst = path == "LI_C0_R.IDX" ? &idx_ : path == "LD_C0_R.BIN" ? &ld_ : nullptr;
        if (dst && !it.dir) {
            *dst = File{ it.offset, it.size, true };
        }
    }
    if (pi.wrong) {
        fail(std::string("The packed RomFS cannot be read: ") + pi.wrong);
    }
}

PackSource::File& PackSource::file(const std::string& name)
{
    File* f = name == "LI_C0_R.IDX" ? &idx_ : name == "LD_C0_R.BIN" ? &ld_ : nullptr;
    if (!f || !f->found) {
        fail("The game file " + name + " was not found. Copy the game's RomFS to the SD card first.");
    }
    return *f;
}

uint64_t PackSource::size(const std::string& name)
{
    return file(name).size;
}

void PackSource::read(const std::string& name, uint64_t off, uint8_t* out, size_t n)
{
    File& f = file(name);
    if (off > f.size || n > f.size - off) {
        fail("Could not read the game file " + name + ".");
    }
    uint64_t at = f.offset + off;
    FolderSource parts(folder_);
    while (n) {
        O2nRomfsPartSpot spot;
        if (!o2n_romfs_part_at(parts_.data(), uint32_t(parts_.size()), at, &spot)) {
            fail("Could not read the game file " + name + ".");
        }
        size_t k = size_t(std::min<uint64_t>(spot.left, n));
        parts.read(std::to_string(spot.part), spot.offset, out, k);
        out += k;
        at += k;
        n -= k;
    }
}

std::unique_ptr<ArchiveSource> open_romfs(const std::string& romfs_folder)
{
    struct stat st;
    std::string pack = romfs_folder + O2N_ROMFS_PACK_SUFFIX;
    if (stat((pack + "/" + O2N_ROMFS_PACK_INDEX).c_str(), &st) == 0) {
        return std::make_unique<PackSource>(pack);
    }
    return std::make_unique<FolderSource>(romfs_folder);
}

// ---- The cached pack

std::string ensure_pack(const std::string& game_folder, const std::string& language, bool* rebuilt)
{
    if (rebuilt) {
        *rebuilt = false;
    }
    static O2nDump d; // large; one build at a time (the editor's worker thread)
    char err[200];
    if (o2n_dump_discover(game_folder.c_str(), &d, err, sizeof err) != 0) {
        fail(std::string("The game files are not on the SD card (") + err + ").");
    }
    if (!d.romfs[0]) {
        fail("The game's RomFS is not on the SD card. Copy the game files first.");
    }
    auto src = open_romfs(d.romfs);
    GameArchive a(*src);
    std::string key = a.key(language);
    std::string dir = game_folder + "/pokohex";
    std::string path = dir + "/pokohex.pack";
    {
        std::FILE* f = std::fopen(path.c_str(), "rb");
        if (f) {
            std::vector<uint8_t> head(4096);
            head.resize(std::fread(head.data(), 1, head.size(), f));
            std::fclose(f);
            if (pack_key(head) == key) {
                return path;
            }
        }
    }
    std::vector<uint8_t> bytes = encode_pack(build_tables(a, language), key);
    mkdir(dir.c_str(), 0777);
    std::string tmp = path + ".tmp";
    std::FILE* f = std::fopen(tmp.c_str(), "wb");
    bool ok = f && std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
    ok = (f && std::fclose(f) == 0) && ok;
    std::remove(path.c_str()); // rename does not replace a file on every SD card driver
    if (!ok || std::rename(tmp.c_str(), path.c_str()) != 0) {
        std::remove(tmp.c_str());
        fail("Could not write the name tables to the SD card.");
    }
    if (rebuilt) {
        *rebuilt = true;
    }
    return path;
}
}
