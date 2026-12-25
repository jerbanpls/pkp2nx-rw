// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "tiles.hpp"

#include <utility>

using namespace o2n::ui;

static constexpr float ROUND = 26.0f, PAD = 26.0f;

Tile::Tile(const Surface& of, std::function<void()> press) : brls::Box(brls::Axis::COLUMN)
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

brls::Box* o2n::ui::gapFiller()
{
    auto* room = new brls::Box();
    room->setGrow(1.0f);
    return room;
}

brls::Label* o2n::ui::wrapped(const std::string& words, float size, const NVGcolor& ink)
{
    brls::Label* label = text(words, size, ink);
    label->setIsWrapping(true);
    return label;
}

Tile* o2n::ui::smallTile(Mark mark, const std::string& title, const std::string& below, const Surface& on,
                         std::function<void()> press)
{
    auto* tile = new Tile(on, std::move(press));
    tile->addView(new MarkPicture(58.0f, mark, on.ink));
    tile->addView(gapFiller());
    tile->addView(headline(title, 26.0f, on.ink));
    tile->addView(spaced(4.0f, wrapped(below, 18.0f, on.soft)));
    return tile;
}

brls::Box* o2n::ui::tilePage()
{
    brls::Box* const page = column();
    page->setPadding(26.0f, EDGE, 22.0f, EDGE);
    return page;
}
