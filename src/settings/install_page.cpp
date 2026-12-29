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
#include "work_view.hpp"

#include <cstdio>
#include <functional>
#include <string>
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

// The screen while it installs.
class InstallView : public WorkView
{
  public:
    InstallView(const install::Wanted& of, std::function<void()> then) : WorkView(std::move(then)), title(of)
    {
        begin("Installing " + title.shown, inWords(install::Stage::Checking), "Cancel",
              [this] { outcome = install::run(title, progress); });
    }

    ~InstallView() override
    {
        progress.cancel = true;
        finish();
    }

  private:
    const install::Wanted title;
    install::Progress progress;
    install::Outcome outcome{};

    void refresh() override
    {
        const install::Stage stage = progress.stage;
        setPart(progress.done, progress.total);
        line->setText(progress.cancel ? "Canceling" : inWords(stage));
        if (stage == install::Stage::Finishing)
            theButton->setState(brls::ButtonState::DISABLED);
    }

    void pressed() override
    {
        if (progress.stage != install::Stage::Finishing)
            progress.cancel = true;
    }

    void ended() override
    {
        show(outcome.ending != install::Ending::Failed, outcome.title, outcome.text);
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
    tile->addView(headline("Finish Installing the Game", 34.0f, color.main.ink));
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
        spaced(14.0f, row({button(same ? "Check or Repair" : "Install", ButtonKind::Plain,
                                  [game, open] { start(game, open, Place::Help); }, 240.0f)})),
    });
}
