// Translated from PokoHex (berichan, GPL-3.0), commit 2de36512: see
// save_fields.hpp for the files.
#include "save_fields.hpp"

#include <algorithm>
#include <cstring>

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
uint64_t rd64(const uint8_t* p)
{
    return uint64_t(rd32(p)) | uint64_t(rd32(p + 4)) << 32;
}
void wr16(uint8_t* p, uint16_t v)
{
    p[0] = uint8_t(v);
    p[1] = uint8_t(v >> 8);
}
void wr32(uint8_t* p, uint32_t v)
{
    wr16(p, uint16_t(v));
    wr16(p + 2, uint16_t(v >> 16));
}

[[noreturn]] void fail(const std::string& why)
{
    throw SaveError(why);
}

// Code points of a UTF-8 string; false when it is not valid UTF-8.
bool utf8_points(const std::string& s, std::vector<uint32_t>& out)
{
    for (size_t i = 0; i < s.size();) {
        unsigned char c = s[i];
        int n = c < 0x80 ? 0 : (c >> 5) == 6 ? 1 : (c >> 4) == 14 ? 2 : (c >> 3) == 30 ? 3 : -1;
        if (n < 0 || s.size() - i <= size_t(n)) {
            return false;
        }
        uint32_t cp = n == 0 ? c : n == 1 ? (c & 0x1F) : n == 2 ? (c & 0x0F) : (c & 0x07);
        for (int k = 1; k <= n; k++) {
            unsigned char d = s[i + k];
            if ((d >> 6) != 2) {
                return false;
            }
            cp = cp << 6 | (d & 0x3F);
        }
        static const uint32_t min[] = { 0, 0x80, 0x800, 0x10000 };
        if (cp < min[n] || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
            return false;
        }
        out.push_back(cp);
        i += n + 1;
    }
    return true;
}

bool is_control(uint32_t cp)
{
    return cp < 0x20 || (cp >= 0x7F && cp <= 0x9F);
}

bool is_space(uint32_t cp)
{
    return cp == ' ' || (cp >= 0x09 && cp <= 0x0D) || cp == 0x85 || cp == 0xA0 || cp == 0x1680 ||
           (cp >= 0x2000 && cp <= 0x200A) || cp == 0x2028 || cp == 0x2029 || cp == 0x202F ||
           cp == 0x205F || cp == 0x3000;
}

const std::vector<Layout> kLayouts = {
    // 1.0.4: name and bag only.
    { 0x02000046, "1.0.4", "", 0x3EF3DC, 0x3ECF92, 0x3ED7C1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    // 2.0.1: everything PokoHex edits.
    { 0x0200017D, "2.0.1", "76a489f3bd3642fa5e18bd83d32c98ba", 0x470CED, 0x46E0E5, 0x46ECEA, 1050, 0x79824, 0x405047, 0x220F04, 0x46D080,
      0x467E5E, 0x426EFF, 0x4256FF, 0x3FCB4C, 0x3FEE74, 0x402ED9, 4600, 100 },
    // 3.0.0: name, bag, Life Coins and the obtained list, checked against a test save
    // (pair a) and the 3.0.0 save map (2026-12-18): the bag keeps 2.0.1's distance
    // from the end; the obtained list is the one place where every bag item is marked;
    // the coins are the shown value, found once.
    // Paint (2026-12-23): 2.0.1's bits. On test islands every painted item in a storage box fits
    // its part row's colours and patterns; the pattern table has 150 (2.0.1: 100).
    // Obtained list length (2026-12-23): 6000 ids. The bytes behind the list lie 1400 further
    // than in 2.0.1, and a test save has items above 4600 marked.
    // Photo ops, frames, filters (2026-12-23): the place Pokopia-Editor (cycalo, GPL-3.0) names;
    // on test saves the frames and filters every player starts with are there, as in 2.0.1.
    // Catalogue (2026-12-18): dex and habitats fit the 3.0.0 id lists at one place only (one byte
    // before the estimate); the learned recipes there are numbered 1..N without a gap. Cooking:
    // by structure only (the block from the recipes to the obtained list is 0x638D bytes in
    // both versions, and 2.0.1 keeps cooking right after the recipes); a test save has
    // cooked nothing, so the open-time check (check_layout) confirms it on other saves.
    // Abilities (2026-12-18): skills at the known place (the wheel holds exactly the learned
    // skills; 255 reactions, m_emoteHistory_v2). Function flags 0x227DEA: the one
    // place in reach where the named flags (17, 76, 10, 55, 101) are all set, none
    // above 249, and the Surf / Glide permissions match the learned skills 10 / 11.
    // Villagers (2026-12-18): 2.0.1's places hold in 3.0.0 (records of 374 bytes from the start,
    // homes at 0x79824; the game's home table has the same place and 1050 entries in
    // both). On a test save all 64 villagers have a home record at the same index.
    { 0x02000258, "3.0.0", "24b7f2793553d9d274609fdd0db4b90f", 0x47BAA5, 0x478A9A, 0x479AA2, 1050, 0x79824, 0x40F911, 0x227DEA, 0x477A35, 0x4727A7,
      0x431848, 0x430048, 0x406E9E, 0x4091C6, 0x40D22B, 6000, 150, 255 },
};
}

const std::vector<Layout>& layouts()
{
    return kLayouts;
}

const Layout* layout_for(uint32_t version)
{
    for (const Layout& l : kLayouts) {
        if (l.version == version) {
            return &l;
        }
    }
    return nullptr;
}

const Layout* layout_of_game(const std::string& build)
{
    for (const Layout& l : kLayouts) {
        if (!build.empty() && l.game == build) {
            return &l;
        }
    }
    return nullptr;
}

// ---- ItemSlot (Structures/Item.cs)

uint32_t ItemSlot::raw_value() const
{
    return rd32(raw_);
}

void ItemSlot::set_raw_value(uint32_t v)
{
    wr32(raw_, v);
    // New items also need an entry in the collection.
    uint32_t id = v & kItemIdMask;
    if (obtained_ && id != 0 && id < uint32_t(obtained_count_) && obtained_[id] == 0) {
        obtained_[id] = kObtained;
    }
}

void ItemSlot::set_id(uint16_t id)
{
    if (id > kItemIdMask) {
        fail("Choose an item from the list.");
    }
    set_raw_value((raw_value() & ~kItemIdMask) | id);
}

void ItemSlot::set(uint16_t id, int count)
{
    const bool as_it_is = id == this->id() && count == this->count();
    if (id > kItemIdMask || count < 0 || (count > kStackMax && !as_it_is)) {
        fail("Choose an item and a count from 0 to " + std::to_string(kStackMax) + ".");
    }
    if (id == 0 || count == 0) {
        std::memset(raw_, 0, kItemSize);
        return;
    }
    // Variant and placement bits belong to the old item.
    if (this->id() != id) {
        set_raw_value(0);
    }
    set_id(id);
    set_count(uint8_t(count));
}

void ItemSlot::swap_with(ItemSlot& other)
{
    std::swap_ranges(raw_, raw_ + kItemSize, other.raw_);
}

int ItemSlot::paint_count() const
{
    return paint_patterns_ ? facts_.paint(id()) & 3 : 0;
}

bool ItemSlot::allows_pattern() const
{
    return paint_patterns_ && (facts_.paint(id()) & 4) != 0;
}

ItemPaint ItemSlot::paint() const
{
    // Patterns share the first colour byte: 32 selects pattern 1.
    uint32_t v = raw_value();
    uint16_t first = uint16_t((v >> 13) & 255);
    ItemPaint p;
    p.color1 = first < 32 ? first : 0;
    p.color2 = uint16_t((v >> 21) & 31);
    p.color3 = uint16_t((v >> 26) & 31);
    p.pattern = first < 32 ? 0 : uint16_t(first - 31);
    return p;
}

void ItemSlot::set_paint(const ItemPaint& p)
{
    if (paint() == p) {
        return;
    }
    int count = paint_count();
    if (empty() || count == 0) {
        fail("This item cannot be painted.");
    }
    if (p.pattern > paint_patterns_ || (p.pattern != 0 && !allows_pattern())) {
        fail("Select a supported pattern.");
    }
    if ((p.pattern == 0 && p.color1 > kPaintColors) || (count > 1 && p.color2 > kPaintColors) ||
        (count > 2 && p.color3 > kPaintColors)) {
        fail("Select a supported color.");
    }
    uint32_t first = p.pattern == 0 ? p.color1 : uint32_t(p.pattern) + 31;
    uint32_t r = (raw_value() & ~0x001FE000u) | (first << 13);
    if (count > 1) {
        r = (r & ~0x03E00000u) | uint32_t(p.color2) << 21;
    }
    if (count > 2) {
        r = (r & ~0x7C000000u) | uint32_t(p.color3) << 26;
    }
    set_raw_value(r);
}

// ---- CommonSave (Save/SaveFile.cs)

CommonSave CommonSave::open(const uint8_t* file, size_t size, const GameFacts& facts)
{
    uint32_t v = peek_version(FileKind::Common, file, size);
    const Layout* l = layout_for(v);
    if (!l) {
        fail("This save version is not supported.");
    }
    CommonSave s(Container::open(FileKind::Common, file, size, l->data_size), l, facts);
    if (l->name) {
        (void)s.player_name(); // as PokoHex: a save whose name cannot be read is refused
    }
    return s;
}

uint8_t* CommonSave::at(size_t off, size_t n)
{
    if (off > c_.data().size() || n > c_.data().size() - off) {
        fail("A field lies outside the save data.");
    }
    return c_.data().data() + off;
}

const uint8_t* CommonSave::at(size_t off, size_t n) const
{
    if (off > c_.data().size() || n > c_.data().size() - off) {
        fail("A field lies outside the save data.");
    }
    return c_.data().data() + off;
}

void CommonSave::need(size_t off, const char* what) const
{
    if (off == 0) {
        fail(std::string(what) + " is not available for this game version yet.");
    }
}

std::string CommonSave::read_name(size_t off) const
{
    const uint8_t* p = at(off, kNameSize);
    const void* end = std::memchr(p, 0, kNameSize);
    if (!end) {
        fail("The player name is not terminated.");
    }
    std::string s(reinterpret_cast<const char*>(p), size_t(static_cast<const uint8_t*>(end) - p));
    std::vector<uint32_t> cps;
    if (!utf8_points(s, cps)) {
        fail("The player name is not valid text.");
    }
    return s;
}

size_t CommonSave::name_offset() const
{
    for (int i = 0; i < kNameCount; i++) {
        size_t off = layout_->name + size_t(i) * kNameSize;
        if (*at(off, 1) != 0) {
            return off;
        }
    }
    return layout_->name;
}

std::string CommonSave::player_name() const
{
    need(layout_->name, "The player name");
    return read_name(name_offset());
}

void CommonSave::set_player_name(const std::string& name)
{
    need(layout_->name, "The player name");
    std::vector<uint32_t> cps;
    if (!utf8_points(name, cps)) {
        fail("Enter the name as valid text.");
    }
    bool blank = std::all_of(cps.begin(), cps.end(), is_space);
    if (cps.empty() || blank || std::any_of(cps.begin(), cps.end(), is_control)) {
        fail("Enter a name without control characters.");
    }
    if (name.size() >= size_t(kNameSize)) {
        fail("The name must fit in " + std::to_string(kNameSize - 1) + " UTF-8 bytes.");
    }
    std::string old = player_name();
    // Every copy that held the old name (the game keeps it mirrored).
    for (int i = 0; i < kNameCount; i++) {
        size_t off = layout_->name + size_t(i) * kNameSize;
        if (read_name(off) != old) {
            continue;
        }
        uint8_t* p = at(off, kNameSize);
        std::memset(p, 0, kNameSize);
        std::memcpy(p, name.data(), name.size());
    }
}

int32_t CommonSave::life_coins() const
{
    need(layout_->coins, "Life Coin editing");
    return int32_t(rd32(at(layout_->coins, 4)));
}

void CommonSave::set_life_coins(int32_t coins)
{
    need(layout_->coins, "Life Coin editing");
    if (coins < 0 || coins > kLifeCoinsMax) {
        fail("Enter Life Coins from 0 to " + std::to_string(kLifeCoinsMax) + ".");
    }
    wr32(at(layout_->coins, 4), uint32_t(coins));
}

ItemSlot CommonSave::item(int slot)
{
    need(layout_->inventory, "The bag");
    if (slot < 0 || slot >= kInventoryCount) {
        fail("Choose a bag slot.");
    }
    uint8_t* obtained = layout_->obtained ? at(layout_->obtained, size_t(layout_->obtained_count)) : nullptr;
    return ItemSlot(at(layout_->inventory + size_t(slot) * kItemSize, kItemSize), obtained,
                    layout_->obtained_count, layout_->paint_patterns, *facts_);
}

// ---- Villagers (Structures/Villager.cs, VillagerHome.cs)

static void villager_index(const Layout& l, int i)
{
    if (l.villager_count == 0) {
        fail("Villager editing is not available for this game version yet.");
    }
    if (i < 0 || i >= l.villager_count) {
        fail("Choose a villager.");
    }
}

bool CommonSave::villager_empty(int i) const
{
    villager_index(*layout_, i);
    const uint8_t* p = at(size_t(i) * kVillagerSize, kVillagerSize);
    return std::all_of(p + 1, p + 17, [](uint8_t b) { return b == 0; });
}

uint16_t CommonSave::friendship(int i) const
{
    villager_index(*layout_, i);
    return rd16(at(size_t(i) * kVillagerSize + 0x11, 2));
}

void CommonSave::set_friendship(int i, uint16_t v)
{
    villager_index(*layout_, i);
    wr16(at(size_t(i) * kVillagerSize + 0x11, 2), v);
}

uint16_t CommonSave::thank_points(int i) const
{
    villager_index(*layout_, i);
    return rd16(at(size_t(i) * kVillagerSize + 0x13, 2));
}

uint8_t CommonSave::present_level(int i) const
{
    villager_index(*layout_, i);
    return *at(size_t(i) * kVillagerSize + 0x15, 1);
}

bool CommonSave::waiting_for_present(int i) const
{
    villager_index(*layout_, i);
    return *at(size_t(i) * kVillagerSize + 0x16, 1) != 0;
}

bool CommonSave::name_conversation_done(int i) const
{
    villager_index(*layout_, i);
    return *at(size_t(i) * kVillagerSize + 0xC4, 1) != 0;
}

void CommonSave::set_name_conversation_done(int i, bool v)
{
    villager_index(*layout_, i);
    *at(size_t(i) * kVillagerSize + 0xC4, 1) = v ? 1 : 0;
}

CommonSave::Home CommonSave::villager_home(int i) const
{
    villager_index(*layout_, i);
    const uint8_t* p = at(layout_->villager_home + size_t(i) * kVillagerHomeSize, kVillagerHomeSize);
    return Home{ p[0], p[3], rd16(p + 1), int16_t(rd16(p + 6)), int16_t(rd16(p + 8)), int16_t(rd16(p + 10)) };
}

// ---- Function flags (Structures/FunctionFlags.cs)

uint8_t* CommonSave::flags_bytes()
{
    need(layout_->flags, "Flag editing");
    return at(layout_->flags, kFlagsSize);
}

const uint8_t* CommonSave::flags_bytes() const
{
    need(layout_->flags, "Flag editing");
    return at(layout_->flags, kFlagsSize);
}

bool CommonSave::flag(int index) const
{
    if (index < 1 || index >= kFlagCount) {
        fail("Choose a flag.");
    }
    return (flags_bytes()[index >> 3] & (1 << (index & 7))) != 0;
}

int CommonSave::upgrade_step(int first_flag) const
{
    // As the game counts the bag (3.0.0, main+0x317ac8) and the PP (main+0x329040).
    for (int step = kUpgradeSteps; step > 0; step--) {
        if (flag(first_flag + step - 1)) {
            return step;
        }
    }
    return 0;
}

void CommonSave::set_flag(int index, bool value)
{
    if (index < 1 || index >= kFlagCount) {
        fail("Choose a flag.");
    }
    uint8_t& b = flags_bytes()[index >> 3];
    uint8_t mask = uint8_t(1 << (index & 7));
    b = value ? uint8_t(b | mask) : uint8_t(b & ~mask);
}

// ---- Abilities (Structures/PlayerAbilities.cs, Skill.cs, Reaction.cs)

uint8_t* CommonSave::abil()
{
    need(layout_->abilities, "Ability editing");
    need(layout_->flags, "Ability editing");
    return at(layout_->abilities, abilities_size(*layout_));
}

const uint8_t* CommonSave::abil() const
{
    need(layout_->abilities, "Ability editing");
    need(layout_->flags, "Ability editing");
    return at(layout_->abilities, abilities_size(*layout_));
}

namespace
{
constexpr int kWheelAt = kSkillCount * kSkillSize;
constexpr int kReactionsAt = kWheelAt + kSkillWheel;
int reaction_wheel_at(const Layout& l)
{
    return kReactionsAt + l.reactions;
}
}

bool CommonSave::reaction_public(int i) const
{
    // The game's list has the reactions with a name, and no others (tables_build.hpp).
    return i >= 1 && i < layout_->reactions && facts_->reaction_named(i);
}

uint32_t CommonSave::skill_uses(int i) const
{
    if (i < 0 || i >= kSkillCount) {
        fail("Choose a move.");
    }
    return rd32(abil() + i * kSkillSize);
}

bool CommonSave::skill_bit(int i) const
{
    if (i < 0 || i >= kSkillCount) {
        fail("Choose a move.");
    }
    return (abil()[i * kSkillSize + 4] & 1) != 0;
}

bool CommonSave::skill_learned(int i) const
{
    if (!skill_public(i) || !skill_bit(i)) {
        return false;
    }
    const uint8_t* f = flags_bytes();
    return i == 10 ? (f[7] & 1) != 0 : i == 11 ? (f[7] & 2) != 0 : true;
}

void CommonSave::learn_skill(int i)
{
    if (!skill_public(i)) {
        fail("Choose a move from the list.");
    }
    // Surf and Glide also need their separate permission flags.
    if (i == 10) {
        flags_bytes()[7] |= 1;
    } else if (i == 11) {
        flags_bytes()[7] |= 2;
    }
    if (skill_bit(i)) {
        return;
    }
    abil()[i * kSkillSize + 4] |= 1;
    if (skill_on_wheel(i)) {
        uint8_t* wheel = abil() + kWheelAt;
        if (std::find(wheel, wheel + kSkillWheel, uint8_t(i)) == wheel + kSkillWheel) {
            uint8_t* empty = std::find(wheel, wheel + kSkillWheel, uint8_t(0));
            if (empty != wheel + kSkillWheel) {
                set_skill_slot(int(empty - wheel), uint8_t(i));
            }
        }
    }
}

bool CommonSave::reaction_learned(int i) const
{
    if (i < 0 || i >= layout_->reactions) {
        fail("Choose a reaction.");
    }
    return (abil()[kReactionsAt + i] & 1) != 0;
}

void CommonSave::learn_reaction(int i)
{
    if (!reaction_public(i)) {
        fail("Choose a reaction from the list.");
    }
    if (reaction_learned(i)) {
        return;
    }
    abil()[kReactionsAt + i] |= 1;
    int empty = -1;
    for (int s = 0; s < kReactionWheel; s++) {
        int id = reaction_slot(s);
        if (id == i) {
            return;
        }
        if (id == 0 && empty < 0) {
            empty = s;
        }
    }
    if (empty >= 0) {
        set_reaction_slot(empty, uint8_t(i));
    }
}

uint8_t CommonSave::skill_slot(int slot) const
{
    if (slot < 0 || slot >= kSkillWheel) {
        fail("Choose a wheel slot.");
    }
    return abil()[kWheelAt + slot];
}

void CommonSave::set_skill_slot(int slot, uint8_t skill)
{
    uint8_t previous = skill_slot(slot);
    if (previous == skill) {
        return;
    }
    if (skill != 0 && (!skill_on_wheel(skill) || !skill_bit(skill))) {
        fail("Choose a learned wheel move or leave the slot empty.");
    }
    uint8_t* wheel = abil() + kWheelAt;
    if (skill != 0) {
        uint8_t* other = std::find(wheel, wheel + kSkillWheel, skill);
        if (other != wheel + kSkillWheel) {
            *other = previous;
        }
    }
    wheel[slot] = skill;
}

uint8_t CommonSave::reaction_slot(int slot) const
{
    if (slot < 0 || slot >= kReactionWheel) {
        fail("Choose a wheel slot.");
    }
    return abil()[reaction_wheel_at(*layout_) + slot * 2];
}

void CommonSave::set_reaction_slot(int slot, uint8_t reaction)
{
    uint8_t previous = reaction_slot(slot);
    if (previous == reaction) {
        return;
    }
    if (reaction != 0 && (!reaction_public(reaction) || !reaction_learned(reaction))) {
        fail("Choose a learned reaction or leave the slot empty.");
    }
    uint8_t* d = abil() + reaction_wheel_at(*layout_);
    if (reaction != 0) {
        for (int i = 0; i < kReactionWheel; i++) {
            if (i == slot || reaction_slot(i) != reaction) {
                continue;
            }
            // Move both saved bytes with the reaction when swapping slots.
            std::swap(d[slot * 2], d[i * 2]);
            std::swap(d[slot * 2 + 1], d[i * 2 + 1]);
            return;
        }
    }
    d[slot * 2] = reaction;
    d[slot * 2 + 1] = 0;
}

bool CommonSave::dive_unlocked() const
{
    return (flags_bytes()[18] & 16) != 0;
}

void CommonSave::unlock_dive()
{
    if (!skill_learned(10)) {
        fail("Learn the swimming move (skill 10) first.");
    }
    flags_bytes()[18] |= 16;
}

bool CommonSave::liquid_absorption_unlocked() const
{
    return (flags_bytes()[6] & 64) != 0;
}

void CommonSave::unlock_liquid_absorption()
{
    if (!skill_bit(3)) {
        fail("Learn the water move (skill 3) first.");
    }
    flags_bytes()[6] |= 64;
}

bool CommonSave::food_boost_unlocked(int i) const
{
    const uint8_t* f = flags_bytes();
    switch (i) {
    case 1:
        return (f[8] & 128) != 0;
    case 3:
        return (f[9] & 2) != 0;
    case 4:
        // Food availability (flag 74) and the extra effect (125) are separate.
        return (f[9] & 4) != 0 && (f[15] & 32) != 0;
    case 5:
        return (f[9] & 1) != 0;
    case 10:
        return skill_learned(10) && dive_unlocked() && (f[19] & 2) != 0;
    default:
        return false;
    }
}

bool CommonSave::can_unlock_food_boost(int i) const
{
    return has_food_boost(i) && skill_learned(i) && (i != 10 || dive_unlocked());
}

void CommonSave::unlock_food_boost(int i)
{
    if (!has_food_boost(i)) {
        fail("Choose a move with a food boost.");
    }
    if (!skill_learned(i)) {
        fail("Learn the move first.");
    }
    if (i == 10 && !dive_unlocked()) {
        fail("Unlock Dive first.");
    }
    uint8_t* f = flags_bytes();
    switch (i) {
    case 1:
        f[8] |= 128;
        break;
    case 3:
        f[9] |= 2;
        break;
    case 4:
        if (!skill_bit(4)) {
            fail("Learn the rock move (skill 4) first.");
        }
        f[9] |= 4;
        f[15] |= 32;
        break;
    case 5:
        f[9] |= 1;
        break;
    case 10:
        f[19] |= 2;
        break;
    }
}

// ---- Catalogue (Structures/Catalogue.cs, Strings/CatalogueInfo.cs)

std::vector<int> CommonSave::cooking_variants(int item) const
{
    std::vector<int> out;
    const std::vector<uint16_t>& c = facts_->cooking();
    for (size_t i = 1; i < c.size(); i++) {
        if (c[i] == item) {
            out.push_back(int(i));
        }
    }
    return out;
}

int CommonSave::catalogue_end(CatalogueType t) const
{
    switch (t) {
    case CatalogueType::Pokedex:
        return kPokedexCount;
    case CatalogueType::Habitats:
        return kHabitatCount;
    case CatalogueType::Crafting:
        return kRecipeCount;
    case CatalogueType::Frames:
        return kFrameCount;
    case CatalogueType::Filters:
        return kFilterCount;
    case CatalogueType::Cooking: // by the item that is cooked
    case CatalogueType::Items:
        return layout_->obtained_count;
    }
    return 0;
}

bool CommonSave::catalogue_public(CatalogueType t, int i) const
{
    if (i <= 0) {
        return false;
    }
    switch (t) {
    case CatalogueType::Pokedex:
        return i < kPokedexCount && facts_->dex_row(i) != 0xFFFF && facts_->dex_named(i);
    case CatalogueType::Habitats:
        return i < kHabitatCount && facts_->habitat_named(i);
    case CatalogueType::Crafting: {
        if (i >= kRecipeCount) {
            return false;
        }
        uint16_t item = facts_->recipe_item(i);
        return item != 0 && facts_->item_named(item);
    }
    case CatalogueType::Cooking: {
        if (layout_->cooking == 0) {
            return false; // not known for this game version
        }
        const auto& c = facts_->cooking();
        return i <= 0xFFFF && std::find(c.begin(), c.end(), uint16_t(i)) != c.end() &&
               facts_->item_named(uint16_t(i));
    }
    case CatalogueType::Frames:
        return i < kFrameCount && layout_->photo_history && facts_->frame_named(i);
    case CatalogueType::Filters:
        return i < kFilterCount && layout_->photo_history && facts_->filter_named(i);
    case CatalogueType::Items:
        return i < layout_->obtained_count && facts_->item_listed(i);
    }
    return false;
}

int CommonSave::catalogue_state(CatalogueType t, int i) const
{
    need(layout_->pokedex, "The catalog");
    if (!catalogue_public(t, i)) {
        fail("Select a catalog entry.");
    }
    switch (t) {
    case CatalogueType::Pokedex: {
        uint8_t b = *at(layout_->pokedex + i, 1);
        return (b & 3) == 3 ? 2 : (b & 8) ? 1 : 0;
    }
    case CatalogueType::Habitats: {
        uint8_t b = *at(layout_->habitat + size_t(i) * kHabitatSize, 1);
        return (b & 2) ? 2 : (b & 1) ? 1 : 0;
    }
    case CatalogueType::Crafting:
        return (*at(layout_->recipe + size_t(i) * kRecipeSize + 4, 1) & 2) ? 2 : 0;
    case CatalogueType::Cooking:
        for (int v : cooking_variants(i)) {
            if (v < kCookingCount && (*at(layout_->cooking + v, 1) & 1)) {
                return 2;
            }
        }
        return 0;
    case CatalogueType::Frames:
    case CatalogueType::Filters:
        return style_unlocked(i, t == CatalogueType::Filters) ? 2 : 0;
    case CatalogueType::Items:
        return (*at(layout_->obtained + size_t(i), 1) & 1) ? 2 : 0;
    }
    return 0;
}

bool CommonSave::can_unlock(CatalogueType t, int i, bool partial) const
{
    return catalogue_state(t, i) < (partial ? 1 : 2) &&
           (!partial || t == CatalogueType::Pokedex || t == CatalogueType::Habitats);
}

void CommonSave::unlock(CatalogueType t, int i, bool partial)
{
    if (can_unlock(t, i, partial)) {
        unlock_ids(t, { i }, partial);
    }
}

bool CommonSave::unlock_all(CatalogueType t)
{
    need(layout_->pokedex, "The catalog");
    std::vector<int> ids;
    for (int i = 1; i < catalogue_end(t); i++) {
        if (catalogue_public(t, i) && can_unlock(t, i)) {
            ids.push_back(i);
        }
    }
    unlock_ids(t, ids, false);
    return !ids.empty();
}

void CommonSave::unlock_ids(CatalogueType t, const std::vector<int>& ids, bool partial)
{
    if (ids.empty()) {
        return;
    }
    int order = 0;
    if (t == CatalogueType::Crafting) {
        for (int i = 0; i < kRecipeCount; i++) {
            order = std::max<int>(order, rd16(at(layout_->recipe + size_t(i) * kRecipeSize + 2, 2)));
        }
        if (order + int(ids.size()) > 0xFFFF) {
            fail("There is no room for more recipes in the learned order.");
        }
    }
    for (int id : ids) {
        size_t off = 0, n = 1;
        switch (t) {
        case CatalogueType::Pokedex:
            off = layout_->pokedex + id;
            break;
        case CatalogueType::Habitats:
            off = layout_->habitat + size_t(id) * kHabitatSize;
            break;
        case CatalogueType::Crafting:
            off = layout_->recipe + size_t(id) * kRecipeSize;
            n = kRecipeSize;
            break;
        case CatalogueType::Cooking: {
            auto v = cooking_variants(id);
            if (v.empty() || v[0] >= kCookingCount) {
                fail("Select a catalog entry.");
            }
            off = layout_->cooking + v[0];
            break;
        }
        case CatalogueType::Frames:
        case CatalogueType::Filters:
            off = style_at(id, t == CatalogueType::Filters);
            break;
        case CatalogueType::Items:
            off = layout_->obtained + size_t(id);
            break;
        }
        uint8_t* p = at(off, n);
        if (t == CatalogueType::Crafting) {
            wr16(p + 2, uint16_t(++order));
            p[4] |= 2;
        } else {
            *p |= t == CatalogueType::Pokedex   ? (partial ? 8 : 3)
                  : t == CatalogueType::Habitats ? (partial ? 1 : 3)
                  : t == CatalogueType::Items    ? kObtained
                                                 : 1;
        }
    }
}

// ---- Photo history and styles (Structures/PhotoHistory.cs, PhotoStyleHistory.cs)

bool CommonSave::photo_completed(int i) const
{
    need(layout_->photo_history, "Photo Ops");
    if (i < 1 || i >= kPhotoHistorySize) {
        fail("Select a Photo Op.");
    }
    return (*at(layout_->photo_history + i, 1) & 1) != 0;
}

void CommonSave::set_photo_completed(int i, bool v)
{
    need(layout_->photo_history, "Photo Ops");
    if (i < 1 || i >= kPhotoHistorySize) {
        fail("Select a Photo Op.");
    }
    uint8_t& b = *at(layout_->photo_history + i, 1);
    b = v ? uint8_t(b | 1) : uint8_t(b & ~1);
}

bool CommonSave::style_unlocked(int i, bool filter) const
{
    need(layout_->photo_history, "Photo styles");
    if (i < 0 || i >= (filter ? kFilterCount : kFrameCount)) {
        fail("Select a frame or filter.");
    }
    return i == 0 || (*at(style_at(i, filter), 1) & 1) != 0;
}

// ---- Photo save (Save/ScreenshotSave.cs, Structures/PhotoEntry.cs)

namespace
{
constexpr size_t kMeta = size_t(PhotoSave::kSlots) * 4;
constexpr size_t kPoolSize = kMeta + size_t(PhotoSave::kSlots) * PhotoSave::kEntrySize;
constexpr size_t kPool = kPoolSize + 8;
constexpr size_t kPoolLength = size_t(PhotoSave::kSlots) * PhotoSave::kImageSize;
}

PhotoSave PhotoSave::open(const uint8_t* file, size_t size)
{
    uint32_t v = peek_version(FileKind::Screenshot, file, size);
    if (v != kVersion) {
        fail("This photo save version is not supported.");
    }
    PhotoSave p(Container::open(FileKind::Screenshot, file, size, kDataSize));
    const uint8_t* d = p.c_.data().data();
    if (rd64(d + kPoolSize) != kPoolLength || rd64(d + kPool + kPoolLength) > uint64_t(kImageSize) ||
        rd64(d + kPool + kPoolLength + 8) != uint64_t(kImageSize)) {
        fail("The photo allocation is not supported.");
    }
    for (int i = 0; i < kSlots; i++) {
        if (!p.entry_empty(i) && p.entry_slot(i) >= uint64_t(kSlots)) {
            fail("A photo reference is outside the image buffer.");
        }
    }
    return p;
}

static void photo_index(int i)
{
    if (i < 0 || i >= PhotoSave::kSlots) {
        fail("Select a photo.");
    }
}

bool PhotoSave::entry_empty(int i) const
{
    return entry_slot(i) == ~uint64_t(0);
}

uint64_t PhotoSave::entry_slot(int i) const
{
    photo_index(i);
    return rd64(c_.data().data() + kMeta + size_t(i) * kEntrySize);
}

uint32_t PhotoSave::entry_op(int i) const
{
    photo_index(i);
    return rd32(c_.data().data() + kMeta + size_t(i) * kEntrySize + 20);
}

uint8_t PhotoSave::entry_kind(int i) const
{
    photo_index(i);
    return c_.data()[kMeta + size_t(i) * kEntrySize + 25];
}

bool PhotoSave::entry_resettable(int i) const
{
    photo_index(i);
    const uint8_t* e = c_.data().data() + kMeta + size_t(i) * kEntrySize;
    return (e[25] == 1 || e[25] == 4) && rd32(e + 16) == 0 && e[24] == 0;
}

std::vector<uint8_t> PhotoSave::entry_bytes(int i) const
{
    photo_index(i);
    const uint8_t* e = c_.data().data() + kMeta + size_t(i) * kEntrySize;
    return std::vector<uint8_t>(e, e + kEntrySize);
}

void PhotoSave::set_entry(int i, const std::vector<uint8_t>& bytes)
{
    photo_index(i);
    if (bytes.size() != size_t(kEntrySize)) {
        fail("A photo entry has the wrong size.");
    }
    std::memcpy(c_.data().data() + kMeta + size_t(i) * kEntrySize, bytes.data(), kEntrySize);
}

std::vector<uint8_t> PhotoSave::image(int i) const
{
    if (entry_empty(i)) {
        return {};
    }
    uint64_t slot = entry_slot(i);
    if (slot >= uint64_t(kSlots)) {
        return {};
    }
    const uint8_t* d = c_.data().data();
    uint32_t word = rd32(d + slot * 4);
    uint32_t size = word & 0x0FFFFFFF;
    if ((word >> 28) != 0 || size < 4 || size > uint32_t(kImageSize)) {
        return {};
    }
    const uint8_t* img = d + kPool + slot * kImageSize;
    if (img[0] != 0xFF || img[1] != 0xD8 || img[size - 2] != 0xFF || img[size - 1] != 0xD9) {
        return {};
    }
    return std::vector<uint8_t>(img, img + size);
}

// ---- Photo ops (Save/PhotoOps.cs)

std::vector<int> PhotoOps::photos_of(int op) const
{
    std::vector<int> out;
    for (int i = 0; i < PhotoSave::kSlots; i++) {
        if (!photos_.entry_empty(i) && photos_.entry_op(i) == uint32_t(op)) {
            out.push_back(i);
        }
    }
    return out;
}

std::string PhotoOps::reset_error(int op) const
{
    if (op < 1 || op >= kPhotoHistorySize || !facts_.photo_op_named(op)) {
        return "Select a Photo Op.";
    }
    for (int i : photos_of(op)) {
        if (!photos_.entry_resettable(i)) {
            return "This Photo Op has unsupported photo data.";
        }
    }
    return "";
}

bool PhotoOps::can_reset(int op) const
{
    return reset_error(op).empty() && (common_.photo_completed(op) || !photos_of(op).empty());
}

void PhotoOps::reset(int op)
{
    std::string err = reset_error(op);
    if (!err.empty()) {
        fail(err);
    }
    std::vector<int> entries = photos_of(op);
    bool completed = common_.photo_completed(op);
    if (!completed && entries.empty()) {
        return;
    }
    // Every record is gathered before either save file changes.
    Edit e{ op, completed, {} };
    for (int i : entries) {
        e.entries.emplace_back(i, photos_.entry_bytes(i));
    }
    apply(e, false);
    undo_.push_back(std::move(e));
    redo_.clear();
}

void PhotoOps::apply(const Edit& e, bool restore)
{
    std::vector<uint8_t> empty(PhotoSave::kEntrySize, 0);
    std::fill(empty.begin(), empty.begin() + 8, uint8_t(0xFF));
    for (const auto& entry : e.entries) {
        photos_.set_entry(entry.first, restore ? entry.second : empty);
    }
    common_.set_photo_completed(e.op, restore && e.completed);
}

void PhotoOps::undo()
{
    if (undo_.empty()) {
        return;
    }
    apply(undo_.back(), true);
    redo_.push_back(std::move(undo_.back()));
    undo_.pop_back();
}

void PhotoOps::redo()
{
    if (redo_.empty()) {
        return;
    }
    apply(redo_.back(), false);
    undo_.push_back(std::move(redo_.back()));
    redo_.pop_back();
}
}
