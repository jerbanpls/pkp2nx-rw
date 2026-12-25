// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The first page with its tiles, and the page that asks how the game should run.

#include "games.hpp"
#include "kit.hpp"
#include "screens.hpp"

#include <functional>
#include <string>

extern "C" {
#include "o2n/settings_model.h"
}

using namespace o2n::ui;

namespace
{

constexpr float ROUND = 26.0f, PAD = 26.0f, BETWEEN = 20.0f, EDGE = 44.0f;

// ---- Drawings, all of them our own ----

enum class Scene
{
    Hills,
    Peaks,
    Sliders,
};

void fill(NVGcontext* vg, const NVGcolor& ink)
{
    nvgFillColor(vg, ink);
    nvgFill(vg);
}

void dot(NVGcontext* vg, float x, float y, float r, const NVGcolor& ink)
{
    nvgBeginPath(vg);
    nvgCircle(vg, x, y, r);
    fill(vg, ink);
}

// What is on the drawn console's screen, which is 200 by 144 from 100, 20.
void drawScene(NVGcontext* vg, Scene scene)
{
    const NVGcolor deep = nvgRGB(11, 122, 127), soft = nvgRGB(93, 183, 173);
    const NVGcolor coral = nvgRGB(255, 107, 74), white = nvgRGB(255, 255, 255);
    // From a line across the picture down to its lower edge.
    const auto land = [vg](const NVGcolor& ink) {
        nvgLineTo(vg, 300, 158);
        nvgArcTo(vg, 300, 164, 294, 164, 6);
        nvgLineTo(vg, 106, 164);
        nvgArcTo(vg, 100, 164, 100, 158, 6);
        nvgClosePath(vg);
        fill(vg, ink);
    };
    nvgBeginPath(vg);
    switch (scene)
    {
        case Scene::Hills:
            nvgMoveTo(vg, 100, 120);
            nvgQuadTo(vg, 150, 78, 200, 112);
            nvgQuadTo(vg, 250, 146, 300, 96);
            land(soft);
            nvgBeginPath(vg);
            nvgMoveTo(vg, 100, 144);
            nvgQuadTo(vg, 160, 112, 220, 140);
            nvgQuadTo(vg, 262, 158, 300, 132);
            land(deep);
            dot(vg, 258, 56, 15, white);
            break;
        case Scene::Peaks:
            nvgMoveTo(vg, 100, 140);
            nvgLineTo(vg, 146, 78);
            nvgLineTo(vg, 178, 118);
            nvgLineTo(vg, 214, 62);
            nvgLineTo(vg, 300, 146);
            land(deep);
            nvgBeginPath(vg);
            nvgMoveTo(vg, 214, 62);
            for (const auto& [x, y] : {std::pair{236, 84}, {222, 90}, {214, 83}, {204, 90}, {198, 87}})
                nvgLineTo(vg, x, y);
            nvgClosePath(vg);
            fill(vg, white);
            dot(vg, 262, 50, 13, coral);
            break;
        case Scene::Sliders:
            for (const auto& [y, at] : {std::pair{56, 230}, {92, 156}, {128, 196}})
            {
                nvgBeginPath(vg);
                nvgRoundedRect(vg, 124, y - 4, 152, 8, 4);
                fill(vg, deep);
                dot(vg, at, y, 13, coral);
            }
            break;
    }
}

// A handheld console, 400 by 190 before it is scaled.
class ConsolePicture : public brls::Box
{
  public:
    ConsolePicture(float width, Scene shown) : scene(shown), scale(width / 400.0f)
    {
        setWidth(width);
        setHeight(190.0f * scale);
        setShrink(0.0f);
    }

    void draw(NVGcontext* vg, float x, float y, float, float, brls::Style, brls::FrameContext*) override
    {
        const NVGcolor shade = nvgRGBA(0, 0, 0, 85);
        nvgSave(vg);
        nvgTranslate(vg, x, y);
        nvgScale(vg, scale, scale);
        nvgBeginPath(vg);
        nvgRoundedRect(vg, 6, 14, 388, 172, 44);
        fill(vg, nvgRGBA(0, 0, 0, 50));
        nvgBeginPath(vg);
        nvgRoundedRectVarying(vg, 6, 6, 86, 172, 44, 0, 0, 44);
        fill(vg, nvgRGB(255, 107, 74));
        nvgBeginPath(vg);
        nvgRoundedRectVarying(vg, 308, 6, 86, 172, 0, 44, 44, 0);
        fill(vg, nvgRGB(247, 243, 234));
        nvgBeginPath(vg);
        nvgRect(vg, 88, 6, 224, 172);
        fill(vg, nvgRGB(7, 47, 56));
        nvgBeginPath(vg);
        nvgRoundedRect(vg, 100, 20, 200, 144, 6);
        fill(vg, nvgRGB(191, 233, 230));
        drawScene(vg, scene);
        dot(vg, 49, 56, 17, shade);
        dot(vg, 351, 118, 17, shade);
        for (const auto& [cx, cy] : {std::pair{49, 120}, {351, 60}})
            for (const auto& [dx, dy] : {std::pair{0, -14}, {0, 14}, {-14, 0}, {14, 0}})
                dot(vg, cx + dx, cy + dy, 6, shade);
        nvgRestore(vg);
    }

  private:
    const Scene scene;
    const float scale;
};

enum class Mark
{
    Save,
    Star,
    Question,
    Half,
    Tick,
};

// A line drawing on a field of 48 by 48.
class MarkPicture : public brls::Box
{
  public:
    MarkPicture(float size, Mark shown, const NVGcolor& color) : mark(shown), ink(color)
    {
        setWidth(size);
        setHeight(size);
        setShrink(0.0f);
    }

    void draw(NVGcontext* vg, float x, float y, float w, float, brls::Style, brls::FrameContext*) override
    {
        nvgSave(vg);
        nvgTranslate(vg, x, y);
        nvgScale(vg, w / 48.0f, w / 48.0f);
        nvgLineCap(vg, NVG_ROUND);
        nvgLineJoin(vg, NVG_ROUND);
        nvgStrokeWidth(vg, 3.6f);
        nvgStrokeColor(vg, ink);
        nvgBeginPath(vg);
        switch (mark)
        {
            case Mark::Save:
                line(vg, {{8, 8}, {34, 8}, {40, 14}, {40, 40}, {8, 40}, {8, 8}});
                line(vg, {{16, 8}, {16, 18}, {31, 18}, {31, 8}});
                line(vg, {{15, 40}, {15, 28}, {33, 28}, {33, 40}});
                break;
            case Mark::Star:
                line(vg, {{24, 6}, {29.5f, 17.5f}, {42, 19}, {33, 28}, {35, 41}, {24, 35}, {13, 41},
                          {15, 28}, {6, 19}, {18.5f, 17.5f}, {24, 6}});
                break;
            case Mark::Question:
                nvgCircle(vg, 24, 24, 18);
                nvgMoveTo(vg, 18.5f, 19.5f);
                nvgBezierTo(vg, 18.5f, 12, 30, 12, 29.8f, 19.8f);
                nvgBezierTo(vg, 29.5f, 24, 24, 23.5f, 24, 28.5f);
                nvgStroke(vg);
                dot(vg, 24, 34.5f, 2.2f, ink);
                nvgBeginPath(vg);
                break;
            case Mark::Half:
                nvgCircle(vg, 24, 24, 18);
                nvgStroke(vg);
                nvgBeginPath(vg);
                nvgArc(vg, 24, 24, 18, -NVG_PI / 2, NVG_PI / 2, NVG_CW);
                nvgClosePath(vg);
                fill(vg, ink);
                nvgBeginPath(vg);
                break;
            case Mark::Tick:
                line(vg, {{9, 25}, {20, 36}, {40, 13}});
                break;
        }
        nvgStroke(vg);
        nvgRestore(vg);
    }

  private:
    static void line(NVGcontext* vg, std::initializer_list<std::pair<float, float>> points)
    {
        bool first = true;
        for (const auto& [x, y] : points)
        {
            if (first)
                nvgMoveTo(vg, x, y);
            else
                nvgLineTo(vg, x, y);
            first = false;
        }
    }

    const Mark mark;
    const NVGcolor ink;
};

// ---- Tiles ----

// A colored surface that is one button.
class Tile : public brls::Box
{
  public:
    Tile(const Surface& of, std::function<void()> press) : brls::Box(brls::Axis::COLUMN)
    {
        setAlignItems(brls::AlignItems::STRETCH);
        setBackgroundColor(of.fill);
        setCornerRadius(ROUND);
        setPadding(PAD, PAD, PAD, PAD);
        setGrow(1.0f);
        // Equal shares of the room, whatever is written on them.
        setWidth(0.0f);
        setFocusable(true);
        setHighlightCornerRadius(ROUND + 4.0f);
        setHighlightPadding(3.0f);
        setHideHighlightBackground(true);
        registerClickAction([press](brls::View*) {
            press();
            return true;
        });
        addGestureRecognizer(new brls::TapGestureRecognizer(this));
    }
};

brls::Box* gapFiller()
{
    auto* room = new brls::Box();
    room->setGrow(1.0f);
    return room;
}

brls::Label* wrapped(const std::string& words, float size, const NVGcolor& ink)
{
    brls::Label* label = text(words, size, ink);
    label->setIsWrapping(true);
    return label;
}

Tile* smallTile(Mark mark, const std::string& title, const std::string& below, const Surface& on,
                std::function<void()> press)
{
    auto* tile = new Tile(on, std::move(press));
    tile->addView(new MarkPicture(58.0f, mark, on.ink));
    tile->addView(gapFiller());
    tile->addView(headline(title, 26.0f, on.ink));
    tile->addView(spaced(4.0f, wrapped(below, 18.0f, on.soft)));
    return tile;
}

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
    explicit RunSettings(const Game& game) : info(game.info.get()), file(game.settingsPath())
    {
        o2n_config_load(&cfg, file.c_str());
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
        const bool full = offered() && o2n_row_state(info, &cfg, &RENDER).chosen == 0 &&
                          o2n_row_state(info, &cfg, &FPS).chosen == limit;
        return !full ? Way::Custom : cfg.dynamic ? Way::Steady : Way::Sharp;
    }

    // False when it could not be written.
    bool choose(Way to)
    {
        o2n_row_choose(info, &cfg, &RENDER, 0); // the largest
        o2n_row_choose(info, &cfg, &FPS, limit);
        cfg.dynamic = to == Way::Steady;
        return o2n_config_save(&cfg, file.c_str());
    }

    const std::string file;

  private:
    static constexpr uint32_t NONE = UINT32_MAX;
    static constexpr O2nRow RENDER{O2N_ROW_RENDER}, FLOOR{O2N_ROW_FLOOR}, FPS{O2N_ROW_FPS};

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
    uint32_t limit = NONE;
};

const char* nameOf(Way way)
{
    return way == Way::Steady ? "Steady speed" : way == Way::Sharp ? "Always sharp" : "Custom";
}

const char* aboutWay(Way way)
{
    switch (way)
    {
        case Way::Steady: return "Aims for 30 fps. The picture gets softer in busy places.";
        case Way::Sharp:  return "Stays at the highest resolution. Busy places can slow down.";
        default:          return "Choose every picture setting yourself.";
    }
}

brls::Box* frame()
{
    brls::Box* const page = column();
    page->setPadding(26.0f, EDGE, 22.0f, EDGE);
    return page;
}

} // namespace

brls::View* o2n::ui::makeHome(const Game& game, const Opener& open, Place from)
{
    const auto to = [open](Place place) { return [open, place] { open(place); }; };
    const RunSettings run(game);

    auto* big = new Tile(color.main, to(run.offered() ? Place::Picture : Place::AllPicture));
    big->addView(new ConsolePicture(350.0f, Scene::Hills));
    big->addView(gapFiller());
    big->addView(headline("Picture", 42.0f, color.main.ink));
    big->addView(spaced(8.0f, wrapped(std::string(nameOf(run.way())) + ": " +
                                          (run.way() == Way::Steady  ? "softer in busy places"
                                           : run.way() == Way::Sharp ? "highest resolution"
                                                                     : "your own settings"),
                                      21.0f, color.main.soft)));
    big->setGrow(1.5f);

    const bool saves   = game.folder == "pokopia";
    auto* const save = smallTile(Mark::Save, "Saves", saves ? "Edit a backup" : "Not for this game",
                                 color.sea, to(saves ? Place::Saves : Place::Home));
    auto* const extras = smallTile(Mark::Star, "Extras", "Loading picture, events", color.quiet,
                                   to(Place::Extras));
    auto* const help   = smallTile(Mark::Question, "Something wrong?", "Logs, last run, reset",
                                   color.warm, to(Place::Help));
    auto* const app    = smallTile(Mark::Half, "This app", "Colors, updates, about", color.quiet,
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

    brls::Box* const page = frame();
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
            if (way == Way::Custom)
                return open(Place::AllPicture);
            RunSettings run(game);
            if (!run.choose(way))
                return alert("Couldn't save", "Could not write " + run.file + ".");
            open(Place::Picture);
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
            brls::Label* const said = headline("In use", 20.0f, on.ink);
            said->setMarginLeft(12.0f);
            tile->addView(row({round, said}));
        }
        else if (way == Way::Steady)
            tile->addView(headline("Recommended", 20.0f, on.ink));
        all->addView(tile);
        if (way == now)
            all->setDefaultFocusedIndex(static_cast<int>(way));
    }

    brls::Box* const page = frame();
    page->addView(all);
    return page;
}
