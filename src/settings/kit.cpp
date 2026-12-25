// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "kit.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>
#include <utility>

// The functions of the header are defined by their full name: one that does not match its
// declaration does not compile.
using namespace o2n::ui;

namespace
{

// A flat button of one fill. The ones that cannot be pressed share the label's grey.
brls::ButtonStyle flatStyle(const char* fill, const char* label, const char* dimmed)
{
    // The highlight is that of borealis' main button.
    brls::ButtonStyle style = brls::BUTTONSTYLE_PRIMARY;
    style.shadowType        = brls::ShadowType::NONE;
    style.borderThickness   = "o2n/button/border_thickness";

    style.enabledBackgroundColor = style.enabledBorderColor = fill;
    style.enabledLabelColor                                 = label;

    style.disabledBackgroundColor = style.disabledBorderColor = dimmed;
    style.disabledLabelColor                                  = "brls/text_disabled";
    return style;
}

// In the order of ButtonKind. borealis keeps pointers to them.
const brls::ButtonStyle STYLES[] = {
    flatStyle("o2n/accent", "o2n/on_accent", "o2n/tonal"),
    flatStyle("o2n/tonal", "brls/text", "o2n/raised"),
    flatStyle("o2n/danger_bg", "o2n/danger_fg", "o2n/raised"),
};

// A box along this axis with these views in it.
brls::Box* boxOf(brls::Axis axis, brls::AlignItems across, Views inside)
{
    auto* box = new brls::Box(axis);
    box->setAlignItems(across);
    for (brls::View* view : inside)
        box->addView(view);
    return box;
}

// Gives a box a surface with a line around it.
brls::Box* framed(brls::Box* box, float radius, NVGcolor surface, NVGcolor line, float thickness)
{
    box->setCornerRadius(radius);
    box->setBackgroundColor(surface);
    box->setBorderColor(line);
    box->setBorderThickness(thickness);
    return box;
}

// Every colour that is not borealis' own, by the name it has in the theme.
const std::pair<const char*, NVGcolor> PALETTE[] = {
    {"o2n/accent", color.accent},
    {"o2n/on_accent", nvgRGB(9, 24, 36)},
    {"o2n/raised", color.raised},
    {"o2n/tonal", nvgRGB(38, 49, 64)},
    {"o2n/stroke", color.stroke},
    {"o2n/danger", nvgRGBA(248, 113, 113, 220)},
    {"o2n/danger_bg", nvgRGBA(248, 113, 113, 42)},
    {"o2n/danger_fg", color.bad},
    {"brls/clear", color.background},
    {"brls/background", color.card},
    {"brls/text", color.text},
    {"brls/text_disabled", nvgRGBA(237, 241, 245, 80)},
    {"brls/backdrop", nvgRGBA(0, 0, 0, 190)},
    {"brls/accent", color.accent},
    {"brls/click_pulse", nvgRGBA(56, 189, 248, 40)},
    {"brls/highlight/background", color.raised},
    {"brls/highlight/color1", color.accent},
    {"brls/highlight/color2", nvgRGB(125, 211, 252)},
    {"brls/applet_frame/separator", color.stroke},
    {"brls/sidebar/background", nvgRGB(13, 17, 22)},
    {"brls/sidebar/active_item", color.accent},
    {"brls/sidebar/separator", color.stroke},
    {"brls/header/border", color.stroke},
    {"brls/header/rectangle", color.accent},
    {"brls/header/subtitle", color.secondary},
    {"brls/button/primary_enabled_background", color.accent},
    {"brls/button/primary_enabled_text", nvgRGB(9, 24, 36)},
    {"brls/button/default_enabled_background", color.raised},
    {"brls/button/default_enabled_text", color.text},
    {"brls/button/enabled_border_color", color.stroke},
    {"brls/list/listItem_value_color", color.accent},
    {"brls/spinner/bar_color", color.accent},
};

} // namespace

void o2n::ui::readArguments(int argc, char* argv[])
{
    const std::string_view more = "-d";
    if (std::find(argv, argv + argc, more) != argv + argc)
        brls::Logger::setLogLevel(brls::LogLevel::LOG_DEBUG);
}

bool o2n::ui::openWindow(const std::string& locale)
{
    brls::Platform::APP_LOCALE_DEFAULT = locale;
    if (!brls::Application::init())
    {
        brls::Logger::error("borealis did not start");
        return false;
    }
    brls::Application::createWindow("PKP2NX");
    return true;
}

void o2n::ui::applyStyle()
{
    brls::Style st = brls::getStyle();
    st.addMetric("brls/button/corner_radius", 24.0f);
    st.addMetric("o2n/button/border_thickness", 0.0f);
    st.addMetric("brls/button/text_size", 19.0f);
    st.addMetric("brls/sidebar/item_font_size", 20.0f);
    st.addMetric("brls/sidebar/padding_top", 24.0f);
    st.addMetric("brls/sidebar/padding_left", 45.0f);
    st.addMetric("brls/sidebar/padding_right", 45.0f);
    st.addMetric("brls/listitem/descriptionIndent", INSET);
    st.addMetric("brls/tab_frame/sidebar_width", 330.0f);
    st.addMetric("brls/tab_frame/content_padding_sides", 0.0f);
    st.addMetric("brls/tab_frame/content_padding_top_bottom", 0.0f);
    st.addMetric("brls/header/font_size", 19.0f);

    for (brls::Theme theme : {brls::Theme::getDarkTheme(), brls::Theme::getLightTheme()})
        for (const auto& [name, value] : PALETTE)
            theme.addColor(name, value);
    brls::Application::getPlatform()->setThemeVariant(brls::ThemeVariant::DARK);
}

brls::Box* o2n::ui::column(Views inside)
{
    return boxOf(brls::Axis::COLUMN, brls::AlignItems::STRETCH, inside);
}

brls::Box* o2n::ui::row(Views inside)
{
    return boxOf(brls::Axis::ROW, brls::AlignItems::CENTER, inside);
}

brls::Box* o2n::ui::card(Views inside)
{
    brls::Box* box = framed(column(inside), 14.0f, color.card, color.stroke, 1.0f);
    box->setPadding(18.0f, INSET, 18.0f, INSET);
    return box;
}

brls::Label* o2n::ui::text(const std::string& words, float size, const NVGcolor& ink)
{
    auto* label = new brls::Label();
    label->setFontSize(size);
    label->setTextColor(ink);
    label->setText(words);
    return label;
}

brls::Label* o2n::ui::note(const std::string& words, float size)
{
    brls::Label* label = text(words, size, color.secondary);
    label->setIsWrapping(true);
    return label;
}

brls::Header* o2n::ui::section(const std::string& title)
{
    auto* header = spaced(28.0f, new brls::Header());
    header->setTitle(title);
    return header;
}

brls::Box* o2n::ui::pill(const std::string& words, const NVGcolor& ink)
{
    NVGcolor tint = ink;
    tint.a        = 0.16f;

    brls::Box* box = framed(row({text(words, 15.0f, ink)}), 13.0f, tint, ink, 1.5f);
    box->setPadding(4.0f, 12.0f, 4.0f, 12.0f);
    return box;
}

brls::Button* o2n::ui::button(const std::string& label, ButtonKind kind,
                              std::function<void()> onClick, float width)
{
    auto* made = new brls::Button();
    made->setStyle(&STYLES[static_cast<int>(kind)]);
    made->setText(label);
    made->setHeight(48.0f);
    if (width != brls::View::AUTO)
        made->setWidth(width);
    made->registerClickAction([onClick](brls::View*) {
        if (onClick)
            onClick();
        return true;
    });
    return made;
}

Page::Page()
{
    content->setPadding(24.0f, SIDE, 40.0f, SIDE);
    setContentView(content);

    // borealis lets a scrolling frame take the focus itself, which a page with nothing to select
    // needs to be scrolled. It is not seen.
    setHideHighlight(true);
    setScrollingBehavior(brls::ScrollingBehavior::CENTERED);

    // No hints for these two, and they repeat while held.
    for (const bool down : {false, true})
        registerAction(
            "", down ? brls::BUTTON_NAV_DOWN : brls::BUTTON_NAV_UP,
            [this, down](brls::View*) { return goVertically(down); }, true, true);
}

void Page::add(Views views)
{
    for (brls::View* view : views)
        content->addView(view);
}

brls::View* Page::getDefaultFocus()
{
    if (brls::View* inner = content->getDefaultFocus())
        return inner;
    // Nothing to select: the page itself, so that it can be scrolled if it is longer than what
    // is seen of it.
    return content->getHeight() > getVisibleFrame().getHeight() + 1.0f ? this : nullptr;
}

// Where the focus goes when nothing in the content is left on that side.
brls::View* Page::getNextFocus(brls::FocusDirection towards, brls::View* from)
{
    // The page is no part of itself: with the focus on it, what is around it is asked.
    if (from == this)
        return getParent()->getNextFocus(towards, this);
    // A scrolling frame would first take the focus itself to scroll on. That is done in
    // goVertically, so here it is a plain box.
    return Box::getNextFocus(towards, from);
}

// Whether up or down leads from here to another view of the content. borealis would go on
// asking outside the page.
bool Page::hasNeighbour(brls::View* from, bool down)
{
    for (brls::View* at = from; at && at != content && at != this; at = at->getParent())
    {
        brls::Box* const around = at->getParent();
        if (!around || around->getAxis() != brls::Axis::COLUMN)
            continue;
        const auto& all    = around->getChildren();
        const auto here    = std::find(all.begin(), all.end(), at);
        const auto selects = [](brls::View* other) { return other->getDefaultFocus() != nullptr; };
        if (down ? std::any_of(std::next(here), all.end(), selects)
                 : std::any_of(all.begin(), here, selects))
            return true;
    }
    return false;
}

// True when it scrolled. Else borealis moves the focus, inside the page or out of it.
bool Page::goVertically(bool down)
{
    brls::View* const focused = brls::Application::getCurrentFocus();
    if (!focused)
        return false;
    // A row scrolled out of sight on this side is not gone on from: first it has to come back.
    // Both frames are on the screen; getVisibleFrame counts from the content's top. The page
    // itself with the focus has no neighbour, and scrolls.
    const brls::Rect page = getFrame(), row = focused->getFrame();
    const bool inSight    = down ? row.getMinY() < page.getMaxY() : row.getMaxY() > page.getMinY();
    if (inSight && hasNeighbour(focused, down))
        return false;
    return scroll(down);
}

// By a third of what is seen. False at the end.
bool Page::scroll(bool down)
{
    const float seen = getVisibleFrame().getHeight(), now = getContentOffsetY();
    const float last = std::max(0.0f, content->getHeight() - seen);
    const float step = seen / 3.0f;
    const float next = std::clamp(down ? now + step : now - step, 0.0f, last);
    if (std::fabs(next - now) < 0.5f)
        return false;
    setContentOffsetY(next, true);
    return true;
}

Setting::Setting(brls::DetailCell* cell) : brls::Box(brls::Axis::COLUMN), remark(note(""))
{
    setAlignItems(brls::AlignItems::STRETCH);
    // The line goes below the note, not between the two.
    setLineBottom(1.0f);
    setLineColor(color.stroke);

    cell->setHeight(64.0f);
    cell->setLineBottom(0.0f);
    addView(cell);

    remark->setLineHeight(1.35f);
    remark->setMargins(8.0f, INSET, 16.0f, INSET);
    addView(remark);
}

void Setting::say(const std::string& words, const NVGcolor& ink)
{
    remark->setVisibility(words.empty() ? brls::Visibility::GONE : brls::Visibility::VISIBLE);
    remark->setTextColor(ink);
    remark->setText(words);
}

namespace
{
// Opens a dialog. Its first button only closes it; the second one, if there is any, also acts.
void ask(const std::string& body, const char* dismiss, const std::string& yes = "",
         std::function<void()> onYes = nullptr)
{
    auto* dialog = new brls::Dialog(body);
    dialog->addButton(dismiss, [] {});
    if (!yes.empty())
        dialog->addButton(yes, onYes ? onYes : [] {});
    dialog->open();
}
} // namespace

void o2n::ui::alert(const std::string& title, const std::string& message)
{
    // borealis' dialog has no title of its own.
    ask(title.empty() ? message : title + "\n\n" + message, "OK");
}

void o2n::ui::confirm(const std::string& message, const std::string& yes,
                      std::function<void()> onYes)
{
    ask(message, "Cancel", yes, std::move(onYes));
}

void o2n::ui::toast(const std::string& message) { brls::Application::notify(message); }
