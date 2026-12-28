// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// What the Saves page, the Extras page and the save editor ask before they touch a save.

#include "save_steps.hpp"

#include "screens.hpp"
#include "update.hpp"
#include "../save_editor/save_fields.hpp"

#include <memory>
#include <utility>

using namespace o2n;

saves::Place o2n::ui::savesOf(const Game& game)
{
    saves::Place place;
    place.root  = o2n_ui_root();
    place.title = game.info ? game.info->title_id : 0;
    place.log   = [](const std::string& line) { logLine("saves", line); };
    return place;
}

void o2n::ui::withGameClosed(const saves::Place& place, const std::function<void()>& next)
{
    refreshApp();
    if (!saves::gameRuns(place))
        return next();
    askToEndGame("The game is still open. Its save can only be used while it is closed.",
                 [place, next] {
                     if (!saves::gameRuns(place))
                         return next();
                     alert("The Game Is Still Open", "Close it on the HOME Menu, then try again.");
                 });
}

void o2n::ui::withPlayer(const saves::Place& place, const std::string& question, const std::string& likely,
                         const PlayerChosen& next)
{
    const std::vector<O2nUiPlayer> players = saves::players(place);
    if (players.empty())
        return alert("No Save Yet",
                     "There is no save of this game on this Switch. Start the game once, close "
                     "it, and then come back.");
    std::vector<std::string> names;
    int first = -1, matches = 0; // none is ticked when it is not known whose it is
    for (const O2nUiPlayer& player : players)
    {
        names.push_back(player.name[0] ? player.name : "Player " + std::to_string(names.size() + 1));
        if (likely.empty() || saves::nameInFiles(player) != likely)
            continue;
        first = matches++ ? -1 : static_cast<int>(names.size()) - 1;
    }
    if (players.size() == 1)
        return next(players[0], names[0]);
    // Its answer comes once the list is closed, so that another question can follow.
    auto chosen = std::make_shared<int>(-1);
    auto* list  = new brls::Dropdown(
        question, names, [chosen](int number) { *chosen = number; }, first,
        [chosen, players, names, next](int) {
            if (*chosen >= 0 && *chosen < static_cast<int>(players.size()))
                next(players[*chosen], names[*chosen]);
        });
    brls::Application::pushActivity(new brls::Activity(list));
}

std::string o2n::ui::tooNewFor(const std::string& backup)
{
    const save::Layout* const here =
        save::layout_of_game(swupd::installedGame({o2n_ui_root(), "", 0}).module);
    if (!here || saves::versionOf(backup) <= here->version)
        return "";
    return "This backup is from a newer version of the game than " + std::string(here->label) +
           " on this Switch. The game may not load it.";
}

void o2n::ui::editMySave(const Game& game, std::function<void()> closed)
{
    const saves::Place place = savesOf(game);
    withGameClosed(place, [game, place, closed = std::move(closed)] {
        withPlayer(place, "Whose save do you want to edit?", "",
                   [game, closed](const O2nUiPlayer& player, const std::string&) {
                       openSaveEditor(game, {}, player, closed);
                   });
    });
}
