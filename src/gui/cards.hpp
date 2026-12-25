// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

// The colored tiles of the pages for players, and what stands on them.

#include "desk.hpp"
#include "drawings.hpp"
#include "kit.hpp"

#include <functional>
#include <string>

namespace o2n::desk
{

constexpr float TILE_RADIUS = 18; // corners of a tile
constexpr float TILE_GAP    = 14; // between two

// A colored surface that is one button.
class Tile : public Pressable
{
  public:
    Tile(const ui::Surface& on, std::function<void()> press);

  protected:
    void paintUnder(NVGcontext* vg, const Area& at) override;

  private:
    const ui::Surface surface;
};

// A mark at the top, and two lines of writing at the bottom.
Tile* smallTile(ui::Mark mark, const std::string& title, const std::string& below, const ui::Surface& on,
                std::function<void()> press);

// The same surface with nothing to press but what is put on it.
brls::Box* plate(const ui::Surface& on);

// Words to press, for what matters less than the button beside them.
class QuietButton : public Button
{
  public:
    QuietButton(const std::string& label, const ui::Surface& on, std::function<void()> press);

  protected:
    Look look(bool over) const override;

  private:
    const NVGcolor ink;
};

// How far work is: a bar over the whole width, and the words under it.
class TileProgress : public Drawn
{
  public:
    explicit TileProgress(const ui::Surface& on);
    void set(float share, const std::string& text); // share < 0: not known

  protected:
    void paint(NVGcontext* vg, const Area& at) override;

  private:
    static constexpr int WORD_LINES = 2; // in a small window one is too short

    const ui::Surface surface;
    float share = -1;
    std::string words;
};

// A number, or a tick, in a circle.
class StepCircle : public Drawn
{
  public:
    enum class State
    {
        Done,
        Now,
        Later,
        Plain, // of a list, not of steps to do
    };
    StepCircle(int number, State state);

  protected:
    void paint(NVGcontext* vg, const Area& at) override;

  private:
    const int number;
    const State state;
};

} // namespace o2n::desk
