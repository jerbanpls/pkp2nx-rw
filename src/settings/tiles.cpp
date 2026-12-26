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

// ---- The screen ----

// A button of the console as a round sign.
static brls::Box* makeKeyBadge(const std::string& key)
{
    brls::Label* const sign = headline(key, 15.0f, color.background);
    brls::Box* const badge  = row({sign});
    badge->setJustifyContent(brls::JustifyContent::CENTER);
    badge->setBackgroundColor(color.text);
    badge->setHeight(30.0f);
    badge->setMinWidth(30.0f);
    badge->setCornerRadius(15.0f);
    badge->setShrink(0.0f);
    if (key.size() > 1)
        badge->setPadding(0.0f, 12.0f, 0.0f, 12.0f);
    return badge;
}

Screen::Screen() : brls::Box(brls::Axis::COLUMN)
{
    setAlignItems(brls::AlignItems::STRETCH);
    anchor = new brls::Box();
    anchor->setWidth(1.0f);
    anchor->setHeight(0.0f);
    anchor->setFocusable(true);
    anchor->setHideHighlight(true);
    addView(anchor);
    inside = column();
    inside->setGrow(1.0f);
    inside->setHeight(0.0f);
    addView(inside);
}

void Screen::clear()
{
    setBackgroundColor(color.background);
    anchor->setFocusable(true);
    brls::Application::giveFocus(anchor);
    inside->clearViews();
}

void Screen::say(const std::string& words) { aside->setText(words); }

static brls::Box* makeFooter()
{
    brls::Box* const line = row();
    line->setHeight(54.0f);
    line->setShrink(0.0f);
    line->setPadding(0.0f, EDGE, 10.0f, EDGE);
    line->setJustifyContent(brls::JustifyContent::FLEX_END);
    return line;
}

void Screen::put(const std::string& title, const std::string& words, brls::View* page,
                 const std::vector<Hint>& hints)
{
    auto* icon = new brls::Image();
    icon->setImageFromRes("img/o2n_icon.png");
    icon->setWidth(38.0f);
    icon->setHeight(38.0f);
    icon->setCornerRadius(9.0f);
    brls::Label* const name = headline(title, 34.0f);
    name->setMarginLeft(16.0f);
    name->setGrow(1.0f);
    aside = text(words, 18.0f, color.secondary);
    aside->setSingleLine(true);
    aside->setShrink(0.0f);
    brls::Box* const top = row({icon, name, aside});
    top->setHeight(76.0f);
    top->setShrink(0.0f);
    top->setPadding(18.0f, EDGE, 0.0f, EDGE);

    brls::Box* const footer = makeFooter();
    for (const Hint& hint : hints)
    {
        brls::Box* const badge = makeKeyBadge(hint.key);
        badge->setMarginLeft(28.0f);
        brls::Label* const does = text(hint.does, 19.0f);
        does->setSingleLine(true);
        does->setMarginLeft(10.0f);
        footer->addView(badge);
        footer->addView(does);
    }

    page->setGrow(1.0f);
    page->setHeight(0.0f);
    for (brls::View* part : std::initializer_list<brls::View*>{top, page, footer})
        inside->addView(part);
    if (brls::View* const first = page->getDefaultFocus())
    {
        brls::Application::giveFocus(first);
        anchor->setFocusable(false);
    }
}
