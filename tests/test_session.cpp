// Host test of the PokoHexNX editing session (src/save_editor/session.*),
// with made-up saves, backups and names only: no game file is used.
// argv[1]: a scratch folder.
#include "session.hpp"

#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include "jksv_zip.hpp"

using namespace o2n::save;
using Bytes = std::vector<uint8_t>;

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
static void p16(Bytes& v, uint16_t x)
{
    v.push_back(uint8_t(x));
    v.push_back(uint8_t(x >> 8));
}
static void p32(Bytes& v, uint32_t x)
{
    p16(v, uint16_t(x));
    p16(v, uint16_t(x >> 16));
}

static Bytes make_file(uint32_t version, const Bytes& raw)
{
    size_t head = header_size(FileKind::Common);
    uLongf cap = compressBound(raw.size());
    Bytes z(cap);
    if (compress2(z.data(), &cap, raw.data(), raw.size(), 1) != Z_OK) {
        std::abort();
    }
    Bytes f(head + cap, 0);
    put32(f.data(), kSaveMagic);
    put32(f.data() + 4, version);
    put32(f.data() + 8, 0x40001);
    put32(f.data() + 0x10, uint32_t(head + cap));
    std::memcpy(f.data() + head, z.data(), cap);
    return f;
}

// Stored entries only: enough for the session (the writer's own test covers deflated ones).
static void write_zip(const std::string& path, const std::vector<std::pair<std::string, Bytes>>& items)
{
    std::FILE* f = std::fopen(path.c_str(), "wb");
    Bytes cd;
    uint32_t at = 0;
    for (const auto& it : items) {
        uint32_t crc = uint32_t(crc32(0L, it.second.data(), uInt(it.second.size())));
        Bytes h;
        p32(h, 0x04034b50);
        p16(h, 20);
        p16(h, 0);
        p16(h, 0);
        p16(h, 0x6000);
        p16(h, 0x5992);
        p32(h, crc);
        p32(h, uint32_t(it.second.size()));
        p32(h, uint32_t(it.second.size()));
        p16(h, uint16_t(it.first.size()));
        p16(h, 0);
        h.insert(h.end(), it.first.begin(), it.first.end());
        std::fwrite(h.data(), 1, h.size(), f);
        std::fwrite(it.second.data(), 1, it.second.size(), f);
        p32(cd, 0x02014b50);
        p16(cd, 0x031e);
        p16(cd, 20);
        p16(cd, 0);
        p16(cd, 0);
        p16(cd, 0x6000);
        p16(cd, 0x5992);
        p32(cd, crc);
        p32(cd, uint32_t(it.second.size()));
        p32(cd, uint32_t(it.second.size()));
        p16(cd, uint16_t(it.first.size()));
        p16(cd, 0);
        p16(cd, 0);
        p16(cd, 0);
        p16(cd, 0);
        p32(cd, 0x81a40000);
        p32(cd, at);
        cd.insert(cd.end(), it.first.begin(), it.first.end());
        at += uint32_t(h.size() + it.second.size());
    }
    std::fwrite(cd.data(), 1, cd.size(), f);
    Bytes e;
    p32(e, 0x06054b50);
    p16(e, 0);
    p16(e, 0);
    p16(e, uint16_t(items.size()));
    p16(e, uint16_t(items.size()));
    p32(e, uint32_t(cd.size()));
    p32(e, at);
    p16(e, 0);
    std::fwrite(e.data(), 1, e.size(), f);
    std::fclose(f);
}

static Bytes slurp(const std::string& p)
{
    Bytes b;
    std::FILE* f = std::fopen(p.c_str(), "rb");
    if (!f) {
        return b;
    }
    int c;
    while ((c = std::fgetc(f)) != EOF) {
        b.push_back(uint8_t(c));
    }
    std::fclose(f);
    return b;
}

int main(int argc, char** argv)
{
    std::string dir = argc > 1 ? argv[1] : ".";
    std::string jk = dir + "/jksv";
    mkdir(jk.c_str(), 0777);
    std::system(("rm -f '" + jk + "'/*").c_str());

    // A layout with name, coins and bag (the version every field is known for).
    const Layout* full = nullptr;
    const Layout* bare = nullptr;
    for (const Layout& l : layouts()) {
        if (!full && l.name && l.coins && l.inventory) {
            full = &l;
        }
        if (!bare && !l.coins) {
            bare = &l;
        }
    }
    CHECK(full != nullptr);
    if (!full) {
        std::printf("SESSION_FAIL no layout\n");
        return 1;
    }
    Bytes raw(full->data_size, 0);
    for (int i = 0; i < kNameCount; i++) {
        std::memcpy(raw.data() + full->name + size_t(i) * kNameSize, "Tess", 4);
    }
    put32(raw.data() + full->coins, 1200);
    Bytes common = make_file(full->version, raw);
    Bytes other = { 'k', 'e', 'e', 'p' };
    std::string src = jk + "/2026-12-18_10-00-00.zip";
    write_zip(src, { { "G00/CMNDAT.BIN", common }, { "G00/OTHER.BIN", other } });
    Bytes src_before = slurp(src);

    // Names: made up, item 5 named.
    GameTables t;
    t.entry_count = 12298;
    t.language = "en";
    t.items.assign(4600, "");
    t.items[5] = "Test Pebble";
    t.items[99] = "Test Twig";
    NameTables names = NameTables::from_bytes(encode_pack(t));
    CHECK(names.loaded());

    auto s = EditSession::open(src, names);
    CHECK(s->common().life_coins() == 1200);
    CHECK(s->common().player_name() == "Tess");
    CHECK(s->pending().empty());
    int on = 0;
    for (const auto& g : s->groups()) {
        on += g.available;
    }
    CHECK(on >= 3);

    // Edits make one line per field; going back to the old value drops it.
    s->set_life_coins(5000);
    s->set_life_coins(6000);
    CHECK(s->pending().size() == 1 && s->pending()[0].what == "Life Coins: 1200 -> 6000");
    s->set_life_coins(1200);
    CHECK(s->pending().empty());
    s->set_life_coins(7000);
    s->set_player_name("Robin");
    s->set_item(0, 5, 3);
    s->set_item(1, 99, 1);
    CHECK(s->pending().size() == 4);
    CHECK(s->pending()[2].what == "Bag Slot 1: empty -> Test Pebble x3");
    CHECK(s->pending()[3].what == "Bag Slot 2: empty -> Test Twig x1");
    // Refused edits leave the list alone.
    CHECK(throws([&] { s->set_life_coins(-1); }));
    CHECK(throws([&] { s->set_item(0, 5, 300); }));
    CHECK(throws([&] { s->set_item(0, 98, 1); }));   // in the table, without a name
    CHECK(throws([&] { s->set_item(0, 5000, 1); })); // behind it
    CHECK(throws([&] { s->need_item(0, 70000); }));  // not cut to 16 bits
    CHECK(throws([&] { s->set_player_name(""); }));
    CHECK(s->pending().size() == 4);

    // Any edit can be taken back: the last one, or all of one line.
    CHECK(s->undo() == "Bag Slot 2" && s->pending().size() == 3);
    s->set_item(1, 99, 2);
    s->set_item(0, 99, 4);
    CHECK(s->goes_with("bag 0").empty() && s->pending().size() == 4);
    CHECK(s->drop("bag 0").empty());
    CHECK(s->pending().size() == 3 && s->pending()[2].what == "Bag Slot 2: empty -> Test Twig x2");
    CHECK(s->common().life_coins() == 7000 && s->common().player_name() == "Robin");
    if (full->obtained) { // nothing is left of it, not even the mark in the list of items
        CHECK(const_cast<CommonSave&>(s->common()).data()[full->obtained + 5] == 0);
    }

    // Discard takes back all.
    s->discard();
    CHECK(s->pending().empty() && s->common().life_coins() == 1200);
    CHECK(const_cast<CommonSave&>(s->common()).data() == raw);
    CHECK(throws([&] { s->save_copy(); })); // nothing to save

    // Save: a new file next to the source, the source unchanged, the copy holds the edits.
    s->set_life_coins(7000);
    s->set_item(0, 5, 3);
    std::string copy = s->save_copy();
    CHECK(s->pending().empty());
    CHECK(copy != src && copy.find("-pokohexnx-") != std::string::npos);
    CHECK(slurp(src) == src_before);
    // Later edits begin at the copy.
    CHECK(!s->can_undo());
    s->set_life_coins(9);
    s->discard();
    CHECK(s->common().life_coins() == 7000);
    {
        auto c = EditSession::open(copy, names);
        CHECK(c->common().life_coins() == 7000);
        CHECK(c->common().player_name() == "Tess");
        ZipArchive z(copy);
        const ZipEntry* o = z.find("G00/OTHER.BIN");
        CHECK(o && z.read(*o, 64) == other);
    }

    // Paint: only what the item has room for, in the line of its slot; another count keeps it.
    {
        GameTables pt = t;
        pt.item_paint.assign(pt.items.size(), 0);
        pt.item_paint[5] = 2 | 4; // two colors, patterns
        pt.item_paint[99] = 1;
        NameTables pn = NameTables::from_bytes(encode_pack(pt));
        auto p = EditSession::open(src, pn);
        p->set_item(0, 5, 1);
        p->set_item(1, 99, 1);
        p->set_paint(0, { 2, 3, 0, 0 });
        CHECK(p->pending()[0].what == "Bag Slot 1: empty -> Test Pebble x1 (Red / Blue)");
        p->set_paint(0, { 0, 3, 0, 12 });
        p->set_item(0, 5, 7);
        CHECK(p->pending()[0].what == "Bag Slot 1: empty -> Test Pebble x7 (Pattern 12 / Blue)");
        CHECK(throws([&] { p->set_paint(0, { 19, 0, 0, 0 }); }) && throws([&] { p->set_paint(1, { 0, 0, 0, 1 }); }));
        CHECK(throws([&] { p->set_paint(2, { 1, 0, 0, 0 }); })); // an empty slot
        // Moving takes the paint along; slots that the player doesn't have yet stay empty.
        p->swap_slots(0, 1);
        CHECK(p->pending()[1].what == "Bag Slot 2: empty -> Test Pebble x7 (Pattern 12 / Blue)");
        p->swap_slots(1, 5);
        CHECK(p->pending().size() == 2 && p->pending()[1].what.find("Bag Slot 6: empty -> Test Pebble x7") == 0);
        CHECK(throws([&] { p->swap_slots(0, 20); }) && throws([&] { p->set_item(20, 5, 1); }));
        CHECK(throws([&] { p->set_item(kMainInventoryCount, 5, 1); }));
        p->undo();
        p->undo();
        p->set_item(0, 99, 7);
        CHECK(p->pending()[0].what == "Bag Slot 1: empty -> Test Twig x7");
    }

    // Without names: numeric item text, editing still works.
    {
        NameTables none;
        auto n = EditSession::open(src, none);
        n->set_item(0, 5, 2);
        CHECK(n->pending().size() == 1 && n->pending()[0].what == "Bag Slot 1: empty -> Item 5 x2");
        if (full->obtained_count) {
            const uint16_t last = uint16_t(full->obtained_count - 1);
            n->set_item(1, last, 1);
            CHECK(throws([&] { n->set_item(1, uint16_t(last + 1), 1); }));
        }
    }

    // Open-time checks: all pass on the made-up save, numbers only.
    {
        auto c = EditSession::open(src, names);
        CHECK(!c->checks().empty());
        bool all_ok = true;
        for (const auto& k : c->checks()) {
            all_ok = all_ok && k.ok;
            CHECK(k.detail.find("Tess") == std::string::npos);
        }
        CHECK(all_ok && c->available("Bag") && c->available("Catalog"));
    }
    // A bag stack with count 0 fails its check: the bag is off for that save, the rest stays.
    {
        Bytes r = raw;
        r[full->inventory + 5 * 3] = 7; // item 7, count 0
        std::string p = jk + "/odd-bag.zip";
        write_zip(p, { { "G00/CMNDAT.BIN", make_file(full->version, r) } });
        auto c = EditSession::open(p, names);
        CHECK(!c->available("Bag") && c->available("Life Coins"));
        CHECK(throws([&] { c->set_item(0, 5, 1); }));
        c->set_life_coins(5);
        CHECK(c->pending().size() == 1);
        unlink(p.c_str());
    }
    // An item in the bag that the obtained list does not mark: the bag is off too.
    if (full->obtained) {
        Bytes r = raw;
        r[full->inventory] = 5;
        r[full->inventory + 4] = 1;
        std::string p = jk + "/unmarked.zip";
        write_zip(p, { { "G00/CMNDAT.BIN", make_file(full->version, r) } });
        auto c = EditSession::open(p, names);
        CHECK(!c->available("Bag"));
        r[full->obtained + 5] = 0x43;
        write_zip(p, { { "G00/CMNDAT.BIN", make_file(full->version, r) } });
        CHECK(EditSession::open(p, names)->available("Bag"));
        unlink(p.c_str());
    }
    // Surf learned without its permission flag: abilities are off for that save, the bag stays.
    if (full->abilities && full->flags) {
        Bytes r = raw;
        r[full->abilities + 10 * kSkillSize + 4] = 1;
        std::string p = jk + "/odd-abil.zip";
        write_zip(p, { { "G00/CMNDAT.BIN", make_file(full->version, r) } });
        auto c = EditSession::open(p, names);
        CHECK(!c->available("Abilities") && !c->available("Function flags") && c->available("Bag"));
        r[full->flags + 7] |= 1;
        write_zip(p, { { "G00/CMNDAT.BIN", make_file(full->version, r) } });
        CHECK(EditSession::open(p, names)->available("Abilities"));
        unlink(p.c_str());
    }
    // Villagers: friendship within 0..170, name talks as one line; a villager without a home turns them off.
    if (full->villager_count) {
        Bytes r = raw;
        for (int v : { 3, 8 }) {
            r[size_t(v) * kVillagerSize + 1] = 0x6a;            // the record's id: not empty
            r[size_t(v) * kVillagerSize + 0x11] = 20;           // friendship 20
            r[full->villager_home + size_t(v) * kVillagerHomeSize] = 1;
        }
        std::string p = jk + "/vill.zip";
        write_zip(p, { { "G00/CMNDAT.BIN", make_file(full->version, r) } });
        auto c = EditSession::open(p, names);
        CHECK(c->available("Villagers") && c->villagers() == (std::vector<int>{ 3, 8 }));
        c->set_friendship(3, 170);
        CHECK(throws([&] { c->set_friendship(3, 171); }) && throws([&] { c->set_friendship(4, 5); }));
        c->finish_name_talks();
        CHECK(c->pending().size() == 2);
        if (c->pending().size() == 2) {
            CHECK(c->pending()[0].what == "Villager 3, friendship: 20 -> 170");
            CHECK(c->pending()[1].what == "Name Talks: 0 of 2 done -> 2 of 2 done");
        }
        // Everyone at once: one line, and the line of the one changed before follows it.
        c->discard();
        c->set_friendship(3, 50);
        c->max_friendships();
        CHECK(c->pending().size() == 2 && c->pending()[0].what == "Villager 3, friendship: 20 -> 170");
        CHECK(c->pending().size() == 2 && c->pending()[1].what == "Everyone's Friendship: 0 of 2 at 170 -> 2 of 2 at 170");
        c->drop("friendships");
        CHECK(c->common().friendship(3) == 50 && c->common().friendship(8) == 20);
        c->finish_name_talk(8);
        CHECK(c->name_talks_text() == "1 of 2 done" && throws([&] { c->finish_name_talk(4); }));
        r[full->villager_home + 8 * kVillagerHomeSize] = 0;    // villager 8 loses its home
        write_zip(p, { { "G00/CMNDAT.BIN", make_file(full->version, r) } });
        auto o = EditSession::open(p, names);
        CHECK(!o->available("Villagers") && o->available("Bag"));
        CHECK(throws([&] { o->set_friendship(3, 5); }));
        unlink(p.c_str());
    }
    // Moves and reactions: one pending line each.
    if (full->abilities && full->flags) {
        GameTables rt = t;
        rt.dex_rows.assign(1024, 0xFFFF); // the pack keeps these tables only with dex rows
        rt.reactions.assign(128, "");
        for (int i = 1; i <= 5; i++) {
            rt.reactions[size_t(i)] = "Wave";
        }
        NameTables rn = NameTables::from_bytes(encode_pack(rt));
        auto c = EditSession::open(src, rn);
        c->learn_skill(1);
        c->learn_all_reactions();
        CHECK(c->pending().size() == 4); // move, move wheel, reactions, reaction wheel
        if (c->pending().size() == 4) {
            CHECK(c->pending()[0].what.find("not learned -> learned") != std::string::npos);
            CHECK(c->pending()[2].what == "Reactions: 0 of 5 learned -> 5 of 5 learned");
        }
        // One reaction, and every move, each as a step of its own.
        c->discard();
        c->learn_reaction(3);
        CHECK(c->pending().size() == 2 && c->pending()[0].what == "Reaction Wave: not learned -> learned");
        CHECK(c->reactions_text() == "1 of 5 learned" && throws([&] { c->learn_reaction(6); }));
        c->learn_all_skills();
        CHECK(c->skills_text() == "10 of 10 learned" && c->common().skill_learned(11));
        c->undo();
        CHECK(c->skills_text() == "0 of 10 learned" && c->common().reaction_learned(3));
        // Wheels: swap, empty, refusals; moving back leaves no line.
        auto w = EditSession::open(src, rn);
        w->learn_skill(1);
        w->learn_skill(2);
        w->learn_skill(3);
        CHECK(w->skill_wheel(0) == 1 && w->skill_wheel(1) == 2 && w->skill_wheel(2) == 3);
        size_t base = w->pending().size();
        w->set_skill_wheel(0, 2); // 2 is on slot 1: they swap
        CHECK(w->skill_wheel(0) == 2 && w->skill_wheel(1) == 1);
        w->set_skill_wheel(0, 1);
        CHECK(w->skill_wheel(0) == 1 && w->skill_wheel(1) == 2);
        w->set_skill_wheel(3, 0);
        CHECK(w->pending().size() == base);
        CHECK(throws([&] { w->set_skill_wheel(3, 6); }));  // not learned
        CHECK(throws([&] { w->set_skill_wheel(3, 10); })); // not a wheel move
        CHECK(throws([&] { w->set_skill_wheel(8, 1); }));  // no such slot
        w->set_skill_wheel(2, 0);
        w->set_skill_wheel(4, 3); // the same moves with an empty place between them: also a change
        CHECK(w->pending()[1].what.find(", -, -, ") != std::string::npos);
        w->set_skill_wheel(4, 0);
        CHECK(w->skill_wheel(2) == 0 && w->wheel_name(false, 0) == "empty");
        // Reaction wheel
        w->learn_all_reactions();
        CHECK(w->reaction_wheel(0) == 1 && w->reaction_wheel(4) == 5);
        w->set_reaction_wheel(0, 5);
        CHECK(w->reaction_wheel(0) == 5 && w->reaction_wheel(4) == 1);
        CHECK(throws([&] { w->set_reaction_wheel(1, 99); }) && throws([&] { w->set_reaction_wheel(24, 1); }));
        // Dive, Liquid absorption, food boost: refused until the move is learned
        CHECK(throws([&] { w->unlock_dive(); }) && !w->dive_unlocked());
        CHECK(!w->can_unlock_food_boost(10) && throws([&] { w->unlock_food_boost(10); }));
        CHECK(throws([&] { w->unlock_food_boost(2); })); // no boost for this move
        w->unlock_liquid_absorption();
        CHECK(w->liquid_absorption_unlocked());
        w->learn_skill(10);
        w->unlock_dive();
        CHECK(w->dive_unlocked() && w->can_unlock_food_boost(10));
        w->unlock_food_boost(10);
        // Without the move, what needs it goes, too.
        std::vector<std::string> with = w->goes_with("skill 10");
        CHECK(with.size() == 2 && with[0] == "Dive: locked -> unlocked" && w->dive_unlocked());
        w->drop("skill 10");
        CHECK(!w->dive_unlocked() && !w->food_boost_unlocked(10) && w->liquid_absorption_unlocked());
        w->learn_skill(10);
        w->unlock_dive();
        w->unlock_food_boost(10);
        w->unlock_food_boost(1);
        CHECK(w->food_boost_unlocked(10) && w->food_boost_unlocked(1));
        bool dive_line = false, liquid_line = false, boost_lines = false;
        for (const auto& pc : w->pending()) {
            dive_line |= pc.what == "Dive: locked -> unlocked";
            liquid_line |= pc.what == "Liquid Absorption: locked -> unlocked";
            boost_lines |= pc.what.find("Food Boost (") == 0;
        }
        CHECK(dive_line && liquid_line && boost_lines);
        // Upgrades: a larger bag has the smaller ones, too; never down; some need another first.
        auto u = EditSession::open(src, rn);
        CHECK(u->common().bag_open() == 20 && !u->common().handy_bag_open());
        CHECK(throws([&] { u->set_item(25, 5, 1); }));
        u->set_bag_step(3);
        CHECK(u->common().bag_open() == 90 && u->common().flag(63) && u->common().flag(64) && !u->common().flag(66));
        CHECK(u->pending()[0].what == "Bag Size: 20 slots -> 90 slots" && throws([&] { u->set_bag_step(2); }));
        u->set_item(25, 5, 1);
        CHECK(throws([&] { u->unlock_upgrade(Upgrade::Patterns); }) && throws([&] { u->unlock_upgrade(Upgrade::Waterfall); }));
        u->unlock_upgrade(Upgrade::Painting);
        u->unlock_upgrade(Upgrade::Patterns);
        u->unlock_upgrade(Upgrade::HandyBag);
        u->set_item(kMainInventoryCount + 9, 5, 1);
        u->set_pp_step(4);
        CHECK(u->pending().size() == 7 && u->common().flag(102) && u->common().flag(105));
        CHECK(u->goes_with("bag size").size() == 1); // the item in slot 26
        u->drop("flag 79");
        CHECK(!u->upgrade_unlocked(Upgrade::Patterns) && u->upgrade_unlocked(Upgrade::HandyBag) && u->pending().size() == 5);
        // Learned wheel on a save written and read back
        std::string wp = jk + "/wheel.zip";
        write_zip(wp, { { "G00/CMNDAT.BIN", make_file(full->version, raw) } });
        auto w2 = EditSession::open(wp, rn);
        w2->learn_skill(1);
        w2->learn_skill(3);
        w2->unlock_liquid_absorption();
        w2->set_skill_wheel(0, 3);
        std::string saved = w2->save_copy();
        auto w3 = EditSession::open(saved, rn);
        CHECK(w3->skill_wheel(0) == 3 && w3->skill_wheel(1) == 1 && w3->liquid_absorption_unlocked());
        unlink(saved.c_str());
        unlink(wp.c_str());
    }
    // Catalogue: counts, unlock all as one pending line; a dex entry on an unknown id turns it off.
    {
        GameTables ct = t;
        ct.dex_rows.assign(1024, 0xFFFF);
        ct.dex.assign(1024, "");
        for (int i = 1; i <= 3; i++) {
            ct.dex_rows[size_t(i)] = uint16_t(i);
            ct.dex[size_t(i)] = "Mon";
        }
        NameTables cn = NameTables::from_bytes(encode_pack(ct));
        auto c = EditSession::open(src, cn);
        CatalogueCount n = c->catalogue(CatalogueType::Pokedex);
        CHECK(n.total == 3 && n.full == 0);
        c->unlock_all(CatalogueType::Pokedex);
        c->unlock_all(CatalogueType::Pokedex); // nothing is left: no second step to take back
        CHECK(c->catalogue(CatalogueType::Pokedex).full == 3);
        CHECK(c->pending().size() == 1 && c->pending()[0].what == "Pokedex: 0 registered, 0 seen of 3 -> 3 registered, 0 seen of 3");
        // One entry at a time, with names; partial; undo one step.
        auto e = EditSession::open(src, cn);
        auto ids = e->catalogue_entries(CatalogueType::Pokedex);
        CHECK(ids == (std::vector<int>{ 1, 2, 3 }));
        CHECK(e->entry_name(CatalogueType::Pokedex, 2) == "Mon" && e->entry_state(CatalogueType::Pokedex, 2) == "not yet");
        CHECK(e->can_unlock_entry(CatalogueType::Pokedex, 2, true));
        e->unlock_entry(CatalogueType::Pokedex, 2, true);
        CHECK(e->entry_state(CatalogueType::Pokedex, 2) == "seen");
        e->unlock_entry(CatalogueType::Pokedex, 2);
        e->unlock_entry(CatalogueType::Pokedex, 3);
        CHECK(e->catalogue(CatalogueType::Pokedex).full == 2);
        CHECK(e->pending().size() == 2);
        CHECK(!e->can_unlock_entry(CatalogueType::Pokedex, 2) && throws([&] { e->unlock_entry(CatalogueType::Pokedex, 2); }));
        CHECK(throws([&] { e->unlock_entry(CatalogueType::Pokedex, 500); }));
        CHECK(!e->can_unlock_entry(CatalogueType::Habitats, 1)); // no names for habitats
        CHECK(e->undo() == "Pokedex, Mon");
        CHECK(e->entry_state(CatalogueType::Pokedex, 3) == "not yet" && e->pending().size() == 1);
        e->undo();
        CHECK(e->entry_state(CatalogueType::Pokedex, 2) == "seen" && e->can_undo());
        e->undo();
        CHECK(e->pending().empty() && !e->can_undo() && throws([&] { e->undo(); }));
        e->unlock_all(CatalogueType::Pokedex);
        e->unlock_all(CatalogueType::Pokedex); // nothing is left: no second step to take back
        e->undo();
        CHECK(!e->can_undo());
        CHECK(e->pending().empty() && e->catalogue(CatalogueType::Pokedex).full == 0);
        Bytes r = raw;
        r[full->pokedex + 9] = 3; // id 9 is not in the game's list
        std::string p = jk + "/odd-dex.zip";
        write_zip(p, { { "G00/CMNDAT.BIN", make_file(full->version, r) } });
        auto o = EditSession::open(p, cn);
        CHECK(!o->available("Catalog") && o->available("Bag"));
        CHECK(throws([&] { o->unlock_all(CatalogueType::Pokedex); }));
        unlink(p.c_str());
    }

    // The list of items: never what teaches a recipe or is an outfit, nor what has no real name.
    {
        GameTables it = t;
        it.item_kinds.assign(it.items.size(), 0);
        it.items[6] = "Test Chair";
        it.items[7] = "Test Hat";
        it.items[8] = "???";
        it.item_kinds[5] = 1;
        it.item_kinds[6] = kKindRecipe;
        it.item_kinds[7] = 19;
        it.item_kinds[8] = 2;
        it.item_kinds[99] = 7;
        NameTables in = NameTables::from_bytes(encode_pack(it));
        auto c = EditSession::open(src, in);
        CHECK(c->catalogue_entries(CatalogueType::Items) == (std::vector<int>{ 5, 99 }));
        c->unlock_all(CatalogueType::Items);
        CHECK(c->pending().size() == 1 && c->pending()[0].what == "Items Obtained: 0 obtained of 2 -> 2 obtained of 2");
        c->undo();
        c->set_item(0, 6, 1);
        CHECK(c->pending().size() == 1 && c->pending()[0].what == "Bag Slot 1: empty -> Test Chair (Recipe) x1");
    }

    // A backup without the common save, and a damaged one, are refused.
    std::string empty = jk + "/no-common.zip";
    write_zip(empty, { { "G00/OTHER.BIN", other } });
    CHECK(throws([&] { EditSession::open(empty, names); }));
    std::string bad = jk + "/bad.zip";
    {
        Bytes b = src_before;
        b.resize(b.size() / 2);
        std::FILE* f = std::fopen(bad.c_str(), "wb");
        std::fwrite(b.data(), 1, b.size(), f);
        std::fclose(f);
    }
    CHECK(throws([&] { EditSession::open(bad, names); }));

    // A version without Life Coins says so and refuses the edit.
    if (bare) {
        Bytes r2(bare->data_size, 0);
        std::string p2 = jk + "/bare.zip";
        write_zip(p2, { { "G00/CMNDAT.BIN", make_file(bare->version, r2) } });
        auto b2 = EditSession::open(p2, names);
        bool coins_off = false;
        for (const auto& g : b2->groups()) {
            if (std::string(g.name) == "Life Coins") {
                coins_off = !g.available;
            }
        }
        CHECK(coins_off);
        CHECK(throws([&] { b2->set_life_coins(5); }));
        CHECK(b2->pending().empty());
    }

    if (failures) {
        std::printf("SESSION_FAIL %d\n", failures);
        return 1;
    }
    std::printf("SESSION_PASS\n");
    return 0;
}
