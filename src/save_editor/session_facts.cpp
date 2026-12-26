// What the name pack knows, and the open-time checks of a save's places (see session.hpp).
#include <algorithm>
#include <set>

#include "session.hpp"

namespace o2n::save
{
namespace
{
template <class T> bool in(const std::vector<T>& v, int i)
{
    return i >= 0 && size_t(i) < v.size();
}
bool named(const std::vector<std::string>& v, int i)
{
    return in(v, i) && !v[size_t(i)].empty();
}
}

uint8_t TableFacts::paint(uint16_t item) const
{
    const auto& p = n_.tables().item_paint;
    return item < p.size() ? p[item] : 0;
}
bool TableFacts::item_named(uint16_t item) const
{
    return named(n_.tables().items, item);
}
bool TableFacts::reaction_named(int i) const
{
    return named(n_.tables().reactions, i);
}
uint16_t TableFacts::dex_row(int i) const
{
    const auto& r = n_.tables().dex_rows;
    return in(r, i) ? r[size_t(i)] : 0xFFFF;
}
bool TableFacts::dex_named(int i) const
{
    return named(n_.tables().dex, i);
}
bool TableFacts::habitat_named(int i) const
{
    return named(n_.tables().habitats, i);
}
uint16_t TableFacts::recipe_item(int i) const
{
    const auto& r = n_.tables().recipes;
    return in(r, i) ? r[size_t(i)] : 0;
}
bool TableFacts::photo_op_named(int i) const
{
    return named(n_.tables().photo_ops, i);
}

bool TableFacts::frame_named(int i) const
{
    return named(n_.tables().frames, i);
}
bool TableFacts::filter_named(int i) const
{
    return named(n_.tables().filters, i);
}
bool TableFacts::item_listed(int i) const
{
    const GameTables& t = n_.tables();
    return named(t.items, i) && t.items[size_t(i)].find_first_not_of('?') != std::string::npos &&
           in(t.item_kinds, i) &&
           std::find(std::begin(kKindsListed), std::end(kKindsListed), t.item_kinds[size_t(i)]) != std::end(kKindsListed);
}

std::vector<LayoutCheck> check_layout(const CommonSave& save, const GameFacts& facts)
{
    std::vector<LayoutCheck> out;
    auto& c = const_cast<CommonSave&>(save); // read only
    const std::vector<uint8_t>& d = c.data();
    const Layout& l = save.layout();
    auto add = [&](const char* group, bool ok, const std::string& detail) {
        out.push_back({ group, ok, detail });
    };
    auto byte = [&](size_t off) { return off < d.size() ? d[off] : uint8_t(0); };

    if (l.name) {
        bool ok = true;
        try {
            ok = !save.player_name().empty();
        } catch (const SaveError&) {
            ok = false;
        }
        add("Player Name", ok, std::string("player name readable: ") + (ok ? "yes" : "no"));
    }
    std::vector<uint16_t> bag;
    if (l.inventory) {
        int zero = 0;
        for (int i = 0; i < kInventoryCount; i++) {
            size_t at = l.inventory + size_t(i) * kItemSize;
            uint32_t w = uint32_t(byte(at)) | uint32_t(byte(at + 1)) << 8 | uint32_t(byte(at + 2)) << 16 |
                         uint32_t(byte(at + 3)) << 24;
            uint16_t id = uint16_t(w & kItemIdMask);
            if (id) {
                bag.push_back(id);
                zero += byte(at + 4) == 0;
            }
        }
        add("Bag", zero == 0,
            "bag stacks: " + std::to_string(bag.size()) + ", stacks with count 0: " + std::to_string(zero));
        if (l.obtained) {
            int unmarked = 0;
            for (uint16_t id : bag) {
                unmarked += id < l.obtained_count && byte(l.obtained + id) == 0;
            }
            add("Bag", unmarked == 0, "bag items not marked obtained: " + std::to_string(unmarked));
        }
    }
    if (l.villager_count) {
        int count = 0, homeless = 0;
        for (int i = 0; i < l.villager_count; i++) {
            size_t at = size_t(i) * kVillagerSize;
            bool any = false;
            for (int k = 1; k < 17; k++) {
                any = any || byte(at + size_t(k));
            }
            if (!any) {
                continue;
            }
            count++;
            bool home = false;
            for (int k = 0; k < kVillagerHomeSize; k++) {
                home = home || byte(l.villager_home + size_t(i) * kVillagerHomeSize + size_t(k));
            }
            homeless += !home;
        }
        add("Villagers", homeless == 0,
            "villagers: " + std::to_string(count) + ", without a home record: " + std::to_string(homeless));
    }
    if (l.abilities && l.flags) {
        auto flag = [&](int i) { return (byte(l.flags + size_t(i >> 3)) >> (i & 7)) & 1; };
        auto skill = [&](int i) { return byte(l.abilities + size_t(i) * kSkillSize + 4) & 1; };
        int high = 0;
        for (int i = 250; i < 256; i++) {
            high += flag(i);
        }
        int perm = (skill(10) != flag(56)) + (skill(11) != flag(57));
        add("Function flags", high == 0 && perm == 0,
            "flags above 249: " + std::to_string(high) + ", Surf/Glide permission vs skill differences: " +
                std::to_string(perm));
        add("Abilities", perm == 0,
            "Surf/Glide permission vs skill differences: " + std::to_string(perm));
        size_t wheel = l.abilities + size_t(kSkillCount * kSkillSize);
        size_t rwheel = wheel + size_t(kSkillWheel + l.reactions);
        int bad = 0;
        for (int k = 0; k < kSkillWheel; k++) {
            int id = byte(wheel + size_t(k));
            bad += id != 0 && (id >= kSkillCount || !skill(id));
        }
        for (int k = 0; k < kReactionWheel; k++) {
            int id = byte(rwheel + size_t(k) * 2);
            bad += id != 0 && (id >= l.reactions || !(byte(wheel + kSkillWheel + size_t(id)) & 1));
        }
        add("Abilities", bad == 0, "wheel entries not learned: " + std::to_string(bad));
    }
    if (l.pokedex && facts.loaded()) {
        int bad = 0, set = 0;
        for (int i = 0; i < kPokedexCount; i++) {
            if (byte(l.pokedex + size_t(i))) {
                set++;
                bad += !(i > 0 && facts.dex_row(i) != 0xFFFF && facts.dex_named(i));
            }
        }
        add("Catalog", bad == 0,
            "dex entries set: " + std::to_string(set) + ", on unknown ids: " + std::to_string(bad));
        bad = set = 0;
        for (int i = 0; i < kHabitatCount; i++) {
            if (byte(l.habitat + size_t(i) * kHabitatSize)) {
                set++;
                bad += !(i > 0 && facts.habitat_named(i));
            }
        }
        add("Catalog", bad == 0,
            "habitats set: " + std::to_string(set) + ", on unknown ids: " + std::to_string(bad));
        bad = 0;
        std::set<int> orders;
        int learned = 0;
        for (int i = 0; i < kRecipeCount; i++) {
            size_t at = l.recipe + size_t(i) * kRecipeSize;
            bool any = false;
            for (int k = 0; k < kRecipeSize; k++) {
                any = any || byte(at + size_t(k));
            }
            if (any && (i == 0 || facts.recipe_item(i) == 0)) {
                bad++;
            }
            if (byte(at + 4) & 2) {
                learned++;
                orders.insert(int(byte(at + 2)) | int(byte(at + 3)) << 8);
            }
        }
        bool unique = int(orders.size()) == learned && (orders.empty() || *orders.begin() >= 1);
        add("Catalog", bad == 0 && unique,
            "recipes learned: " + std::to_string(learned) + ", on unknown ids: " + std::to_string(bad) +
                ", learned order unique: " + (unique ? "yes" : "no"));
    }
    if (l.cooking && facts.loaded()) {
        const std::vector<uint16_t>& cook = facts.cooking();
        int marked = 0, orphan = 0, obtained = 0;
        for (size_t v = 1; v < cook.size() && v < size_t(kCookingCount); v++) {
            bool got = l.obtained && cook[v] < l.obtained_count && byte(l.obtained + cook[v]) != 0;
            obtained += got;
            if (byte(l.cooking + v)) {
                marked++;
                orphan += l.obtained && !got;
            }
        }
        add("Cooking", orphan == 0,
            "cooking marks: " + std::to_string(marked) + ", dishes obtained: " + std::to_string(obtained) +
                ", marks on dishes never obtained: " + std::to_string(orphan));
    }
    return out;
}
}
