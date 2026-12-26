// Host test of the PokoHexNX save fields (src/save_editor/save_fields.*),
// with synthetic files only: no game save and no game table is used. Cases
// marked "PokoHex" are ported from PokoHex.Tests (2de36512).
#include "save_fields.hpp"

#include <zlib.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <set>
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

static bool throws(const std::function<void()>& fn)
{
    try {
        fn();
    } catch (const SaveError&) {
        return true;
    }
    return false;
}

static void put32(uint8_t* p, uint32_t x)
{
    for (int i = 0; i < 4; i++) {
        p[i] = uint8_t(x >> (8 * i));
    }
}
static void put64(uint8_t* p, uint64_t x)
{
    put32(p, uint32_t(x));
    put32(p + 4, uint32_t(x >> 32));
}
static uint32_t get32(const uint8_t* p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24;
}

static std::vector<uint8_t> make_file(FileKind kind, uint32_t version, const std::vector<uint8_t>& raw)
{
    size_t head = header_size(kind);
    uLongf cap = compressBound(raw.size());
    std::vector<uint8_t> z(cap);
    if (compress2(z.data(), &cap, raw.data(), raw.size(), 1) != Z_OK) {
        std::abort();
    }
    std::vector<uint8_t> f(head + cap, 0);
    put32(f.data(), kSaveMagic);
    put32(f.data() + 4, version);
    put32(f.data() + 8, 0x40001);
    put32(f.data() + 0x10, uint32_t(head + cap));
    std::memcpy(f.data() + head, z.data(), cap);
    return f;
}

// Made-up tables: items 1..3999 named, item 1510 paints 3 colours with
// patterns, reactions 1..50, dex rows for 1..300, etc.
struct FakeFacts final : GameFacts {
    std::vector<uint16_t> cook{ 0, 3000, 3000, 3001 };
    bool loaded() const override { return true; }
    uint8_t paint(uint16_t item) const override { return item == 1510 ? 7 : item == 1600 ? 1 : 0; }
    bool item_named(uint16_t item) const override { return item >= 1 && item < 4000; }
    bool reaction_named(int i) const override { return i >= 1 && i <= 50; }
    uint16_t dex_row(int i) const override { return i >= 1 && i <= 300 ? uint16_t(i) : 0xFFFF; }
    bool dex_named(int i) const override { return i != 7; }
    bool habitat_named(int i) const override { return i >= 1 && i <= 200; }
    uint16_t recipe_item(int i) const override { return i >= 1 && i <= 20 ? uint16_t(100 + i) : 0; }
    const std::vector<uint16_t>& cooking() const override { return cook; }
    bool photo_op_named(int i) const override { return i >= 1 && i <= 60; }
    bool frame_named(int i) const override { return i >= 1 && i <= 30; }
    bool filter_named(int i) const override { return i >= 1 && i <= 8; }
    bool item_listed(int i) const override { return i >= 1 && i < 2000; }
};

static const Layout& L(uint32_t v)
{
    const Layout* l = layout_for(v);
    if (!l) {
        std::abort();
    }
    return *l;
}

static std::vector<uint8_t> common_raw(const Layout& l, const std::string& name = "Tess")
{
    std::vector<uint8_t> raw(l.data_size, 0);
    if (l.name) {
        for (int i = 0; i < kNameCount; i++) {
            std::memcpy(raw.data() + l.name + i * kNameSize, name.data(), name.size());
        }
    }
    if (l.coins) {
        put32(raw.data() + l.coins, 82930);
    }
    return raw;
}

static void test_items()
{
    NoFacts none;
    // PokoHex ItemTests.PreserveVariantAndClearSlot
    uint8_t b[kItemSize] = {};
    ItemSlot item(b, nullptr, 0, false, none);
    item.set_raw_value(0x80000194);
    item.set_count(2);
    item.set(404, 99);
    CHECK(item.raw_value() == 0x80000194u);
    CHECK(item.count() == 99);
    // The game's limit is 99; a larger stack that is there already may stay, not grow or shrink above it.
    CHECK(throws([&] { item.set(404, 100); }));
    item.set_count(200);
    item.set(404, 200);
    CHECK(item.count() == 200 && throws([&] { item.set(404, 150); }) && throws([&] { item.set(405, 200); }));
    item.set(1419, 1);
    CHECK(item.raw_value() == 1419u);
    CHECK(throws([&] { item.set(1419, 100); }));
    item.set(1419, 0);
    CHECK(item.raw_value() == 0u && item.count() == 0);
    CHECK(throws([&] { item.set(0x2000, 1); }));

    // New items are registered in the obtained table, known ones kept.
    std::vector<uint8_t> obtained(size_t(L(0x0200017D).obtained_count), 0);
    obtained[1420] = 0x41;
    ItemSlot o(b, obtained.data(), int(obtained.size()), 0, none);
    o.set(1419, 3);
    o.set(1420, 3);
    CHECK(obtained[1419] == 0x43 && obtained[1420] == 0x41 && obtained[0] == 0);

    // PokoHex ItemPaintTests.PreserveFlagsAndValidatePaint
    FakeFacts facts;
    uint8_t c[kItemSize] = {};
    ItemSlot p(c, nullptr, 0, 100, facts);
    p.set_raw_value(0x80000000u | 1510);
    p.set_count(1);
    p.set_paint({ 1, 2, 18, 100 });
    CHECK((p.paint() == ItemPaint{ 0, 2, 18, 100 }));
    CHECK((p.raw_value() & 0x80000000u) == 0x80000000u);
    uint32_t before = p.raw_value();
    CHECK(throws([&] { p.set_paint({ 3, 4, 19, 0 }); }));
    CHECK(p.raw_value() == before);
    p.set_paint({ 1, 2, 18, 0 });
    CHECK((p.paint() == ItemPaint{ 1, 2, 18, 0 }));
    p.set(2340, 60);
    CHECK(p.raw_value() == 2340u);
    CHECK(throws([&] { p.set_paint({ 1, 0, 0, 0 }); }));
    CHECK(p.raw_value() == 2340u);
    // One colour, no patterns: colour 2 and pattern refused or ignored.
    p.set(1600, 1);
    CHECK(throws([&] { p.set_paint({ 0, 0, 0, 5 }); }));
    p.set_paint({ 4, 9, 0, 0 });
    CHECK((p.paint() == ItemPaint{ 4, 0, 0, 0 }));
    // The version sets how many patterns there are.
    p.set(1510, 1);
    CHECK(throws([&] { p.set_paint({ 0, 0, 0, 101 }); }));
    ItemSlot more(c, nullptr, 0, 150, facts);
    more.set_paint({ 0, 0, 0, 150 });
    CHECK(more.paint().pattern == 150 && ((more.raw_value() >> 13) & 255) == 181);
    CHECK(throws([&] { more.set_paint({ 0, 0, 0, 151 }); }));
    // Paint off for the layout (1.0.4): nothing paints.
    ItemSlot q(c, nullptr, 0, 0, facts);
    q.set(1510, 1);
    CHECK(q.paint_count() == 0 && throws([&] { q.set_paint({ 1, 0, 0, 0 }); }));
}

static void test_common_201()
{
    FakeFacts facts;
    const Layout& l = L(0x0200017D);
    auto raw = common_raw(l);
    // A villager, a home, a filled first copy that differs (kept).
    raw[5 * kVillagerSize + 3] = 9;
    raw[5 * kVillagerSize + 0x11] = 0x34;
    raw[5 * kVillagerSize + 0x12] = 0x12;
    uint8_t* home = raw.data() + l.villager_home + 5 * kVillagerHomeSize;
    home[0] = 2;
    home[1] = 0x22;
    home[2] = 0x11;
    home[3] = 4;
    home[6] = 0xFE;
    home[7] = 0xFF;
    std::memcpy(raw.data() + l.name + 8 * kNameSize, "Other", 5);
    auto file = make_file(FileKind::Common, l.version, raw);
    CommonSave s = CommonSave::open(file.data(), file.size(), facts);

    // PokoHex LifeCoinTests.EditAndRoundTripLifeCoins
    CHECK(s.has_coins() && s.life_coins() == 82930);
    s.set_life_coins(999999);
    CHECK(throws([&] { s.set_life_coins(-1); }) && throws([&] { s.set_life_coins(1000000); }));
    CHECK(s.life_coins() == 999999);

    // Name: every copy equal to the old one changes, the other is kept.
    CHECK(s.player_name() == "Tess");
    CHECK(throws([&] { s.set_player_name(""); }));
    CHECK(throws([&] { s.set_player_name("   "); }));
    CHECK(throws([&] { s.set_player_name("a\nb"); }));
    CHECK(throws([&] { s.set_player_name("\xC3"); }));
    CHECK(throws([&] { s.set_player_name(std::string(25, 'x')); }));
    s.set_player_name(std::string(24, 'y'));
    s.set_player_name("D\xC3\xA9 Ko\xE3\x81\x82");
    CHECK(s.player_name() == "D\xC3\xA9 Ko\xE3\x81\x82");
    CHECK(std::memcmp(s.data().data() + l.name + 8 * kNameSize, "Other\0", 6) == 0);
    CHECK(s.data()[l.name + 7 * kNameSize + 9] == 0); // the longer name's tail cleared

    // Bag
    s.item(0).set(1510, 5);
    s.item(0).set_paint({ 3, 1, 2, 0 });
    CHECK(s.data()[l.obtained + 1510] == 0x43);
    CHECK(throws([&] { s.item(130); }));

    // Villagers
    CHECK(s.villager_count() == 1050);
    CHECK(s.villager_empty(4) && !s.villager_empty(5));
    CHECK(s.friendship(5) == 0x1234);
    s.set_friendship(5, 500);
    CHECK(s.friendship(5) == 500);
    s.set_name_conversation_done(5, true);
    CHECK(s.name_conversation_done(5));
    auto h = s.villager_home(5);
    CHECK(h.type == 2 && h.unique_id == 0x1122 && h.stage == 4 && h.x == -2);
    CHECK(throws([&] { s.friendship(1050); }));

    // Flags
    CHECK(!s.flag(9));
    s.set_flag(9, true);
    CHECK(s.flag(9) && s.data()[l.flags + 1] == 2);
    s.set_flag(9, false);
    CHECK(!s.flag(9) && throws([&] { s.flag(0); }) && throws([&] { s.flag(250); }));
    // The bag grows with the flags 63 to 66; the largest one decides.
    CHECK(s.bag_open() == 20);
    s.set_flag(63, true);
    CHECK(s.bag_open() == 30);
    s.set_flag(66, true);
    CHECK(s.bag_open() == 120);
    s.set_flag(63, false);
    s.set_flag(66, false);

    // Abilities: learning fills the first empty wheel slot; Surf needs its flag.
    s.learn_skill(2);
    CHECK(s.skill_learned(2) && s.skill_slot(0) == 2);
    s.learn_skill(10);
    CHECK(s.skill_learned(10) && (s.data()[l.flags + 7] & 1));
    CHECK(throws([&] { s.learn_skill(7); }));
    s.learn_skill(12);
    CHECK(s.skill_slot(1) == 12);
    s.set_skill_slot(0, 12); // swaps with slot 1
    CHECK(s.skill_slot(0) == 12 && s.skill_slot(1) == 2);
    CHECK(throws([&] { s.set_skill_slot(2, 5); })); // not learned
    s.learn_reaction(3);
    s.learn_reaction(4);
    CHECK(s.reaction_slot(0) == 3 && s.reaction_slot(1) == 4);
    CHECK(throws([&] { s.learn_reaction(60); }));
    s.set_reaction_slot(1, 3);
    CHECK(s.reaction_slot(0) == 4 && s.reaction_slot(1) == 3);
    CHECK(!s.can_unlock_food_boost(3));
    CHECK(throws([&] { s.unlock_liquid_absorption(); }));
    s.learn_skill(3);
    s.unlock_liquid_absorption();
    s.unlock_food_boost(3);
    CHECK(s.liquid_absorption_unlocked() && s.food_boost_unlocked(3));
    CHECK(throws([&] { s.unlock_food_boost(10); })); // Dive first
    s.unlock_dive();
    s.unlock_food_boost(10);
    CHECK(s.food_boost_unlocked(10));

    // Catalogue
    CHECK(s.catalogue_state(CatalogueType::Pokedex, 5) == 0);
    CHECK(throws([&] { s.catalogue_state(CatalogueType::Pokedex, 7); })); // unnamed
    s.unlock(CatalogueType::Pokedex, 5, true);
    CHECK(s.catalogue_state(CatalogueType::Pokedex, 5) == 1);
    s.unlock(CatalogueType::Pokedex, 5);
    CHECK(s.catalogue_state(CatalogueType::Pokedex, 5) == 2);
    s.unlock_all(CatalogueType::Crafting);
    CHECK(s.catalogue_state(CatalogueType::Crafting, 20) == 2);
    CHECK(s.data()[l.recipe + 20 * kRecipeSize + 2] == 20); // learned order 1..20
    s.unlock_all(CatalogueType::Cooking);
    CHECK(s.cooking_variants(3000) == (std::vector<int>{ 1, 2 }));
    CHECK(s.catalogue_state(CatalogueType::Cooking, 3001) == 2 && s.data()[l.cooking + 2] == 0);
    s.unlock_all(CatalogueType::Habitats);
    CHECK(s.catalogue_state(CatalogueType::Habitats, 200) == 2);
    CHECK(!s.catalogue_public(CatalogueType::Habitats, 201));
    // The collection
    s.unlock_all(CatalogueType::Frames);
    s.unlock(CatalogueType::Filters, 8);
    s.unlock(CatalogueType::Items, 77);
    CHECK(s.style_unlocked(30, false) && s.style_unlocked(8, true) && !s.style_unlocked(7, true));
    CHECK(s.data()[l.photo_history + 128 + 31] == 0 && s.data()[l.photo_history + 128 + 64 + 8] == 1);
    CHECK(s.data()[l.obtained + 77] == 0x43 && s.data()[l.obtained + 78] == 0);
    CHECK(!s.catalogue_public(CatalogueType::Items, 2400) && !s.catalogue_public(CatalogueType::Filters, 9));

    // Photo history and styles
    s.set_photo_completed(12, true);
    CHECK(s.photo_completed(12));
    CHECK(s.style_unlocked(0, false) && !s.style_unlocked(3, true));

    // Write, reopen: every change stays.
    CHECK(s.edited());
    auto out = s.write();
    CommonSave r = CommonSave::open(out.data(), out.size(), facts);
    CHECK(r.life_coins() == 999999);
    CHECK(r.player_name() == "D\xC3\xA9 Ko\xE3\x81\x82");
    CHECK(r.item(0).id() == 1510 && r.item(0).count() == 5 && (r.item(0).paint() == ItemPaint{ 3, 1, 2, 0 }));
    CHECK(r.friendship(5) == 500 && r.skill_slot(0) == 12 && r.photo_completed(12));
    CHECK(r.catalogue_state(CatalogueType::Habitats, 200) == 2);
}

static void test_other_versions()
{
    NoFacts none;
    // PokoHex LifeCoinTests.LifeCoinsUnavailableOnOlderLayout
    const Layout& old = L(0x02000046);
    auto raw = common_raw(old);
    auto file = make_file(FileKind::Common, old.version, raw);
    CommonSave s = CommonSave::open(file.data(), file.size(), none);
    CHECK(!s.has_coins() && throws([&] { s.life_coins(); }) && throws([&] { s.set_life_coins(1); }));
    CHECK(s.player_name() == "Tess");
    s.item(3).set(404, 2);
    CHECK(s.item(3).count() == 2 && s.item(3).paint_count() == 0);
    CHECK(!s.has_villagers() && throws([&] { s.friendship(0); }));
    CHECK(!s.has_abilities() && throws([&] { s.learn_skill(1); }));
    CHECK(!s.has_flags() && throws([&] { s.flag(1); }) && s.bag_open() == 120);
    CHECK(!s.has_catalogue() && throws([&] { s.unlock_all(CatalogueType::Pokedex); }));
    CHECK(!s.has_photo_history() && throws([&] { s.photo_completed(1); }));

    // 3.0.0: name, coins, bag and the obtained list are on; the rest stays off until proven.
    const Layout& v3 = L(0x02000258);
    std::vector<uint8_t> raw3(v3.data_size, 0);
    std::memcpy(raw3.data() + v3.name, "Tess", 4);
    put32(raw3.data() + v3.coins, 1200);
    auto f3 = make_file(FileKind::Common, v3.version, raw3);
    CommonSave t = CommonSave::open(f3.data(), f3.size(), none);
    CHECK(t.player_name() == "Tess" && t.life_coins() == 1200 && t.has_coins());
    CHECK(!t.edited());
    t.item(119).set(9, 2);
    t.set_life_coins(1300);
    t.set_player_name("Robin");
    {
        std::vector<uint8_t> w = t.write();
        CommonSave back = CommonSave::open(w.data(), w.size(), none);
        CHECK(back.item(119).id() == 9 && back.item(119).count() == 2);
        CHECK(back.life_coins() == 1300 && back.player_name() == "Robin");
    }
    // The obtained list has 6000 ids on 3.0.0 and 4600 on 2.0.1; the byte behind it is kept.
    for (uint32_t version : { 0x02000258u, 0x0200017Du }) {
        const Layout& v = L(version);
        auto f = make_file(FileKind::Common, version, common_raw(v));
        CommonSave c = CommonSave::open(f.data(), f.size(), none);
        c.item(0).set(uint16_t(v.obtained_count - 1), 1);
        CHECK(c.data()[v.obtained + size_t(v.obtained_count) - 1] == 0x43);
        c.item(1).set(uint16_t(v.obtained_count), 1);
        CHECK(c.data()[v.obtained + size_t(v.obtained_count)] == 0);
    }
    CHECK(v3.obtained_count == 6000 && L(0x0200017D).obtained_count == 4600);
    // Photo ops on 3.0.0.
    t.set_photo_completed(3, true);
    CHECK(t.photo_completed(3) && t.data()[v3.photo_history + 3] == 1 && !t.photo_completed(4));
    CHECK(L(0x0200017D).paint_patterns == 100 && v3.paint_patterns == 150);
    CHECK(t.has_villagers() && v3.villager_count == 1050 && t.has_photo_history());
    CHECK(t.has_catalogue() && t.has_abilities() && t.has_flags() && v3.reactions == 255);
    {
        // 3.0.0 abilities: 255 reactions, so the reaction wheel starts 255 bytes after them.
        FakeFacts facts;
        CommonSave c = CommonSave::open(f3.data(), f3.size(), facts);
        c.learn_skill(10);
        CHECK(c.data()[v3.abilities + 10 * kSkillSize + 4] == 1 && (c.data()[v3.flags + 7] & 1));
        c.learn_reaction(30);
        const size_t reactions = v3.abilities + size_t(kSkillCount * kSkillSize + kSkillWheel);
        CHECK(c.data()[reactions + 30] == 1);
        bool on_wheel = false;
        for (int k = 0; k < kReactionWheel; k++) {
            on_wheel = on_wheel || c.data()[reactions + 255 + size_t(k) * 2] == 30;
        }
        CHECK(on_wheel && c.reaction_slot(0) == 30);
        CHECK(abilities_size(v3) == size_t(kSkillCount * kSkillSize + kSkillWheel + 255 + kReactionWheel * 2));
    }
    {
        // 3.0.0 catalogue: dex, habitats and recipes at their places; cooking off.
        FakeFacts facts;
        CommonSave c = CommonSave::open(f3.data(), f3.size(), facts);
        c.unlock(CatalogueType::Pokedex, 5);
        CHECK(c.data()[v3.pokedex + 5] == 3);
        c.unlock_all(CatalogueType::Habitats);
        CHECK(c.data()[v3.habitat + 200 * kHabitatSize] == 3 && c.data()[v3.habitat] == 0);
        c.unlock_all(CatalogueType::Crafting);
        CHECK(c.data()[v3.recipe + 20 * kRecipeSize + 4] == 2 && c.data()[v3.recipe + 20 * kRecipeSize + 2] == 20);
        if (v3.cooking == 0) {
            CHECK(!c.catalogue_public(CatalogueType::Cooking, 3000));
            auto before = c.data();
            c.unlock_all(CatalogueType::Cooking);
            CHECK(c.data() == before);
        } else {
            c.unlock_all(CatalogueType::Cooking);
            CHECK(c.catalogue_state(CatalogueType::Cooking, 3000) == 2 && c.data()[v3.cooking + 1] == 1);
        }
    }

    // Unknown version, wrong size, unreadable name: refused.
    auto bad = make_file(FileKind::Common, 0x02000999, raw);
    CHECK(throws([&] { CommonSave::open(bad.data(), bad.size(), none); }));
    auto small = make_file(FileKind::Common, L(0x0200017D).version, raw);
    CHECK(throws([&] { CommonSave::open(small.data(), small.size(), none); }));
    auto noname = raw;
    std::memset(noname.data() + old.name, 'x', kNameSize);
    auto nf = make_file(FileKind::Common, old.version, noname);
    CHECK(throws([&] { CommonSave::open(nf.data(), nf.size(), none); }));

    // A game version knows its own saves by its build ID.
    for (const Layout& l : layouts()) {
        CHECK(layout_of_game(l.game) == (*l.game ? &l : nullptr));
    }
    CHECK(!layout_of_game("0123456789abcdef0123456789abcdef"));

    // The layout table: offsets inside the data, names and coins apart.
    for (const Layout& l : layouts()) {
        for (size_t off : { l.name, l.inventory, l.villager_home, l.abilities, l.flags, l.coins, l.photo_history,
                            l.pokedex, l.habitat, l.recipe, l.cooking, l.obtained }) {
            CHECK(off < l.data_size);
        }
        CHECK((l.obtained != 0) == (l.obtained_count != 0));
        CHECK(l.obtained + size_t(l.obtained_count) <= l.data_size);
    }
}

static void test_photos()
{
    FakeFacts facts;
    const Layout& l = L(0x0200017D);
    auto craw = common_raw(l);
    craw[l.photo_history + 12] = 1;
    auto cf = make_file(FileKind::Common, l.version, craw);
    CommonSave common = CommonSave::open(cf.data(), cf.size(), facts);

    const size_t meta = size_t(PhotoSave::kSlots) * 4;
    const size_t pool_size = meta + size_t(PhotoSave::kSlots) * PhotoSave::kEntrySize;
    const size_t pool = pool_size + 8;
    const size_t pool_len = size_t(PhotoSave::kSlots) * PhotoSave::kImageSize;
    std::vector<uint8_t> raw(PhotoSave::kDataSize, 0);
    for (int i = 0; i < PhotoSave::kSlots; i++) {
        std::memset(raw.data() + meta + i * PhotoSave::kEntrySize, 0xFF, 8);
    }
    put64(raw.data() + pool_size, pool_len);
    put64(raw.data() + pool + pool_len + 8, PhotoSave::kImageSize);
    // Entry 2: op 12, kind 1, image slot 7 with a tiny JPEG.
    uint8_t* e = raw.data() + meta + 2 * PhotoSave::kEntrySize;
    put64(e, 7);
    put32(e + 20, 12);
    e[25] = 1;
    const uint8_t jpeg[] = { 0xFF, 0xD8, 1, 2, 0xFF, 0xD9 };
    put32(raw.data() + 7 * 4, sizeof jpeg);
    std::memcpy(raw.data() + pool + 7 * PhotoSave::kImageSize, jpeg, sizeof jpeg);
    // Entry 4: op 13, unsupported kind.
    e = raw.data() + meta + 4 * PhotoSave::kEntrySize;
    put64(e, 8);
    put32(e + 20, 13);
    e[25] = 2;
    auto pf = make_file(FileKind::Screenshot, PhotoSave::kVersion, raw);
    PhotoSave photos = PhotoSave::open(pf.data(), pf.size());

    CHECK(photos.entry_empty(0) && !photos.entry_empty(2));
    CHECK(photos.image(2) == std::vector<uint8_t>(jpeg, jpeg + sizeof jpeg));
    CHECK(photos.image(4).empty() && photos.image(0).empty());

    PhotoOps ops(common, photos, facts);
    CHECK(ops.photos_of(12) == std::vector<int>{ 2 });
    CHECK(ops.can_reset(12) && !ops.can_reset(13) && !ops.can_reset(14) && !ops.can_reset(61));
    CHECK(throws([&] { ops.reset(13); }));
    ops.reset(12);
    CHECK(photos.entry_empty(2) && !common.photo_completed(12));
    ops.undo();
    CHECK(!photos.entry_empty(2) && common.photo_completed(12) && photos.entry_op(2) == 12);
    ops.redo();
    CHECK(photos.entry_empty(2) && !common.photo_completed(12));
    auto out = photos.write();
    PhotoSave r = PhotoSave::open(out.data(), out.size());
    CHECK(r.entry_empty(2) && r.entry_kind(4) == 2);

    // A photo save whose pool size is not the known one: refused.
    put64(raw.data() + pool_size, pool_len + 1);
    auto bad = make_file(FileKind::Screenshot, PhotoSave::kVersion, raw);
    CHECK(throws([&] { PhotoSave::open(bad.data(), bad.size()); }));
    (void)get32;
}

int main()
{
    test_items();
    test_common_201();
    test_other_versions();
    test_photos();
    if (failures) {
        std::printf("SAVE_FIELDS_FAIL %d\n", failures);
        return 1;
    }
    std::printf("SAVE_FIELDS_PASS\n");
    return 0;
}
