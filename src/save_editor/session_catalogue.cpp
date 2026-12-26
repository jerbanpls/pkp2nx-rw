// The catalogue's part of an editing session (see session.hpp).
#include "session.hpp"

namespace o2n::save
{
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
}
