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
                unmarked += id < kObtainedCount && byte(l.obtained + id) == 0;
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
            bool got = l.obtained && cook[v] < kObtainedCount && byte(l.obtained + cook[v]) != 0;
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
                                             : int(kObtainedCount);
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
    note(std::string("catalogue ") + catalogue_name(t), catalogue_name(t), before, catalogue_text(t));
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
    common_->learn_skill(skill);
    note("skill " + std::to_string(skill), "Move " + names_.skill(skill), before,
         common_->skill_learned(skill) ? "learned" : "not learned");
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
    for (int i = 1; i < common_->layout().reactions; i++) {
        if (common_->reaction_public(i) && !common_->reaction_learned(i)) {
            common_->learn_reaction(i);
        }
    }
    note("reactions", "Reactions", before, reactions_text());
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
