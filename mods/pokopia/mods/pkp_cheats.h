// SPDX-License-Identifier: GPL-3.0-or-later
// Simple Cheats (pkp_cheats.cpp), by Doker (MIT): add Life Coins, refill ability PP, refill bag stacks, and choose the Water Gun's
// area. Single-player only. The master switch is settings Key::Cheats (mods.ini "cheats", off by default: the player opts in); every
// function below does nothing and returns false while it is off, while a Link Play session is open (layout::kIsOnline) and while no
// world is loaded (the game manager's permission mask is 0, as at the title).
//
// The functions are for the in-game Settings tab (a row each). Call them on the game thread (a hook or Feature::game_frame, with that
// hook's Ctx): they read and write the game's save data, and call game code through guest::call.
#pragma once
#include "core/pkp_feature.h"

namespace nxrt::games::pkp {

extern const Feature kCheatsFeature;

namespace cheats {

// A world is loaded and no Link Play session is open.
bool offline_now();
// A cheat is on: the Cheats or the Item editor switch, a weather held, or a cheat of the Testing tab with a switch. A new cheat's switch is added here.
bool any_on();
// Whether an action below ran since the last call.
bool take_used();

// Adds `amount` Life Coins (capped at the game's own limit, layout::kMoneyMax = 999,999). True when coins were added.
bool add_coins(::Ctx* c, uint32_t amount);

// Refills the ability PP to the player's maximum, with the game's own refill. True when the PP changed.
bool refill_pp(::Ctx* c);

// Raises every item stack in the bag (the offline bag, 120 slots) that is below `count` up to it (count clamped to 1..99; empty slots
// stay empty). True when at least one stack was raised. Refuses (false) when the bag does not look loaded.
bool refill_bag(::Ctx* c, int count);

// The Testing tab's cheats (in a Testing tab until reports show them bug free). They follow settings Key::Testing
// (mods.ini "testing"), not Key::Cheats; `on` true reads it as on (the Settings screen shows it switched on, before the screen commits).
// Otherwise they refuse like the others: at the title and in Link Play.

// Learns every recipe (ids 1..layout::kRecipeMax) not yet known, giving each the next learn order after the highest one. True when any
// recipe changed.
bool unlock_recipes(::Ctx* c, bool on = false);

// Complete item list (PKP1.3-pre2): marks every real item (an item record and a name in the game's language, the
// rule of item_edit::list_addable) as obtained in the item history (m_itemHistory), as the game's own marker does it on your island.
// Nothing goes into the bag; no item-acquire recipes are learned. Also refuses on Cloud Island (its list reads another table). True
// when any item changed.
bool complete_items(::Ctx* c, bool on = false);
// Learns every move the player does not know yet, through the game's own learner (layout::kSkillLearn, no learn message), and sets the
// Surf / Glide permission flags for those two, then Jump, Strength, Liquid absorption, Dive, Waterfall and the food boosts (each once its
// move is learned). Only moves that are both in the save editor's move list (1..6, 10..13) and real in the
// game's move table (layout::kSkillDataMessage); other ids stay alone. True when any move or flag changed.
bool learn_moves(::Ctx* c, bool on = false);
// PKP1.3.2 (issue #4), game 3.0.0 only, not run on a console yet:
// Unlock all emotes: every emote an item of the game gives, through the game's own learner (no notice per emote). True when any was learned.
bool unlock_emotes(::Ctx* c, bool on = false);
// Unlock photo frames and filters: every frame (1..63) and filter (1..15) of the photo mode. True when any changed.
bool unlock_photo_styles(::Ctx* c, bool on = false);
// Completes one list of the catalogue: every real Pokedex entry seen and registered, every real habitat found and registered, or every
// real dish cooked (the game's own tables say which are real). Refuses on Cloud Island. True when any changed.
enum class Catalogue : uint8_t { Pokedex, Habitats, Cooking };
bool complete_catalogue(::Ctx* c, Catalogue list, bool on = false);
// Max friendship: every creature loaded nearby that the player has met gets the game's own setter asked for the
// highest friendship, which it clamps to that creature's maximum (its level-up steps run as usual). Records of creatures not loaded or
// not met are never touched; on Cloud Island it refuses. True when any creature changed.
bool max_friendship(::Ctx* c, bool on = false);

// Sets the weather: id 1..4 holds that weather (kSetWeather, lock 1); 0 gives it back to the game (only after one was set; in Link
// Play too, and by itself when a session opens). True when the
// game was called. weather_choice() is the last id set (0 = the game's own).
bool set_weather(::Ctx* c, int id, bool on = false);
int weather_choice();

// The Water Gun's area in cells: 0 the game's own, else 25, 50, 75 or 100 (other values are rounded down to one of those). Takes
// effect on the next shot; only while Key::Cheats is on and the game is offline. Any thread. Starts as 0.
void set_water_area(int cells);
int water_area();

}  // namespace cheats

}  // namespace nxrt::games::pkp
