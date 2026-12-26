// Host test of the PokoHexNX name pack loader (src/save_editor/tables.*),
// with made-up tables only: no game file is read and no game text is used.
// argv[1]: a scratch folder.
#include "tables.hpp"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace o2n::save;

static int failures = 0;
#define CHECK(c)                                                              \
    do {                                                                      \
        if (!(c)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            failures++;                                                       \
        }                                                                     \
    } while (0)

using Bytes = std::vector<uint8_t>;

static GameTables sample(bool full)
{
    GameTables t;
    t.entry_count = full ? 12298 : 11783;
    t.language = "en";
    t.items.assign(4600, "");
    t.items[1] = "Test Stone";
    t.items[1234] = "Sample Chair";
    if (full) {
        t.item_paint.assign(4600, 0);
        t.item_paint[1234] = 5;
        t.item_kinds.assign(4600, 0);
        t.item_kinds[1234] = 2;
        t.item_kinds[1] = kKindRecipe;
        t.map_parts.assign(4096 * 8, 0);
        t.map_buildings.assign(128 * 6, 0);
        t.dex_rows.assign(1024, 0xFFFF);
        t.dex_rows[3] = 7;
        t.recipes.assign(1500, 0);
        t.cooking.assign(101, 0);
        t.dex.assign(1024, "");
        t.dex[3] = "Made-up Mon";
        t.habitats = { "", "Mossy Corner" };
        t.skills = { "Dig Test" };
        t.reactions = { "Wave" };
        t.photo_ops = { "Pose A" };
        t.frames = { "Plain" };
        t.filters = { "Sepia Test" };
        t.villagers = { "", "", "", "", "", "Neighbor" };
        t.areas = { "", "Test Hills" };
    }
    return t;
}

static void put32(Bytes& b, size_t at, uint32_t v)
{
    for (int i = 0; i < 4; i++) {
        b[at + size_t(i)] = uint8_t(v >> (8 * i));
    }
}

static bool write_file(const std::string& path, const Bytes& b)
{
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) {
        return false;
    }
    bool ok = std::fwrite(b.data(), 1, b.size(), f) == b.size();
    return std::fclose(f) == 0 && ok;
}

// Every numeric fallback, as the editors show it without names.
static void check_numeric(const NameTables& n)
{
    CHECK(!n.loaded());
    CHECK(!n.problem().empty());
    CHECK(n.item(1234) == "Item 1234");
    CHECK(n.dex(3) == "Pokedex 3");
    CHECK(n.habitat(1) == "Habitat 1");
    CHECK(n.skill(0) == "Skill 0");
    CHECK(n.reaction(0) == "Reaction 0");
    CHECK(n.photo_op(0) == "Photo op 0");
    CHECK(n.frame(0) == "Frame 0");
    CHECK(n.filter(0) == "Filter 0");
    CHECK(n.villager(5) == "Villager 5");
    CHECK(n.area(1) == "Area 1");
    CHECK(!n.has_paint() && !n.has_map());
}

int main(int argc, char** argv)
{
    std::string dir = argc > 1 ? argv[1] : ".";

    // Good pack, full layout: every table comes back as written.
    Bytes good = encode_pack(sample(true), "key-123");
    {
        GameTables t;
        std::string key, why;
        CHECK(decode_pack(good, t, &key, &why));
        CHECK(why.empty());
        CHECK(key == "key-123");
        GameTables s = sample(true);
        CHECK(t.entry_count == s.entry_count && t.language == s.language);
        CHECK(t.items == s.items && t.item_paint == s.item_paint);
        CHECK(t.map_parts == s.map_parts && t.map_buildings == s.map_buildings);
        CHECK(t.dex_rows == s.dex_rows && t.recipes == s.recipes && t.cooking == s.cooking);
        CHECK(t.dex == s.dex && t.habitats == s.habitats && t.skills == s.skills);
        CHECK(t.reactions == s.reactions && t.photo_ops == s.photo_ops);
        CHECK(t.frames == s.frames && t.filters == s.filters && t.villagers == s.villagers);

        std::string path = dir + "/good.pack";
        CHECK(write_file(path, good));
        NameTables n = NameTables::from_file(path);
        CHECK(n.loaded() && n.problem().empty() && n.key() == "key-123");
        CHECK(n.item(1234) == "Sample Chair");
        CHECK(n.item(2) == "Item 2");       // no name: numeric
        CHECK(n.item(99999) == "Item 99999"); // out of range: numeric
        CHECK(n.item(-1) == "Item -1");
        CHECK(n.dex(3) == "Made-up Mon" && n.dex(4) == "Pokedex 4");
        CHECK(n.habitat(1) == "Mossy Corner" && n.habitat(0) == "Habitat 0");
        CHECK(n.skill(0) == "Dig Test" && n.filter(0) == "Sepia Test");
        CHECK(n.has_paint() && n.has_map());
    }

    // Good pack, item names only (game 1.0.4): other names numeric.
    {
        NameTables n = NameTables::from_bytes(encode_pack(sample(false)));
        CHECK(n.loaded());
        CHECK(n.item(1) == "Test Stone");
        CHECK(n.dex(3) == "Pokedex 3" && n.skill(0) == "Skill 0");
        CHECK(!n.has_paint() && !n.has_map());
    }

    // Missing file.
    check_numeric(NameTables::from_file(dir + "/no-such.pack"));
    // Not loaded at all.
    check_numeric(NameTables());

    // Truncated: every cut of the good pack is refused, never read past.
    {
        size_t refused = 0, cuts = 0;
        for (size_t len = 0; len < good.size(); len += (len < 64 ? 1 : 997)) {
            Bytes cut(good.begin(), good.begin() + long(len));
            NameTables n = NameTables::from_bytes(cut);
            cuts++;
            refused += !n.loaded();
            if (n.loaded() || n.item(1234) != "Item 1234") {
                std::fprintf(stderr, "cut at %zu was accepted\n", len);
            }
        }
        CHECK(refused == cuts);
        std::string path = dir + "/cut.pack";
        CHECK(write_file(path, Bytes(good.begin(), good.end() - 3)));
        check_numeric(NameTables::from_file(path));
    }

    // Wrong format version: refused with the version in the message.
    {
        Bytes v2 = good;
        put32(v2, 8, kPackVersion + 1);
        NameTables n = NameTables::from_bytes(v2);
        check_numeric(n);
        CHECK(n.problem().find(std::to_string(kPackVersion + 1)) != std::string::npos);
    }

    // Other damage: bad magic, bytes after END., a duplicated part, an
    // unknown part, a string count far larger than the part, wrong map size.
    {
        Bytes b = good;
        b[0] = 'X';
        check_numeric(NameTables::from_bytes(b));

        b = good;
        b.push_back(0);
        check_numeric(NameTables::from_bytes(b));

        // The first part after the header is KEY: duplicate it.
        uint32_t klen = uint32_t(b[20]) | uint32_t(b[21]) << 8;
        b = good;
        b.insert(b.begin() + 16, good.begin() + 16, good.begin() + 16 + 8 + long(klen));
        check_numeric(NameTables::from_bytes(b));

        b = good;
        std::memcpy(b.data() + 16, "ZZZZ", 4);
        check_numeric(NameTables::from_bytes(b));

        b = encode_pack(sample(false));
        // KEY is empty (left out), so LANG comes first, then ITEM.
        size_t item = 16 + 8 + 2;
        CHECK(std::memcmp(b.data() + item, "ITEM", 4) == 0);
        put32(b, item + 8, 0xFFFFFFF0u);
        check_numeric(NameTables::from_bytes(b));

        GameTables t = sample(true);
        t.map_parts.resize(100);
        check_numeric(NameTables::from_bytes(encode_pack(t)));

        t = sample(true);
        t.item_paint.resize(10);
        check_numeric(NameTables::from_bytes(encode_pack(t)));

        t = sample(true);
        t.item_kinds.resize(10);
        check_numeric(NameTables::from_bytes(encode_pack(t)));

        t = sample(false);
        t.language = "xx";
        check_numeric(NameTables::from_bytes(encode_pack(t)));
    }

    // Too large file: refused without reading it all in.
    {
        std::string path = dir + "/big.pack";
        Bytes big = good;
        big.resize(kMaxPackBytes + 1, 0);
        CHECK(write_file(path, big));
        check_numeric(NameTables::from_file(path));
        std::remove(path.c_str());
    }

    if (failures) {
        std::printf("TABLES_FAIL %d\n", failures);
        return 1;
    }
    std::printf("TABLES_PASS\n");
    return 0;
}
