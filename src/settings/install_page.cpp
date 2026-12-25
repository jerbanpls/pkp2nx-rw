// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// Installing the title that the PC app copied: the tile that offers it, the card under Something
// wrong?, and the screen while it goes on. What may be installed, and how, is install.cpp's.

#include "games.hpp"
#include "install.hpp"
#include "kit.hpp"
#include "screens.hpp"
#include "tiles.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <functional>
#include <string>
#include <thread>
#include <utility>

extern "C" {
#include "o2n/remove.h"
}

// Defined by their full names: what does not match the header does not compile.
using namespace o2n::ui;
namespace install = o2n::install;

namespace
{

install::Wanted titleOf(const Game& game)
{
    char name[O2N_NAME_MAX] = {};
    o2n_title_file_name(game.info->name, game.folder.c_str(), name, sizeof(name));
    char runtime[64];
    std::snprintf(runtime, sizeof(runtime), "sdmc:/atmosphere/contents/%016llX/exefs/main",
                  static_cast<unsigned long long>(game.info->title_id));
    return {o2n_ui_root(), name, game.displayName(), game.info->title_id, runtime};
}

install::Look lookFor(const Game& game)
{
    return game.info ? install::look(titleOf(game)) : install::Look{};
}

std::string inWords(install::Stage stage)
{
    switch (stage)
    {
        case install::Stage::Checking:  return "Checking the file from your PC";
        case install::Stage::Copying:   return "Copying it into place";
        case install::Stage::Comparing: return "Comparing the copy with the file";
        case install::Stage::Finishing: return "Almost done. Keep the console on";
    }
    return "";
}

// The whole screen: how far it is, then how it ended. The install has a thread of its own, which
// ends before this view does.
class InstallView : public brls::Box
{
  public:
    InstallView(const install::Wanted& of, std::function<void()> then)
        : brls::Box(brls::Axis::COLUMN), title(of), after(std::move(then))
    {
        setAlignItems(brls::AlignItems::STRETCH);
        setBackgroundColor(color.background);
        setPadding(40.0f, EDGE, 40.0f, EDGE);

        fill = new brls::Box();
        fill->setHeight(10.0f);
        fill->setCornerRadius(5.0f);
        fill->setBackgroundColor(color.action);
        fill->setWidthPercentage(0.0f);
        brls::Box* const track = column({fill});
        track->setCornerRadius(5.0f);
        track->setBackgroundColor(color.main.soft);
        place(color.main, Scene::Hills, "Installing " + title.shown, inWords(install::Stage::Checking),
             "Cancel", spaced(20.0f, track));

        const auto pressed = [this](brls::View*) {
            press();
            return true;
        };
        registerAction("", brls::BUTTON_B, pressed, true);
        registerAction("", brls::BUTTON_START, pressed, true); // not out of the app in between

        stayAwake(true);
        worker = std::thread([this] {
            outcome = install::run(title, progress);
            ended   = true;
        });
        timer.setCallback([this] { refresh(); });
        timer.start(100);
    }

    ~InstallView() override
    {
        timer.stop();
        progress.cancel = true;
        if (worker.joinable())
            endWork();
    }

  private:
    const install::Wanted title;
    const std::function<void()> after;
    install::Progress progress;
    install::Outcome outcome{};
    std::atomic_bool ended{false};
    std::thread worker;
    brls::RepeatingTimer timer;

    brls::Box* fill          = nullptr;
    brls::Label* line        = nullptr;
    brls::Button* theButton  = nullptr;

    void endWork()
    {
        worker.join();
        stayAwake(false);
    }

    // Puts another surface in the place of the one that is there.
    void place(const Surface& on, Scene scene, const std::string& words, const std::string& below,
              const std::string& label, brls::View* more)
    {
        brls::View* const old = getChildren().empty() ? nullptr : getChildren().front();
        brls::Box* const all  = column();
        all->setBackgroundColor(on.fill);
        all->setCornerRadius(26.0f);
        all->setPadding(44.0f, 52.0f, 40.0f, 52.0f);
        all->setGrow(1.0f);
        line      = spaced(12.0f, wrapped(below, 22.0f, on.soft));
        theButton = button(label, ButtonKind::Primary, [this] { press(); }, 260.0f);
        all->addView(new ConsolePicture(300.0f, scene));
        all->addView(gapFiller());
        all->addView(headline(words, 42.0f, on.ink));
        all->addView(line);
        if (more)
            all->addView(more);
        all->addView(spaced(28.0f, row({theButton})));
        addView(all);
        if (!old)
            return;
        brls::Application::giveFocus(theButton);
        removeView(old);
    }

    void refresh()
    {
        if (!worker.joinable())
            return;
        if (ended)
        {
            endWork();
            timer.stop();
            const bool good = outcome.ending != install::Ending::Failed;
            place(good ? color.main : color.warm, good ? Scene::Hills : Scene::Question, outcome.title,
                 outcome.text, good ? "Done" : "Close", nullptr);
            return;
        }
        const uint64_t total       = progress.total;
        const install::Stage stage = progress.stage;
        if (total > 0)
            fill->setWidthPercentage(100.0f * static_cast<float>(std::min<uint64_t>(progress.done, total)) /
                                     static_cast<float>(total));
        line->setText(progress.cancel ? "Canceling" : inWords(stage));
        if (stage == install::Stage::Finishing)
            theButton->setState(brls::ButtonState::DISABLED);
    }

    void press()
    {
        if (!worker.joinable())
            brls::Application::popActivity(brls::TransitionAnimation::FADE, after);
        else if (progress.stage != install::Stage::Finishing)
            progress.cancel = true;
    }
};

void start(const Game& game, const Opener& open, Place back)
{
    brls::Application::pushActivity(
        new brls::Activity(new InstallView(titleOf(game), [open, back] { open(back); })));
}

} // namespace

bool o2n::ui::titleWaits(const Game& game)
{
    return lookFor(game).offer == install::Offer::Ready;
}

Tile* o2n::ui::installTile(const Game& game, const Opener& open)
{
    if (!titleWaits(game))
        return nullptr;
    auto* const tile = new Tile(color.main, [game, open] { start(game, open, Place::Home); });
    tile->addView(new ConsolePicture(230.0f, Scene::Hills));
    tile->addView(gapFiller());
    tile->addView(headline("Finish installing " + game.displayName(), 34.0f, color.main.ink));
    tile->addView(spaced(8.0f, wrapped("Ready to install. Your save stays as it is.", 20.0f,
                                       color.main.soft)));
    brls::Box* const sign = row({headline("Install", 22.0f, color.onAction)});
    sign->setBackgroundColor(color.action);
    sign->setCornerRadius(12.0f);
    sign->setPadding(12.0f, 28.0f, 12.0f, 28.0f);
    tile->addView(spaced(18.0f, row({sign})));
    return tile;
}

brls::View* o2n::ui::titleCard(const Game& game, const Opener& open)
{
    const install::Look look = lookFor(game);
    const bool same          = look.offer == install::Offer::Same;
    if (look.offer == install::Offer::Nothing)
        return nullptr;
    if (!same && look.offer != install::Offer::Ready)
        return card({note(look.why, 17.0f)});
    const std::string version = look.version.empty() ? "" : " (" + look.version + ")";
    return card({
        note(same ? "The title from your PC app" + version + " is installed. If the game does not "
                    "start, compare it with the file from your PC. Damaged parts are replaced"
                  : "The title from your PC app" + version + " is ready to install. Your save stays "
                    "as it is",
             17.0f),
        spaced(14.0f, row({button(same ? "Check or repair" : "Install", ButtonKind::Plain,
                                  [game, open] { start(game, open, Place::Help); }, 240.0f)})),
    });
}
