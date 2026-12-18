// PokoHexNX editing session (see session.hpp).
#include "session.hpp"

#include <dirent.h>
#include <sys/stat.h>

#include <algorithm>
#include <map>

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
    pending_.clear();
    first_.clear();
}

std::vector<EditSession::Group> EditSession::groups() const
{
    const Layout& l = common_->layout();
    return {
        { "Player name", l.name != 0 },
        { "Life Coins", common_->has_coins() },
        { "Bag", l.inventory != 0 },
        { "Villagers", common_->has_villagers() },
        { "Abilities", common_->has_abilities() },
        { "Function flags", common_->has_flags() },
        { "Catalogue", common_->has_catalogue() },
        { "Photo ops", common_->has_photo_history() },
    };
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
    std::string before = std::to_string(common_->life_coins());
    common_->set_life_coins(coins);
    note("coins", "Life Coins", before, std::to_string(coins));
}

void EditSession::set_player_name(const std::string& name)
{
    std::string before = common_->player_name();
    common_->set_player_name(name);
    note("name", "Player name", before, common_->player_name());
}

void EditSession::set_item(int slot, uint16_t id, int count)
{
    ItemSlot s = common_->item(slot);
    std::string before = item_text(s.id(), s.count());
    s.set(id, count);
    note("bag " + std::to_string(slot), "Bag slot " + std::to_string(slot + 1), before,
         item_text(s.id(), s.count()));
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
