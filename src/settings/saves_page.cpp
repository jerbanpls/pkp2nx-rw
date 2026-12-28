// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The Saves page: back up now, edit the save, and the backups there are, to restore, edit or delete.
// What it does is in saves.hpp.

#include "save_steps.hpp"
#include "screens.hpp"
#include "tiles.hpp"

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
    return "Full backup"; // by hand, or before the save editor
}

class SavesPage : public brls::Box
{
  public:
    SavesPage(const Game& of, const Opener& open)
        : brls::Box(brls::Axis::COLUMN), game(of), again([open] { open(Place::Saves); }),
          place(savesOf(of)), backups(saves::list(place))
    {
        setPadding(26.0f, EDGE, 22.0f, EDGE);
        brls::Box* const all = row({makeLeft(), makeList()});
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
    bool several                      = false;   // more than one player has a save here
    bool working                      = false;   // until this page is made anew
    brls::Label* title                = nullptr; // of the big tile
    brls::Label* below                = nullptr;

    brls::Box* makeLeft()
    {
        Tile* const backUp = makeBigTile();
        backUp->setWidth(brls::View::AUTO);
        backUp->setHeight(0.0f);
        backUp->setGrow(2.0f);
        Tile* const edit = smallTile(Mark::Person, "PokoHexNX (Beta)", "Save editor - Auto-backup enabled", color.main,
                                     [this] { editMySave(game, again); });
        edit->setWidth(brls::View::AUTO);
        edit->setHeight(0.0f);
        edit->setGrow(1.3f);
        brls::Box* const left = column({backUp, spaced(BETWEEN, edit)});
        left->setWidth(0.0f);
        left->setGrow(1.0f);
        return left;
    }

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
        tile->addView(title = headline("Back Up Now", 42.0f, color.sea.ink));
        tile->addView(spaced(8.0f, below = wrapped(words(), 21.0f, color.sea.soft)));
        return tile;
    }

    brls::View* makeList()
    {
        brls::Box* const rows = column();
        // Room for the frame around the selected one.
        rows->setPadding(6.0f, 6.0f, 6.0f, 6.0f);
        several = saves::players(place).size() > 1;
        for (const saves::Backup& b : backups)
        {
            brls::Box* const words = column(
                {headline(saves::inWords(b.when, std::time(nullptr)), 24.0f, color.quiet.ink),
                 spaced(4.0f, text(source(b), 19.0f, color.quiet.soft))});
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
            brls::Box* const none = card({text("No Backups Yet", 24.0f),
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
        working = true;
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

    void askToBackUp()
    {
        withGameClosed(place, [this] {
            withPlayer(place, "Whose save?", "", [this](const O2nUiPlayer& player, const std::string&) {
                work("Backing Up", [place = place, player](const saves::Tell& tell) {
                    return saves::backUp(place, player, tell);
                });
            });
        });
    }

    // Who made it, and of whose save where the console has more than one player.
    std::string source(const saves::Backup& b) const
    {
        return madeBy(b.kind) + (several && !b.player.empty() ? ", " + b.player : "");
    }

    std::string describe(const saves::Backup& b) const
    {
        return saves::inWords(b.when, std::time(nullptr)) + ", " + source(b);
    }

    void askWhatToDo(const saves::Backup& b)
    {
        // As above: the answer comes once the list is closed.
        auto chosen = std::make_shared<int>(-1);
        auto* list  = new brls::Dropdown(
            describe(b), {"Restore It", "Edit a Copy of It", "Delete It"},
            [chosen](int number) { *chosen = number; }, -1, [this, chosen, b](int) {
                if (*chosen == 0)
                    askToRestore(b);
                else if (*chosen == 1)
                    openSaveEditor(game, b, {}, again);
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

    void askToRestore(const saves::Backup& b)
    {
        const std::string warning = tooNewFor(b.path);
        withGameClosed(place, [this, b, warning] {
            withPlayer(place, "Restore for which player?", b.player,
                       [this, b, warning](const O2nUiPlayer& player, const std::string& name) {
                           confirm("Restore this backup?\n\n" +
                                       describe(b) + "\n" + b.name + "\n\nIt replaces the save of " +
                                       name + ". The current save is backed up first." +
                                       (warning.empty() ? "" : "\n\n" + warning),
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
               [place = place] { saves::forgetAsked(place); }, "Back Up", [this, alive = std::weak_ptr<bool>(alive)] {
                   if (alive.expired())
                       return;
                   saves::forgetAsked(place);
                   askToBackUp();
               });
    }

    void askAbout(const saves::CutOff& cut)
    {
        // A window over the work would outlive this page. The next page asks again.
        if (working || brls::Application::getActivitiesStack().size() > 1)
            return;
        if (cut.is == saves::CutOff::Is::Over)
            return alert("", cut.text);
        if (cut.is != saves::CutOff::Is::Open)
            return askAsThePcDid();
        // The question may stay longer than the page it came from.
        const auto finish = [this, cut, alive = std::weak_ptr<bool>(alive)] {
            if (alive.expired())
                return;
            work("Restoring", [place = place, cut](const saves::Tell& tell) {
                return saves::finish(place, cut, tell);
            });
        };
        const std::string question = cut.text + "\n\n" + cut.backup.substr(cut.backup.rfind('/') + 1);
        if (cut.repair)
            return decide(question, "Not Now", [] {}, "Put It Back", finish);
        decide(question, "Keep My Save",
               [this, cut, alive = std::weak_ptr<bool>(alive)] {
                   if (alive.expired())
                       return;
                   work("One Moment", [place = place, cut](const saves::Tell&) {
                       return saves::drop(place, cut);
                   });
               },
               "Finish", finish);
    }
};

} // namespace

bool o2n::ui::backupAsked(const Game& game) { return hasSaves(game) && saves::asked(savesOf(game)); }

brls::View* o2n::ui::makeSavesPage(const Game& game, const Opener& open)
{
    return new SavesPage(game, open);
}
