// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The Saves page: back up now, and the backups there are, to restore, edit or delete. What it does is in saves.hpp.

#include "games.hpp"
#include "saves.hpp"
#include "screens.hpp"
#include "tiles.hpp"
#include "update.hpp"
#include "../save_editor/save_fields.hpp"

#include <ctime>
#include <memory>

using namespace o2n;
using namespace o2n::ui;

namespace
{

const char* madeBy(saves::Kind kind)
{
    switch (kind)
    {
        case saves::Kind::BeforeRestore: return "Before a restore";
        case saves::Kind::Edited:        return "Edited copy";
        case saves::Kind::Jksv:          return "From JKSV";
        case saves::Kind::Yours:         break;
    }
    return "Made by you";
}

std::string nameOf(const O2nUiPlayer& player, size_t number)
{
    return player.name[0] ? player.name : "Player " + std::to_string(number + 1);
}

saves::Place placeOf(const Game& game)
{
    saves::Place place;
    place.root  = o2n_ui_root();
    place.title = game.info ? game.info->title_id : 0;
    place.log   = [](const std::string& line) { logLine("saves", line); };
    return place;
}

class SavesPage : public brls::Box
{
  public:
    SavesPage(const Game& of, const Opener& open)
        : brls::Box(brls::Axis::COLUMN), game(of), again([open] { open(Place::Saves); }),
          place(placeOf(of)), backups(saves::list(place))
    {
        setPadding(26.0f, EDGE, 22.0f, EDGE);
        brls::Box* const all = row({makeBigTile(), makeList()});
        all->setAlignItems(brls::AlignItems::STRETCH);
        all->setGrow(1.0f);
        all->setHeight(0.0f);
        addView(all);
        lookForCutOff();
    }

  private:
    const Game game;
    const std::function<void()> again; // the page anew
    const saves::Place place;
    const std::vector<saves::Backup> backups;
    const std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    brls::Label* title                = nullptr; // of the big tile
    brls::Label* below                = nullptr;

    Tile* makeBigTile()
    {
        const auto words = [this] {
            // An edited copy has the date of the backup it was made from.
            for (const saves::Backup& b : backups)
                if (b.kind != saves::Kind::Edited)
                {
                    std::string when = saves::inWords(b.when, std::time(nullptr));
                    for (const char* day : {"Today", "Yesterday"})
                        if (!when.rfind(day, 0))
                            when[0] = static_cast<char>(when[0] + 32);
                    return "Last backup: " + when;
                }
            return std::string("No backups yet");
        };
        auto* tile = new Tile(color.sea, [this] { askToBackUp(); });
        tile->addView(new MarkPicture(100.0f, Mark::Save, color.sea.ink));
        tile->addView(gapFiller());
        tile->addView(title = headline("Back up now", 42.0f, color.sea.ink));
        tile->addView(spaced(8.0f, below = wrapped(words(), 21.0f, color.sea.soft)));
        return tile;
    }

    brls::View* makeList()
    {
        brls::Box* const rows = column();
        // Room for the frame around the selected one.
        rows->setPadding(6.0f, 6.0f, 6.0f, 6.0f);
        const bool several = saves::players(place).size() > 1;
        for (const saves::Backup& b : backups)
        {
            const std::string from = several && !b.player.empty() ? ", " + b.player : "";
            brls::Box* const words = column(
                {headline(saves::inWords(b.when, std::time(nullptr)), 24.0f, color.quiet.ink),
                 spaced(4.0f, text(madeBy(b.kind) + from, 19.0f, color.quiet.soft))});
            words->setGrow(1.0f);
            brls::Label* const does = headline("Options", 20.0f, color.quiet.ink);
            does->setSingleLine(true);
            does->setShrink(0.0f);

            auto* tile = new Tile(color.quiet, [this, b] { askWhatToDo(b); });
            tile->setAxis(brls::Axis::ROW);
            tile->setAlignItems(brls::AlignItems::CENTER);
            tile->setPadding(0.0f, 26.0f, 0.0f, 26.0f);
            tile->setWidth(brls::View::AUTO);
            tile->setHeight(112.0f);
            tile->setGrow(0.0f);
            tile->setShrink(0.0f);
            tile->addView(words);
            tile->addView(does);
            if (!rows->getChildren().empty())
                tile->setMarginTop(BETWEEN);
            rows->addView(tile);
        }
        if (backups.empty())
        {
            brls::Box* const none = card({text("No backups yet", 24.0f),
                                          spaced(6.0f, note("The backups you make here are listed "
                                                            "here, and so are JKSV's.", 19.0f))});
            rows->addView(none);
        }

        auto* frame = new brls::ScrollingFrame();
        frame->setContentView(rows);
        frame->setScrollingBehavior(brls::ScrollingBehavior::CENTERED);
        frame->setFocusable(false);
        frame->setScrollingIndicatorVisible(false); // it would lie on the rows
        frame->setGrow(1.35f);
        frame->setWidth(0.0f);
        // Level with the tile beside it, for all the room around the rows.
        frame->setMargins(-6.0f, -6.0f, -6.0f, BETWEEN - 6.0f);
        return frame;
    }

    // ---- Doing it ----

    // Works beside the screen, with all buttons off until it is over, then shows how it ended and
    // the page anew. The app can still be closed from the HOME Menu: saves.hpp is made for that.
    void work(const std::string& what, std::function<saves::Answer(const saves::Tell&)> task)
    {
        title->setText(what);
        below->setText("");
        brls::Application::blockInputs(true);
        stayAwake(true);
        const saves::Tell tell = [this](const std::string& now) {
            brls::sync([this, now] { below->setText(now); });
        };
        brls::async([this, task = std::move(task), tell] {
            saves::Answer answer = task(tell);
            brls::sync([again = again, answer] {
                stayAwake(false);
                brls::Application::unblockInputs();
                alert(answer.title, answer.text, again);
            });
        });
    }

    // Goes on when the game does not run; else offers to end it.
    void withGameClosed(const std::function<void()>& next)
    {
        refreshApp();
        if (!saves::gameRuns(place))
            return next();
        askToEndGame("The game is still open. Its save can only be used while it is closed.",
                     [this, next] {
                         if (!saves::gameRuns(place))
                             next();
                     });
    }

    // The account it is about: the only one with a save, or the chosen one.
    void withPlayer(const std::string& question, const std::string& likely,
                    const std::function<void(const O2nUiPlayer&, const std::string& name)>& next)
    {
        const std::vector<O2nUiPlayer> players = saves::players(place);
        if (players.empty())
            return alert("No save yet",
                         "There is no save of this game on this Switch. Start the game once, close "
                         "it, and then come back.");
        if (players.size() == 1)
            return next(players[0], nameOf(players[0], 0));
        std::vector<std::string> names;
        int first = -1, matches = 0; // none is ticked when it is not known whose it is
        for (const O2nUiPlayer& player : players)
        {
            names.push_back(nameOf(player, names.size()));
            if (likely.empty() || saves::nameInFiles(player) != likely)
                continue;
            first = matches++ ? -1 : static_cast<int>(names.size()) - 1;
        }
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

    void askToBackUp()
    {
        withGameClosed([this] {
            withPlayer("Whose save?", "", [this](const O2nUiPlayer& player, const std::string&) {
                work("Backing up", [place = place, player](const saves::Tell& tell) {
                    return saves::backUp(place, player, tell);
                });
            });
        });
    }

    std::string describe(const saves::Backup& b) const
    {
        return saves::inWords(b.when, std::time(nullptr)) + ", " + madeBy(b.kind);
    }

    void askWhatToDo(const saves::Backup& b)
    {
        // As above: the answer comes once the list is closed.
        auto chosen = std::make_shared<int>(-1);
        auto* list  = new brls::Dropdown(
            describe(b), {"Restore it", "Edit a copy of it", "Delete it"},
            [chosen](int number) { *chosen = number; }, -1, [this, chosen, b](int) {
                if (*chosen == 0)
                    askToRestore(b);
                else if (*chosen == 1)
                    openSaveEditor(game.dir, b.path, again);
                else if (*chosen == 2)
                    askToDelete(b);
            });
        brls::Application::pushActivity(new brls::Activity(list));
    }

    void askToDelete(const saves::Backup& b)
    {
        confirm("Delete this backup?\n\n" + describe(b) + "\n" + b.name +
                    "\n\nYou can't get it back. The save you play with stays as it is.",
                "Delete", [this, b] {
                    work("Deleting", [place = place, b](const saves::Tell&) {
                        return saves::erase(place, b.path);
                    });
                });
    }

    // Empty, or what to know before this backup goes to the game version on this console.
    std::string warningFor(const saves::Backup& b) const
    {
        const save::Layout* const here =
            save::layout_of_game(swupd::installedGame({o2n_ui_root(), "", 0}).module);
        if (!here || saves::versionOf(b.path) <= here->version)
            return "";
        return "\n\nThis backup is from a newer version of the game than " + std::string(here->label) +
               " on this Switch. The game may not load it.";
    }

    void askToRestore(const saves::Backup& b)
    {
        withGameClosed([this, b] {
            withPlayer("Restore for which player?", b.player,
                       [this, b](const O2nUiPlayer& player, const std::string& name) {
                           confirm("Restore this backup?\n\n" +
                                       describe(b) + "\n" + b.name + "\n\nIt replaces the save of " +
                                       name + ". The current save is backed up first." + warningFor(b),
                                   "Restore", [this, b, player] {
                                       work("Restoring", [place = place, b, player](const saves::Tell& tell) {
                                           return saves::restore(place, b.path, player, tell);
                                       });
                                   });
                       });
        });
    }

    void lookForCutOff()
    {
        brls::async([this, place = place, alive = std::weak_ptr<bool>(alive)] {
            const saves::CutOff cut = saves::lookForCutOff(place);
            brls::sync([this, alive, cut] {
                if (!alive.expired())
                    askAbout(cut);
            });
        });
    }

    void askAsThePcDid()
    {
        if (!saves::asked(place))
            return;
        decide("The PKP2NX app on your PC asked for a backup of your save. Make it now?", "No",
               [place = place] { saves::forgetAsked(place); }, "Back up", [this] {
                   saves::forgetAsked(place);
                   askToBackUp();
               });
    }

    void askAbout(const saves::CutOff& cut)
    {
        if (cut.is == saves::CutOff::Is::Over)
            return alert("", cut.text);
        if (cut.is != saves::CutOff::Is::Open)
            return askAsThePcDid();
        const auto finish = [this, cut] {
            work("Restoring", [place = place, cut](const saves::Tell& tell) {
                return saves::finish(place, cut, tell);
            });
        };
        const std::string question = cut.text + "\n\n" + cut.backup.substr(cut.backup.rfind('/') + 1);
        if (cut.repair)
            return decide(question, "Not now", [] {}, "Put it back", finish);
        decide(question, "Keep my save",
               [this, cut] {
                   work("One moment", [place = place, cut](const saves::Tell&) {
                       return saves::drop(place, cut);
                   });
               },
               "Finish", finish);
    }
};

} // namespace

bool o2n::ui::backupAsked(const Game& game) { return hasSaves(game) && saves::asked(placeOf(game)); }

brls::View* o2n::ui::makeSavesPage(const Game& game, const Opener& open)
{
    return new SavesPage(game, open);
}
