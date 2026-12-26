// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The pictures that both apps draw: a console, and the marks on the tiles. All of them are our own.
#pragma once

#include <borealis.hpp>

namespace o2n::ui
{

// What is on the drawn console's screen.
enum class Scene
{
    Hills,
    Peaks,
    Sliders,
    Question, // the screen is dark: something is wrong
};

// A handheld console; its height follows from the width.
class ConsolePicture : public brls::Box
{
  public:
    ConsolePicture(float width, Scene shown);
    void draw(NVGcontext* vg, float x, float y, float w, float h, brls::Style look,
              brls::FrameContext* frame) override;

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
    Waves, // a wireless connection
    Person,
    Bag,
    House,
    Bolt,
    Wheel,
    Book,
    Rise,    // an arrow up
    Picture, // in a frame
};

// A line drawing in a square.
class MarkPicture : public brls::Box
{
  public:
    MarkPicture(float size, Mark shown, const NVGcolor& color);
    void draw(NVGcontext* vg, float x, float y, float w, float h, brls::Style look,
              brls::FrameContext* frame) override;

  private:
    const Mark mark;
    const NVGcolor ink;
};

} // namespace o2n::ui
