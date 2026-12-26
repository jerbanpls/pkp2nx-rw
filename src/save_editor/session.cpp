// PokoHexNX editing session (see session.hpp).
#include "session.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <map>
#include <set>

#include "jksv_zip.hpp"

namespace o2n::save
{
namespace
{
constexpr size_t kMaxCommonBytes = 16u << 20;
constexpr const char* kCommonEntry = "G00/CMNDAT.BIN";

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

EditSession::EditSession(std::string source, const NameTables& names)
    : source_(std::move(source)), names_(names), facts_(names)
{
}

std::unique_ptr<EditSession> EditSession::open(const std::string& backup, const NameTables& names)
{
    std::unique_ptr<EditSession> s(new EditSession(backup, names));
    s->load();
    return s;
}

void EditSession::load()
{
    ZipArchive z(source_);
    const ZipEntry* e = z.find(kCommonEntry);
    if (!e) {
        throw SaveError("This backup has no common save (G00/CMNDAT.BIN).");
    }
    if (e->size > kMaxCommonBytes) {
        throw SaveError("The common save in this backup is too large.");
    }
    std::vector<uint8_t> file = z.read(*e, kMaxCommonBytes);
    common_.reset(new CommonSave(CommonSave::open(file.data(), file.size(), facts_)));
    entry_ = e->name;
    checks_ = check_layout(*common_, facts_);
    base_ = common_->data();
}

std::vector<EditSession::Group> EditSession::groups() const
{
    const Layout& l = common_->layout();
    std::vector<Group> g = {
        { "Player Name", l.name != 0 },
        { "Life Coins", common_->has_coins() },
        { "Bag", l.inventory != 0 },
        { "Villagers", common_->has_villagers() },
        { "Abilities", common_->has_abilities() },
        { "Function flags", common_->has_flags() },
        { "Catalog", common_->has_catalogue() },
        { "Cooking", common_->has_catalogue() && l.cooking != 0 },
        { "Photo ops", common_->has_photo_history() },
        { "Items", l.obtained != 0 },
    };
    // A check that failed on this save turns its group off; abilities need the flags, too.
    for (Group& x : g) {
        for (const LayoutCheck& c : checks_) {
            if (!c.ok && c.group == x.name) {
                x.available = false;
            }
        }
    }
    for (Group& x : g) {
        // The bag's check is also the one of the list of items.
        const std::string name = x.name;
        if ((name == "Abilities" && !g[5].available) || (name == "Items" && !g[2].available)) {
            x.available = false;
        }
    }
    return g;
}

bool EditSession::available(const char* group) const
{
    for (const Group& g : groups()) {
        if (std::string(g.name) == group) {
            return g.available;
        }
    }
    return false;
}

void EditSession::need_group(const char* group) const
{
    if (!available(group)) {
        throw SaveError(std::string(group) + " cannot be edited in this save.");
    }
}

const char* EditSession::catalogue_name(CatalogueType t)
{
    switch (t) {
    case CatalogueType::Pokedex:
        return "Pokedex";
    case CatalogueType::Habitats:
        return "Habitats";
    case CatalogueType::Crafting:
        return "Recipes";
    case CatalogueType::Cooking:
        return "Cooking";
    case CatalogueType::Frames:
        return "Photo Frames";
    case CatalogueType::Filters:
        return "Photo Filters";
    case CatalogueType::Items:
        return "Items Obtained";
    }
    return "";
}

const char* EditSession::catalogue_group(CatalogueType t)
{
    switch (t) {
    case CatalogueType::Cooking:
        return "Cooking";
    case CatalogueType::Frames:
    case CatalogueType::Filters:
        return "Photo ops";
    case CatalogueType::Items:
        return "Items";
    default:
        return "Catalog";
    }
}

CatalogueCount EditSession::catalogue(CatalogueType t) const
{
    CatalogueCount n;
    if (!common_->has_catalogue() || !names_.loaded()) {
        return n;
    }
    for (int i = 1; i < common_->catalogue_end(t); i++) {
        if (!common_->catalogue_public(t, i)) {
            continue;
        }
        n.total++;
        int s = common_->catalogue_state(t, i);
        n.partial += s == 1;
        n.full += s == 2;
    }
    return n;
}

std::string EditSession::catalogue_text(CatalogueType t) const
{
    CatalogueCount n = catalogue(t);
    std::string all = " of " + std::to_string(n.total);
    switch (t) {
    case CatalogueType::Pokedex:
        return std::to_string(n.full) + " registered, " + std::to_string(n.partial) + " seen" + all;
    case CatalogueType::Habitats:
        return std::to_string(n.full) + " complete, " + std::to_string(n.partial) + " found" + all;
    case CatalogueType::Crafting:
        return std::to_string(n.full) + " learned" + all;
    case CatalogueType::Cooking:
        return std::to_string(n.full) + " cooked" + all;
    case CatalogueType::Frames:
    case CatalogueType::Filters:
        return std::to_string(n.full) + " unlocked" + all;
    case CatalogueType::Items:
        return std::to_string(n.full) + " obtained" + all;
    }
    return "";
}

void EditSession::unlock_all(CatalogueType t)
{
    need_group(catalogue_group(t));
    if (!names_.loaded()) {
        throw SaveError("The catalog needs the names from your game files.");
    }
    change([this, t] {
        watch(std::string("catalogue ") + catalogue_name(t), catalogue_name(t),
              [this, t] { return catalogue_text(t); });
        common_->unlock_all(t);
    });
}

std::vector<int> EditSession::catalogue_entries(CatalogueType t) const
{
    std::vector<int> out;
    if (!common_->has_catalogue() || !names_.loaded()) {
        return out;
    }
    for (int i = 1; i < common_->catalogue_end(t); i++) {
        if (common_->catalogue_public(t, i)) {
            out.push_back(i);
        }
    }
    return out;
}

std::string EditSession::entry_name(CatalogueType t, int id) const
{
    switch (t) {
    case CatalogueType::Pokedex:
        return names_.dex(id);
    case CatalogueType::Habitats:
        return names_.habitat(id);
    case CatalogueType::Crafting:
        return names_.item(facts_.recipe_item(id));
    case CatalogueType::Cooking:
    case CatalogueType::Items:
        return names_.item(id);
    case CatalogueType::Frames:
        return names_.frame(id);
    case CatalogueType::Filters:
        return names_.filter(id);
    }
    return "";
}

std::string EditSession::entry_state(CatalogueType t, int id) const
{
    int s = common_->catalogue_state(t, id);
    switch (t) {
    case CatalogueType::Pokedex:
        return s == 2 ? "registered" : s == 1 ? "seen" : "not yet";
    case CatalogueType::Habitats:
        return s == 2 ? "complete" : s == 1 ? "found" : "not yet";
    case CatalogueType::Crafting:
        return s == 2 ? "learned" : "not yet";
    case CatalogueType::Cooking:
        return s == 2 ? "cooked" : "not yet";
    case CatalogueType::Frames:
    case CatalogueType::Filters:
        return s == 2 ? "unlocked" : "not yet";
    case CatalogueType::Items:
        return s == 2 ? "obtained" : "not yet";
    }
    return "";
}

bool EditSession::can_unlock_entry(CatalogueType t, int id, bool partial) const
{
    if (!available(catalogue_group(t)) || !names_.loaded() ||
        !common_->catalogue_public(t, id)) {
        return false;
    }
    return common_->can_unlock(t, id, partial);
}

void EditSession::unlock_entry(CatalogueType t, int id, bool partial)
{
    need_group(catalogue_group(t));
    if (!names_.loaded()) {
        throw SaveError("The catalog needs the names from your game files.");
    }
    if (!common_->catalogue_public(t, id)) {
        throw SaveError("Choose an entry from the list.");
    }
    if (!common_->can_unlock(t, id, partial)) {
        throw SaveError("That entry is already at this step.");
    }
    change([this, t, id, partial] {
        watch(std::string("catalogue ") + catalogue_name(t) + " " + std::to_string(id),
              std::string(catalogue_name(t)) + ", " + entry_name(t, id),
              [this, t, id] { return entry_state(t, id); });
        common_->unlock(t, id, partial);
    });
}

// ---- The steps

void EditSession::watch(const std::string& key, const std::string& label, std::function<std::string()> now)
{
    std::string is = now();
    watched_.emplace_back(key, is);
    for (const PendingChange& p : pending_) {
        if (p.key == key) {
            return;
        }
    }
    pending_.push_back({ key, "", label, is, std::move(now) });
}

void EditSession::run(Step& step)
{
    watched_.clear();
    step.act();
    step.keys.clear();
    for (const auto& [key, before] : watched_) {
        for (const PendingChange& p : pending_) {
            if (p.key == key && p.now() != before) {
                if (step.keys.empty()) {
                    step.label = p.label;
                }
                step.keys.push_back(key);
            }
        }
    }
}

void EditSession::refresh_lines()
{
    std::vector<PendingChange> left;
    for (PendingChange& p : pending_) {
        std::string is = p.now();
        if (is != p.first) {
            p.what = p.label + ": " + p.first + " -> " + is;
            left.push_back(std::move(p));
        }
    }
    pending_ = std::move(left);
}

void EditSession::change(std::function<void()> act)
{
    Step step{ std::move(act), {}, "" };
    try {
        run(step);
    } catch (...) {
        do_again(); // it may have done a part
        throw;
    }
    refresh_lines();
    if (!step.keys.empty()) {
        steps_.push_back(std::move(step));
    }
}

void EditSession::do_again()
{
    for (bool all = false; !all;) {
        common_->data() = base_;
        pending_.clear();
        all = true;
        for (size_t i = 0; i < steps_.size(); i++) {
            try {
                run(steps_[i]);
            } catch (const SaveError&) {
                // It needed one that was taken back.
                steps_.erase(steps_.begin() + long(i));
                all = false;
                break;
            }
        }
    }
    // One that changes nothing any more is none to take back.
    steps_.erase(std::remove_if(steps_.begin(), steps_.end(), [](const Step& s) { return s.keys.empty(); }),
                 steps_.end());
    refresh_lines();
}

std::string EditSession::undo()
{
    if (steps_.empty()) {
        throw SaveError("Nothing to take back.");
    }
    std::string label = steps_.back().label;
    steps_.pop_back();
    do_again();
    return label;
}

std::vector<std::string> EditSession::drop(const std::string& key)
{
    const std::vector<PendingChange> before = pending_;
    steps_.erase(std::remove_if(steps_.begin(), steps_.end(),
                                [&key](const Step& s) {
                                    return std::find(s.keys.begin(), s.keys.end(), key) != s.keys.end();
                                }),
                 steps_.end());
    do_again();
    std::vector<std::string> with;
    for (const PendingChange& p : before) {
        const bool same = std::any_of(pending_.begin(), pending_.end(), [&p](const PendingChange& now) {
            return now.key == p.key && now.what == p.what;
        });
        if (!same && p.key != key) {
            with.push_back(p.what);
        }
    }
    return with;
}

std::vector<std::string> EditSession::goes_with(const std::string& key)
{
    const std::vector<Step> all = steps_;
    std::vector<std::string> with = drop(key);
    steps_ = all;
    do_again();
    return with;
}

void EditSession::discard()
{
    steps_.clear();
    do_again();
}

// ---- The fields

std::string EditSession::color_name(int color)
{
    static const char* const names[] = { "Default", "White", "Red",  "Blue", "Yellow", "Green", "Aquamarine",
                                         "Orange",  "Purple", "Brown", "Cyan", "Rose",  "Lime",  "Beige",
                                         "Plum",    "Navy",  "Black", "Gray", "Pink" };
    static_assert(sizeof names / sizeof *names == size_t(kPaintColors) + 1);
    return color >= 0 && color <= kPaintColors ? names[color] : "Color " + std::to_string(color);
}

std::string EditSession::pattern_name(int pattern)
{
    return pattern ? "Pattern " + std::to_string(pattern) : "None";
}

std::string EditSession::slot_text(int slot) const
{
    const ItemSlot s = common_->item(slot);
    if (s.empty() || s.count() == 0) {
        return "empty";
    }
    std::string out = names_.item(s.id()) + " x" + std::to_string(s.count());
    const ItemPaint p = s.paint();
    const int parts = s.paint_count();
    if (parts == 0 || p == ItemPaint()) {
        return out;
    }
    out += " (" + (p.pattern ? pattern_name(p.pattern) : color_name(p.color1));
    out += parts > 1 ? " / " + color_name(p.color2) : "";
    out += parts > 2 ? " / " + color_name(p.color3) : "";
    return out + ")";
}

void EditSession::set_paint(int slot, const ItemPaint& paint)
{
    need_group("Bag");
    change([this, slot, paint] {
        watch_slot(slot);
        common_->item(slot).set_paint(paint);
    });
}

void EditSession::set_life_coins(int32_t coins)
{
    need_group("Life Coins");
    change([this, coins] {
        watch("coins", "Life Coins", [this] { return std::to_string(common_->life_coins()); });
        common_->set_life_coins(coins);
    });
}

void EditSession::set_player_name(const std::string& name)
{
    need_group("Player Name");
    change([this, name] {
        watch("name", "Player Name", [this] { return common_->player_name(); });
        common_->set_player_name(name);
    });
}

void EditSession::need_item(int slot, long id)
{
    const int listed = common_->layout().obtained_count; // 0: not known for this save version
    const long end = listed ? listed : long(kItemIdMask) + 1;
    const bool known = names_.tables().items.empty() ? id > 0 && id < end
                                                     : id > 0 && id <= long(kItemIdMask) &&
                                                           facts_.item_named(uint16_t(id));
    if (!known && id != common_->item(slot).id()) {
        throw SaveError("The game has no item " + std::to_string(id) + ".");
    }
}

void EditSession::set_item(int slot, uint16_t id, int count)
{
    need_group("Bag");
    change([this, slot, id, count] {
        if (id != 0) {
            need_item(slot, id);
        }
        if (common_->item(slot).empty()) {
            need_open_slot(slot);
        }
        watch_slot(slot);
        common_->item(slot).set(id, count);
    });
}

void EditSession::swap_slots(int from, int to)
{
    need_group("Bag");
    change([this, from, to] {
        need_open_slot(to);
        watch_slot(from);
        watch_slot(to);
        ItemSlot other = common_->item(to);
        common_->item(from).swap_with(other);
    });
}

// The game shows no item in a slot that the player doesn't have yet.
void EditSession::need_open_slot(int slot) const
{
    if (!common_->slot_open(slot)) {
        throw SaveError("The bag isn't large enough for slot " + std::to_string(slot + 1) + " yet. See Upgrades.");
    }
}

void EditSession::watch_slot(int slot)
{
    watch("bag " + std::to_string(slot), "Bag Slot " + std::to_string(slot + 1),
          [this, slot] { return slot_text(slot); });
}

void EditSession::learn_skill(int skill)
{
    need_group("Abilities");
    change([this, skill] {
        watch("skill " + std::to_string(skill), "Move " + names_.skill(skill),
              [this, skill] { return common_->skill_learned(skill) ? "learned" : "not learned"; });
        watch_wheels();
        common_->learn_skill(skill);
    });
}

std::string EditSession::skills_text() const
{
    int pub = 0, got = 0;
    for (int i = 1; i < kSkillCount; i++) {
        pub += CommonSave::skill_public(i);
        got += common_->skill_learned(i);
    }
    return std::to_string(got) + " of " + std::to_string(pub) + " learned";
}

void EditSession::learn_all_skills()
{
    need_group("Abilities");
    change([this] {
        watch("skills", "Moves", [this] { return skills_text(); });
        watch_wheels();
        for (int i = 1; i < kSkillCount; i++) {
            if (CommonSave::skill_public(i)) {
                common_->learn_skill(i);
            }
        }
    });
}

std::string EditSession::wheel_name(bool reactions, int id) const
{
    if (id == 0) {
        return "empty";
    }
    return reactions ? names_.reaction(id) : names_.skill(id);
}

std::string EditSession::wheel_text(bool reactions) const
{
    std::string out;
    int n = reactions ? kReactionWheelSlots : kSkillWheelSlots, empty = 0;
    for (int i = 0; i < n; i++) {
        int id = reactions ? common_->reaction_slot(i) : common_->skill_slot(i);
        if (id != 0) {
            // An empty place before it counts: where something is matters, too.
            for (; empty > 0; empty--) {
                out += "-, ";
            }
            out += wheel_name(reactions, id) + ", ";
        } else {
            empty++;
        }
    }
    return out.empty() ? "empty" : out.substr(0, out.size() - 2);
}

void EditSession::watch_wheels()
{
    watch("skill wheel", "Move Wheel", [this] { return wheel_text(false); });
    watch("reaction wheel", "Reaction Wheel", [this] { return wheel_text(true); });
}

uint8_t EditSession::skill_wheel(int slot) const
{
    return common_->skill_slot(slot);
}

uint8_t EditSession::reaction_wheel(int slot) const
{
    return common_->reaction_slot(slot);
}

void EditSession::set_skill_wheel(int slot, int skill)
{
    need_group("Abilities");
    if (skill < 0 || skill > 255) {
        throw SaveError("Choose a move or leave the slot empty.");
    }
    change([this, slot, skill] {
        watch_wheels();
        common_->set_skill_slot(slot, uint8_t(skill));
    });
}

void EditSession::set_reaction_wheel(int slot, int reaction)
{
    need_group("Abilities");
    if (reaction < 0 || reaction > 255) {
        throw SaveError("Choose a reaction or leave the slot empty.");
    }
    change([this, slot, reaction] {
        watch_wheels();
        common_->set_reaction_slot(slot, uint8_t(reaction));
    });
}

bool EditSession::dive_unlocked() const
{
    return common_->dive_unlocked();
}

bool EditSession::liquid_absorption_unlocked() const
{
    return common_->liquid_absorption_unlocked();
}

bool EditSession::food_boost_unlocked(int skill) const
{
    return common_->food_boost_unlocked(skill);
}

bool EditSession::can_unlock_food_boost(int skill) const
{
    return common_->can_unlock_food_boost(skill);
}

static const char* on_off(bool b)
{
    return b ? "unlocked" : "locked";
}

void EditSession::unlock_dive()
{
    need_group("Abilities");
    change([this] {
        watch("dive", "Dive", [this] { return on_off(common_->dive_unlocked()); });
        common_->unlock_dive();
    });
}

void EditSession::unlock_liquid_absorption()
{
    need_group("Abilities");
    change([this] {
        watch("liquid absorption", "Liquid Absorption",
              [this] { return on_off(common_->liquid_absorption_unlocked()); });
        common_->unlock_liquid_absorption();
    });
}

void EditSession::unlock_food_boost(int skill)
{
    need_group("Abilities");
    change([this, skill] {
        watch("food boost " + std::to_string(skill), "Food Boost (" + names_.skill(skill) + ")",
              [this, skill] { return on_off(common_->food_boost_unlocked(skill)); });
        common_->unlock_food_boost(skill);
    });
}

// ---- Upgrades

namespace
{
int flag_of(Upgrade u)
{
    switch (u) {
    case Upgrade::Jump:
        return kFlagJump;
    case Upgrade::Strength:
        return kFlagStrength;
    case Upgrade::Waterfall:
        return kFlagWaterfall;
    case Upgrade::HandyBag:
        return kFlagHandyBag;
    case Upgrade::Painting:
        return kFlagPainting;
    case Upgrade::PaintAreas:
        return kFlagPaintAreas;
    case Upgrade::Patterns:
        return kFlagPatterns;
    }
    return 0;
}
}

const char* EditSession::upgrade_name(Upgrade u)
{
    switch (u) {
    case Upgrade::Jump:
        return "Jump";
    case Upgrade::Strength:
        return "Strength";
    case Upgrade::Waterfall:
        return "Waterfall";
    case Upgrade::HandyBag:
        return "Handy Bag";
    case Upgrade::Painting:
        return "Painting";
    case Upgrade::PaintAreas:
        return "Paint Several Parts";
    case Upgrade::Patterns:
        return "Paint Patterns";
    }
    return "";
}

bool EditSession::upgrade_unlocked(Upgrade u) const
{
    return common_->flag(flag_of(u));
}

std::string EditSession::upgrade_needs(Upgrade u) const
{
    constexpr int kSurf = 10;
    if (u == Upgrade::Waterfall && !common_->skill_learned(kSurf)) {
        return names_.skill(kSurf);
    }
    if ((u == Upgrade::PaintAreas || u == Upgrade::Patterns) && !upgrade_unlocked(Upgrade::Painting)) {
        return upgrade_name(Upgrade::Painting);
    }
    return "";
}

void EditSession::unlock_upgrade(Upgrade u)
{
    need_group("Function flags");
    change([this, u] {
        if (const std::string lacks = upgrade_needs(u); !lacks.empty()) {
            throw SaveError(std::string(upgrade_name(u)) + " needs " + lacks + " first.");
        }
        watch("flag " + std::to_string(flag_of(u)), upgrade_name(u),
              [this, u] { return on_off(upgrade_unlocked(u)); });
        common_->set_flag(flag_of(u), true);
    });
}

void EditSession::raise_step(int first_flag, int step)
{
    if (step < common_->upgrade_step(first_flag) || step > kUpgradeSteps) {
        throw SaveError("An upgrade can only go up.");
    }
    for (int i = 0; i < step; i++) {
        common_->set_flag(first_flag + i, true);
    }
}

void EditSession::set_bag_step(int step)
{
    need_group("Function flags");
    change([this, step] {
        watch("bag size", "Bag Size", [this] { return std::to_string(common_->bag_open()) + " slots"; });
        raise_step(kFlagBagSize, step);
    });
}

void EditSession::set_pp_step(int step)
{
    need_group("Function flags");
    change([this, step] {
        watch("max pp", "Max PP", [this] { return "upgrade " + std::to_string(common_->upgrade_step(kFlagMaxPp)); });
        raise_step(kFlagMaxPp, step);
    });
}

std::string EditSession::reactions_text() const
{
    int pub = 0, got = 0;
    for (int i = 1; i < common_->layout().reactions; i++) {
        if (common_->reaction_public(i)) {
            pub++;
            got += common_->reaction_learned(i);
        }
    }
    return std::to_string(got) + " of " + std::to_string(pub) + " learned";
}

void EditSession::learn_reaction(int reaction)
{
    need_group("Abilities");
    change([this, reaction] {
        watch("reaction " + std::to_string(reaction), "Reaction " + names_.reaction(reaction),
              [this, reaction] { return common_->reaction_learned(reaction) ? "learned" : "not learned"; });
        watch_wheels();
        common_->learn_reaction(reaction);
    });
}

void EditSession::learn_all_reactions()
{
    need_group("Abilities");
    change([this] {
        watch("reactions", "Reactions", [this] { return reactions_text(); });
        watch_wheels();
        for (int i = 1; i < common_->layout().reactions; i++) {
            if (common_->reaction_public(i)) {
                common_->learn_reaction(i);
            }
        }
    });
}

std::vector<int> EditSession::villagers() const
{
    std::vector<int> out;
    for (int i = 0; i < common_->layout().villager_count; i++) {
        if (!common_->villager_empty(i)) {
            out.push_back(i);
        }
    }
    return out;
}

void EditSession::need_villager(int villager) const
{
    need_group("Villagers");
    if (villager < 0 || villager >= common_->layout().villager_count || common_->villager_empty(villager)) {
        throw SaveError("Choose a villager.");
    }
}

std::string EditSession::friendships_text() const
{
    const std::vector<int> all = villagers();
    const auto most = std::count_if(all.begin(), all.end(),
                                    [this](int i) { return common_->friendship(i) >= kFriendshipMax; });
    return std::to_string(most) + " of " + std::to_string(all.size()) + " at " + std::to_string(kFriendshipMax);
}

void EditSession::max_friendships()
{
    need_group("Villagers");
    change([this] {
        watch("friendships", "Everyone's Friendship", [this] { return friendships_text(); });
        for (int i : villagers()) {
            if (common_->friendship(i) < kFriendshipMax) {
                common_->set_friendship(i, kFriendshipMax);
            }
        }
    });
}

void EditSession::set_friendship(int villager, int value)
{
    need_villager(villager);
    int before = common_->friendship(villager);
    int top = std::max(kFriendshipMax, before);
    if (value < 0 || value > top) {
        throw SaveError("Enter friendship points between 0 and " + std::to_string(top) + ".");
    }
    change([this, villager, value] {
        watch("friendship " + std::to_string(villager), names_.villager(villager) + ", friendship",
              [this, villager] { return std::to_string(common_->friendship(villager)); });
        common_->set_friendship(villager, uint16_t(value));
    });
}

std::string EditSession::name_talks_text() const
{
    const std::vector<int> all = villagers();
    const auto done = std::count_if(all.begin(), all.end(), [this](int i) { return common_->name_conversation_done(i); });
    return std::to_string(done) + " of " + std::to_string(all.size()) + " done";
}

void EditSession::finish_name_talk(int villager)
{
    need_villager(villager);
    change([this, villager] {
        watch("name talk " + std::to_string(villager), names_.villager(villager) + ", name talk",
              [this, villager] { return common_->name_conversation_done(villager) ? "done" : "not done"; });
        common_->set_name_conversation_done(villager, true);
    });
}

void EditSession::finish_name_talks()
{
    need_group("Villagers");
    change([this] {
        watch("name talks", "Name Talks", [this] { return name_talks_text(); });
        for (int i : villagers()) {
            common_->set_name_conversation_done(i, true);
        }
    });
}

std::string EditSession::save_copy()
{
    if (pending_.empty()) {
        throw SaveError("There are no changes to save.");
    }
    std::map<std::string, std::vector<uint8_t>> replace;
    replace[entry_] = common_->write();
    // With the time in it no later copy gets the name of one that was deleted: the PC app may
    // still have that one.
    char when[32] = "";
    const std::time_t now = std::time(nullptr);
    if (const std::tm* t = std::localtime(&now)) {
        std::strftime(when, sizeof when, "%Y-%m-%d_%H-%M-%S-", t);
    }
    std::string path = write_edited_copy(source_, replace, when);
    base_ = common_->data();
    steps_.clear();
    pending_.clear();
    return path;
}
}
