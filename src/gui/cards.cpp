// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "cards.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

using namespace o2n;
using namespace o2n::desk;

namespace
{

constexpr float TILE_PAD = 22;

// A little of the writing's color in the surface.
NVGcolor tinted(const ui::Surface& on, float share) { return nvgLerpRGBA(on.fill, on.ink, share); }

} // namespace

Tile::Tile(const ui::Surface& on, std::function<void()> press) : Pressable(std::move(press)), surface(on)
{
    setAxis(brls::Axis::COLUMN);
    setAlignItems(brls::AlignItems::STRETCH);
    setJustifyContent(brls::JustifyContent::FLEX_START);
    setPadding(TILE_PAD, TILE_PAD, TILE_PAD, TILE_PAD);
    setCornerRadius(TILE_RADIUS);
    // Equal shares of the room, whatever is written on them.
    setWidth(0.0f);
    setGrow(1.0f);
}

void Tile::paintUnder(NVGcontext* vg, const Area& at)
{
    fillBox(vg, at, TILE_RADIUS, tinted(surface, pressed ? 0.12f : hovered(this) ? 0.06f : 0.0f));
}

Tile* desk::smallTile(ui::Mark mark, const std::string& title, const std::string& below,
                      const ui::Surface& on, std::function<void()> press)
{
    auto* tile = new Tile(on, std::move(press));
    tile->addView(new ui::MarkPicture(40.0f, mark, on.ink));
    tile->addView(spacer());
    tile->addView(new Text(title, 18.0f, on.ink, Face::SemiBold));
    add(tile, new Text(below, 13.0f, on.soft), gap::xs);
    return tile;
}

brls::Box* desk::plate(const ui::Surface& on)
{
    auto* box = vbox();
    box->setBackgroundColor(on.fill);
    box->setCornerRadius(TILE_RADIUS);
    box->setPadding(TILE_PAD, TILE_PAD, TILE_PAD, TILE_PAD);
    return box;
}

QuietButton::QuietButton(const std::string& words, const ui::Surface& on, std::function<void()> press)
    : Button(words, Kind::Secondary, std::move(press)), ink(on.ink)
{
    if (NVGcontext* vg = brls::Application::getNVGContext())
        setWidth(std::ceil(Pen(vg, Face::SemiBold, size::body).width(words)) + 2 * BUTTON_PAD + 2.0f);
    showWords();
}

Button::Look QuietButton::look(bool over) const
{
    if (!enabled)
        return {color::alpha(ink, 0.45f)};
    Look plain{ink};
    if (over)
        plain.fill = color::alpha(ink, pressed ? 0.18f : 0.1f);
    return plain;
}

TileProgress::TileProgress(const ui::Surface& on) : surface(on)
{
    setHeight(8.0f + gap::s + WORD_LINES * LINE_HEIGHT);
    setShrink(0.0f);
}

void TileProgress::set(float s, const std::string& text)
{
    share = s;
    words = text;
}

void TileProgress::paint(NVGcontext* vg, const Area& at)
{
    const Area bar{at.x, at.y, at.w, 8.0f};
    fillBox(vg, bar, 4.0f, color::alpha(surface.ink, 0.2f));
    Area part = bar;
    if (share >= 0.0f)
    {
        part.w = bar.w * std::min(share, 1.0f);
    }
    else // how far it is is not known: a piece runs along the bar
    {
        constexpr double LAP = 1.6; // seconds
        const double now     = static_cast<double>(brls::getCPUTimeUsec()) / 1e6;
        part.w               = bar.w * 0.28f;
        part.x += (bar.w + part.w) * static_cast<float>(std::fmod(now, LAP) / LAP) - part.w;
        brls::Application::setActiveEvent(true); // keep drawing
    }
    if (part.w > 0.5f)
    {
        nvgSave(vg);
        nvgIntersectScissor(vg, bar.x, bar.y, bar.w, bar.h);
        fillBox(vg, part, 4.0f, color::action());
        nvgRestore(vg);
    }
    Pen pen(vg, Face::Regular, size::body);
    pen.ink(surface.soft);
    NVGtextRow rows[WORD_LINES];
    const int count = nvgTextBreakLines(vg, words.c_str(), nullptr, at.w, rows, WORD_LINES);
    for (int i = 0; i < count; ++i)
        nvgText(vg, at.x, at.y + 8.0f + gap::s + (static_cast<float>(i) + 0.5f) * LINE_HEIGHT, rows[i].start,
                rows[i].end);
}

StepCircle::StepCircle(int n, State s) : number(n), state(s)
{
    setDimensions(30.0f, 30.0f);
    setShrink(0.0f);
}

void StepCircle::paint(NVGcontext* vg, const Area& at)
{
    const bool done = state == State::Done;
    NVGcolor fill = ui::color.quiet.fill, ink = ui::color.quiet.ink;
    if (done)
        fill = color::accent(), ink = color::window();
    else if (state == State::Now)
        fill = color::action(), ink = color::onAction();
    else if (state == State::Plain)
        fill = ui::color.main.fill, ink = ui::color.main.ink;
    fillBox(vg, at, at.w / 2.0f, fill);
    if (done)
        return drawGlyph(vg, glyph::TICK, at.x + at.w / 2.0f, at.middle(), 18.0f, ink);
    Pen pen(vg, Face::SemiBold, 14.0f, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
    pen.ink(ink);
    pen.write(at.x + at.w / 2.0f, at.middle(), std::to_string(number));
}
