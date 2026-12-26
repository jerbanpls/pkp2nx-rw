// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The first page with its tiles, and the page that asks how the game should run.

#include "games.hpp"
#include "screens.hpp"
#include "tiles.hpp"

#include <functional>
#include <string>

extern "C" {
#include "o2n/settings_model.h"
}

using namespace o2n::ui;

namespace
{

brls::Box* pair(brls::View* left, brls::View* right)
{
    brls::Box* const both = row({left, right});
    both->setAlignItems(brls::AlignItems::STRETCH);
    both->setGrow(1.0f);
    right->setMarginLeft(BETWEEN);
    return both;
}

// ---- How the game runs ----

enum class Way
{
    Steady,
    Sharp,
    Custom,
};

// The settings of one game that the three ways are made of.
class RunSettings
{
  public:
    explicit RunSettings(const Game& game) : file(game.settingsPath()), info(game.info.get())
    {
        readable = o2n_config_load(&cfg, file.c_str());
        if (!info)
            return;
        o2n_config_game_defaults(&cfg, info);
        o2n_config_prune_options(&cfg, info);
        limit = numberOf(FPS, "30 ");
    }

    // Whether there is a choice: the game must be able to change its size.
    bool offered() const
    {
        return info && limit != NONE && o2n_row_state(info, &cfg, &RENDER).shown &&
               o2n_row_state(info, &cfg, &FLOOR).shown;
    }

    Way way() const
    {
        const bool full = offered() && !cfg.custom_picture && o2n_row_state(info, &cfg, &RENDER).chosen == 0 &&
                          o2n_row_state(info, &cfg, &FPS).chosen == limit;
        return !full ? Way::Custom : cfg.dynamic ? Way::Steady : Way::Sharp;
    }

    // What is set, for a player who chose none of the two ways.
    std::string own() const
    {
        if (!offered())
            return "every picture setting";
        const std::string size = o2n_row_value(info, &RENDER, o2n_row_state(info, &cfg, &RENDER).chosen).s;
        return size + (cfg.fps_limit ? ", up to " + std::to_string(cfg.fps_limit) + " fps" : ", no FPS limit");
    }

    // False when it could not be written. Custom changes no setting: it is only
    // remembered, as the player may keep what one of the other two has set.
    bool choose(Way to)
    {
        cfg.custom_picture = to == Way::Custom;
        if (to == Way::Custom)
            return save();
        o2n_row_choose(info, &cfg, &RENDER, 0); // the largest
        o2n_row_choose(info, &cfg, &FPS, limit);
        o2n_row_choose(info, &cfg, &DYNAMIC, to == Way::Steady);
        return save();
    }

    const std::string file;

  private:
    static constexpr uint32_t NONE = UINT32_MAX;
    static constexpr O2nRow RENDER{O2N_ROW_RENDER}, FLOOR{O2N_ROW_FLOOR}, FPS{O2N_ROW_FPS},
        DYNAMIC{O2N_ROW_DYNAMIC};

    bool save() const { return readable && o2n_config_save(&cfg, file.c_str()); }

    // The choice of a row that begins with these words.
    uint32_t numberOf(const O2nRow& row, const std::string& words) const
    {
        const uint32_t count = o2n_row_state(info, &cfg, &row).choices;
        for (uint32_t i = 0; i < count; ++i)
            if (std::string(o2n_row_value(info, &row, i).s).rfind(words, 0) == 0)
                return i;
        return NONE;
    }

    const O2nGameInfo* const info;
    O2nConfig cfg{};
    bool readable = false; // else a save would lose what the file says
    uint32_t limit = NONE;
};

const char* nameOf(Way way)
{
    return way == Way::Steady ? "Prioritize Performance" : way == Way::Sharp ? "Prioritize Graphics" : "Custom";
}

const char* aboutWay(Way way)
{
    switch (way)
    {
        case Way::Steady: return "Aims for 30 fps at 1280x720. In busy places the picture gets softer to keep the speed.";
        case Way::Sharp:  return "Always 1280x720. Busy places slow down: 15 to 25 fps in our tests.";
        default:          return "Choose every picture setting yourself.";
    }
}

} // namespace

brls::View* o2n::ui::makeHome(const Game& game, const Opener& open, Place from)
{
    const auto to = [open](Place place) { return [open, place] { open(place); }; };
    const RunSettings run(game);

    // A title that waits to be installed takes the place, and leaves the picture a line below it.
    Tile* const next = installTile(game, open);
    const Surface& on = next ? color.quiet : color.main;
    auto* picture = new Tile(on, to(run.offered() ? Place::Picture : Place::AllPicture));
    if (!next)
    {
        picture->addView(new ConsolePicture(350.0f, Scene::Hills));
        picture->addView(gapFiller());
    }
    picture->addView(headline("Graphics Settings", next ? 26.0f : 42.0f, on.ink));
    picture->addView(spaced(next ? 4.0f : 8.0f, wrapped(std::string(nameOf(run.way())) + ": " +
                                          (run.way() == Way::Steady  ? "softer in busy places"
                                           : run.way() == Way::Sharp ? "highest resolution"
                                                                     : run.own()),
                                      next ? 18.0f : 21.0f, on.soft)));
    brls::Box* big = picture;
    if (next)
    {
        next->setWidth(brls::View::AUTO);
        picture->setWidth(brls::View::AUTO);
        picture->setGrow(0.0f);
        big = column({next, spaced(BETWEEN, picture)});
        big->setWidth(0.0f);
    }
    big->setGrow(1.5f);

    const bool saves   = hasSaves(game);
    auto* const save = smallTile(Mark::Save, "Saves", saves ? "Back up, restore, delete" : "Not for this game",
                                 color.sea, to(saves ? Place::Saves : Place::Home));
    auto* const extras = smallTile(Mark::Star, "Extras", "Save editor, loading screen", color.quiet,
                                   to(Place::Extras));
    auto* const help   = smallTile(Mark::Question, "Something Wrong?", "Logs, last run, reset",
                                   color.warm, to(Place::Help));
    auto* const app    = smallTile(Mark::Half, "App Settings", "Colors, updates, about", color.quiet,
                                   to(Place::App));
    // Up and down stay in their column; borealis would go to the start of the other row.
    for (const auto& [upper, lower] : {std::pair{save, help}, {extras, app}})
    {
        upper->setCustomNavigationRoute(brls::FocusDirection::DOWN, lower);
        lower->setCustomNavigationRoute(brls::FocusDirection::UP, upper);
    }
    brls::Box* const right = column({pair(save, extras), spaced(BETWEEN, pair(help, app))});
    right->setGrow(2.0f);
    right->setWidth(0.0f);
    right->setMarginLeft(BETWEEN);

    brls::Box* const page = tilePage();
    brls::Box* const all  = row({big, right});
    all->setAlignItems(brls::AlignItems::STRETCH);
    all->setGrow(1.0f);
    page->addView(all);

    // The tile that led to the page one comes back from.
    const bool lowRow = from == Place::Help || from == Place::App;
    if (lowRow || from == Place::Saves || from == Place::Extras)
    {
        const bool second = from == Place::Extras || from == Place::App;
        all->setDefaultFocusedIndex(1);
        right->setDefaultFocusedIndex(lowRow ? 1 : 0);
        (lowRow ? help : save)->getParent()->setDefaultFocusedIndex(second ? 1 : 0);
    }
    return page;
}

brls::View* o2n::ui::makePictureChoice(const Game& game, const Opener& open)
{
    brls::Box* const all = row();
    all->setAlignItems(brls::AlignItems::STRETCH);
    all->setGrow(1.0f);

    const Way now = RunSettings(game).way();
    for (const auto& [way, scene] : {std::pair{Way::Steady, Scene::Hills}, {Way::Sharp, Scene::Peaks},
                                     {Way::Custom, Scene::Sliders}})
    {
        const Surface& on = way == now ? color.main : color.plain;
        auto* tile        = new Tile(on, [game, open, way = way] {
            RunSettings run(game);
            if (!run.choose(way))
                return alert("Couldn't Save", "Could not write " + run.file + ".");
            open(way == Way::Custom ? Place::AllPicture : Place::Picture);
        });
        if (way != Way::Steady)
            tile->setMarginLeft(BETWEEN);
        tile->addView(new ConsolePicture(300.0f, scene));
        tile->addView(spaced(20.0f, headline(nameOf(way), 28.0f, on.ink)));
        tile->addView(spaced(8.0f, wrapped(aboutWay(way), 20.0f, on.soft)));
        tile->addView(gapFiller());
        if (way == now)
        {
            auto* round = new brls::Box();
            round->setWidth(40.0f);
            round->setHeight(40.0f);
            round->setCornerRadius(20.0f);
            round->setBackgroundColor(color.action);
            round->setAlignItems(brls::AlignItems::CENTER);
            round->setJustifyContent(brls::JustifyContent::CENTER);
            round->addView(new MarkPicture(24.0f, Mark::Tick, color.onAction));
            brls::Label* const said = headline("In Use", 20.0f, on.ink);
            said->setMarginLeft(12.0f);
            tile->addView(row({round, said}));
        }
        else if (way == Way::Steady)
            tile->addView(headline("Recommended", 20.0f, on.ink));
        all->addView(tile);
        if (way == now)
            all->setDefaultFocusedIndex(static_cast<int>(way));
    }

    brls::Box* const page = tilePage();
    page->addView(all);
    return page;
}
