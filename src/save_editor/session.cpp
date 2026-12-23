// PokoHexNX editing session (see session.hpp).
#include "session.hpp"

#include <dirent.h>
#include <sys/stat.h>

#include <algorithm>
#include <cstdio>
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

std::vector<BackupFile> list_backups(const std::string& dir)
{
    std::vector<BackupFile> out;
    DIR* d = opendir(dir.c_str());
    if (!d) {
        return out;
    }
    while (struct dirent* e = readdir(d)) {
        std::string name(e->d_name);
        if (name.size() <= 4 || name.compare(name.size() - 4, 4, ".zip") != 0) {
            continue;
        }
        BackupFile b;
        b.name = name;
        b.path = dir + "/" + name;
        struct stat st;
        if (stat(b.path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) {
            continue;
        }
        b.mtime = int64_t(st.st_mtime);
        b.size = uint64_t(st.st_size);
        b.ours = name.find("-pokohexnx-") != std::string::npos;
        out.push_back(std::move(b));
    }
    closedir(d);
    std::sort(out.begin(), out.end(), [](const BackupFile& a, const BackupFile& b) {
        return a.mtime != b.mtime ? a.mtime > b.mtime : a.name > b.name;
    });
    return out;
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
        add("Player name", ok, std::string("player name readable: ") + (ok ? "yes" : "no"));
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
        add("Catalogue", bad == 0,
            "dex entries set: " + std::to_string(set) + ", on unknown ids: " + std::to_string(bad));
        bad = set = 0;
        for (int i = 0; i < kHabitatCount; i++) {
            if (byte(l.habitat + size_t(i) * kHabitatSize)) {
                set++;
                bad += !(i > 0 && facts.habitat_named(i));
            }
        }
        add("Catalogue", bad == 0,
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
        add("Catalogue", bad == 0 && unique,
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
    pending_.clear();
    first_.clear();
    unlocks_.clear();
}

std::vector<EditSession::Group> EditSession::groups() const
{
    const Layout& l = common_->layout();
    std::vector<Group> g = {
        { "Player name", l.name != 0 },
        { "Life Coins", common_->has_coins() },
        { "Bag", l.inventory != 0 },
        { "Villagers", common_->has_villagers() },
        { "Abilities", common_->has_abilities() },
        { "Function flags", common_->has_flags() },
        { "Catalogue", common_->has_catalogue() },
        { "Cooking", common_->has_catalogue() && l.cooking != 0 },
        { "Photo ops", common_->has_photo_history() },
    };
    // A check that failed on this save turns its group off; abilities need the flags too.
    for (Group& x : g) {
        for (const LayoutCheck& c : checks_) {
            if (!c.ok && c.group == x.name) {
                x.available = false;
            }
        }
    }
    for (Group& x : g) {
        if (std::string(x.name) == "Abilities" && !g[5].available) {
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
    }
    return "";
}

CatalogueCount EditSession::catalogue(CatalogueType t) const
{
    CatalogueCount n;
    if (!common_->has_catalogue() || !names_.loaded()) {
        return n;
    }
    int top = t == CatalogueType::Pokedex    ? kPokedexCount
              : t == CatalogueType::Habitats ? kHabitatCount
              : t == CatalogueType::Crafting ? kRecipeCount
                                             : common_->layout().obtained_count;
    for (int i = 1; i < top; i++) {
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
    }
    return "";
}

void EditSession::unlock_all(CatalogueType t)
{
    need_group(t == CatalogueType::Cooking ? "Cooking" : "Catalogue");
    if (!names_.loaded()) {
        throw SaveError("The catalogue needs the names from your game files.");
    }
    std::string before = catalogue_text(t);
    common_->unlock_all(t);
    unlocks_.push_back({ t, 0 });
    note(std::string("catalogue ") + catalogue_name(t), catalogue_name(t), before, catalogue_text(t));
}

std::vector<int> EditSession::catalogue_entries(CatalogueType t) const
{
    std::vector<int> out;
    if (!common_->has_catalogue() || !names_.loaded()) {
        return out;
    }
    int top = t == CatalogueType::Pokedex    ? kPokedexCount
              : t == CatalogueType::Habitats ? kHabitatCount
              : t == CatalogueType::Crafting ? kRecipeCount
                                             : common_->layout().obtained_count;
    for (int i = 1; i < top; i++) {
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
        return names_.item(id);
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
    }
    return "";
}

bool EditSession::can_unlock_entry(CatalogueType t, int id, bool partial) const
{
    if (!available(t == CatalogueType::Cooking ? "Cooking" : "Catalogue") || !names_.loaded() ||
        !common_->catalogue_public(t, id)) {
        return false;
    }
    return common_->can_unlock(t, id, partial);
}

void EditSession::unlock_entry(CatalogueType t, int id, bool partial)
{
    need_group(t == CatalogueType::Cooking ? "Cooking" : "Catalogue");
    if (!names_.loaded()) {
        throw SaveError("The catalogue needs the names from your game files.");
    }
    if (!common_->catalogue_public(t, id)) {
        throw SaveError("Choose an entry from the list.");
    }
    if (!common_->can_unlock(t, id, partial)) {
        throw SaveError("That entry is already at this step.");
    }
    std::string before = entry_state(t, id);
    common_->unlock(t, id, partial);
    unlocks_.push_back({ t, id });
    note(std::string("catalogue ") + catalogue_name(t) + " " + std::to_string(id),
         std::string(catalogue_name(t)) + " " + entry_name(t, id), before, entry_state(t, id));
}

void EditSession::undo_unlock()
{
    if (unlocks_.empty() || !common_->can_undo()) {
        throw SaveError("Nothing to take back.");
    }
    UnlockStep u = unlocks_.back();
    std::string name = u.id ? "" : catalogue_name(u.type);
    std::string after = u.id ? entry_state(u.type, u.id) : catalogue_text(u.type);
    common_->undo();
    unlocks_.pop_back();
    std::string now = u.id ? entry_state(u.type, u.id) : catalogue_text(u.type);
    if (u.id) {
        note(std::string("catalogue ") + catalogue_name(u.type) + " " + std::to_string(u.id),
             std::string(catalogue_name(u.type)) + " " + entry_name(u.type, u.id), after, now);
    } else {
        note(std::string("catalogue ") + name, name, after, now);
    }
}

void EditSession::note(const std::string& key, const std::string& label, const std::string& before,
                       const std::string& after)
{
    for (size_t i = 0; i < pending_.size(); i++) {
        if (pending_[i].key == key) {
            if (after == first_[i]) {
                pending_.erase(pending_.begin() + long(i));
                first_.erase(first_.begin() + long(i));
            } else {
                pending_[i].what = label + ": " + first_[i] + " -> " + after;
            }
            return;
        }
    }
    if (after != before) {
        pending_.push_back({ key, label + ": " + before + " -> " + after });
        first_.push_back(before);
    }
}

std::string EditSession::item_text(uint16_t id, int count) const
{
    if (id == 0 || count == 0) {
        return "empty";
    }
    return names_.item(id) + " x" + std::to_string(count);
}

void EditSession::set_life_coins(int32_t coins)
{
    need_group("Life Coins");
    std::string before = std::to_string(common_->life_coins());
    common_->set_life_coins(coins);
    note("coins", "Life Coins", before, std::to_string(coins));
}

void EditSession::set_player_name(const std::string& name)
{
    need_group("Player name");
    std::string before = common_->player_name();
    common_->set_player_name(name);
    note("name", "Player name", before, common_->player_name());
}

void EditSession::set_item(int slot, uint16_t id, int count)
{
    need_group("Bag");
    ItemSlot s = common_->item(slot);
    std::string before = item_text(s.id(), s.count());
    s.set(id, count);
    note("bag " + std::to_string(slot), "Bag slot " + std::to_string(slot + 1), before,
         item_text(s.id(), s.count()));
}

void EditSession::learn_skill(int skill)
{
    need_group("Abilities");
    std::string before = common_->skill_learned(skill) ? "learned" : "not learned";
    std::string wb = wheel_text(false), rb = wheel_text(true);
    common_->learn_skill(skill);
    note("skill " + std::to_string(skill), "Move " + names_.skill(skill), before,
         common_->skill_learned(skill) ? "learned" : "not learned");
    note_wheels(wb, rb);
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
    int n = reactions ? kReactionWheelSlots : kSkillWheelSlots;
    for (int i = 0; i < n; i++) {
        int id = reactions ? common_->reaction_slot(i) : common_->skill_slot(i);
        if (id != 0) {
            out += (out.empty() ? "" : ", ") + wheel_name(reactions, id);
        }
    }
    return out.empty() ? "empty" : out;
}

void EditSession::note_wheels(const std::string& skills_before, const std::string& reactions_before)
{
    note("skill wheel", "Move wheel", skills_before, wheel_text(false));
    note("reaction wheel", "Reaction wheel", reactions_before, wheel_text(true));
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
    std::string wb = wheel_text(false), rb = wheel_text(true);
    common_->set_skill_slot(slot, uint8_t(skill));
    note_wheels(wb, rb);
}

void EditSession::set_reaction_wheel(int slot, int reaction)
{
    need_group("Abilities");
    if (reaction < 0 || reaction > 255) {
        throw SaveError("Choose a reaction or leave the slot empty.");
    }
    std::string wb = wheel_text(false), rb = wheel_text(true);
    common_->set_reaction_slot(slot, uint8_t(reaction));
    note_wheels(wb, rb);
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
    bool before = common_->dive_unlocked();
    common_->unlock_dive();
    note("dive", "Dive", on_off(before), on_off(common_->dive_unlocked()));
}

void EditSession::unlock_liquid_absorption()
{
    need_group("Abilities");
    bool before = common_->liquid_absorption_unlocked();
    common_->unlock_liquid_absorption();
    note("liquid absorption", "Liquid absorption", on_off(before), on_off(common_->liquid_absorption_unlocked()));
}

void EditSession::unlock_food_boost(int skill)
{
    need_group("Abilities");
    bool before = common_->has_food_boost(skill) && common_->food_boost_unlocked(skill);
    common_->unlock_food_boost(skill);
    note("food boost " + std::to_string(skill), "Food boost (" + names_.skill(skill) + ")", on_off(before),
         on_off(common_->food_boost_unlocked(skill)));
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

void EditSession::learn_all_reactions()
{
    need_group("Abilities");
    std::string before = reactions_text();
    std::string wb = wheel_text(false), rb = wheel_text(true);
    for (int i = 1; i < common_->layout().reactions; i++) {
        if (common_->reaction_public(i) && !common_->reaction_learned(i)) {
            common_->learn_reaction(i);
        }
    }
    note("reactions", "Reactions", before, reactions_text());
    note_wheels(wb, rb);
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

static std::string villager_label(int i)
{
    char b[24];
    std::snprintf(b, sizeof b, "Villager %04d", i);
    return b;
}

void EditSession::set_friendship(int villager, int value)
{
    need_group("Villagers");
    if (villager < 0 || villager >= common_->layout().villager_count || common_->villager_empty(villager)) {
        throw SaveError("Choose a villager.");
    }
    int before = common_->friendship(villager);
    int top = std::max(kFriendshipMax, before);
    if (value < 0 || value > top) {
        throw SaveError("Enter friendship points between 0 and " + std::to_string(top) + ".");
    }
    common_->set_friendship(villager, uint16_t(value));
    note("friendship " + std::to_string(villager), villager_label(villager) + " friendship",
         std::to_string(before), std::to_string(value));
}

void EditSession::finish_name_talks()
{
    need_group("Villagers");
    int done = 0, total = 0;
    for (int i : villagers()) {
        total++;
        done += common_->name_conversation_done(i);
    }
    std::string before = std::to_string(done) + " of " + std::to_string(total) + " done";
    for (int i : villagers()) {
        common_->set_name_conversation_done(i, true);
    }
    note("name talks", "Name talks", before, std::to_string(total) + " of " + std::to_string(total) + " done");
}

void EditSession::discard()
{
    load();
}

std::string EditSession::next_copy() const
{
    return next_copy_path(source_);
}

std::string EditSession::save_copy()
{
    if (pending_.empty()) {
        throw SaveError("There are no changes to save.");
    }
    std::map<std::string, std::vector<uint8_t>> replace;
    replace[entry_] = common_->write();
    std::string path = write_edited_copy(source_, replace);
    pending_.clear();
    first_.clear();
    return path;
}
}
