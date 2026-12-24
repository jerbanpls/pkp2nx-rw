// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "kit.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>
#include <utility>

namespace o2n::ui
{
namespace color
{
NVGcolor background()
{
    return nvgRGB(17, 21, 27);
}
NVGcolor card()
{
    return nvgRGB(24, 30, 38);
}
NVGcolor raised()
{
    return nvgRGB(32, 40, 52);
}
NVGcolor stroke()
{
    return nvgRGB(39, 49, 63);
}
NVGcolor text()
{
    return nvgRGB(237, 241, 245);
}
NVGcolor secondary()
{
    return nvgRGBA(237, 241, 245, 165);
}
NVGcolor accent()
{
    return nvgRGB(56, 189, 248);
}
NVGcolor good()
{
    return nvgRGB(52, 211, 153);
}
NVGcolor warn()
{
    return nvgRGB(251, 191, 36);
}
NVGcolor bad()
{
    return nvgRGB(248, 113, 113);
}
} // namespace color

namespace
{

NVGcolor withAlpha(NVGcolor c, float a)
{
    c.a = a;
    return c;
}

// A flat button of one fill. The ones that cannot be pressed share the label's grey.
brls::ButtonStyle flatStyle(const char* fill, const char* label, const char* dimmed)
{
    return {
        .shadowType              = brls::ShadowType::NONE,
        .hideHighlightBackground = true,
        .highlightPadding        = "brls/button/primary_highlight_padding",
        .borderThickness         = "o2n/button/border_thickness",
        .enabledBackgroundColor  = fill,
        .enabledLabelColor       = label,
        .enabledBorderColor      = fill,
        .disabledBackgroundColor = dimmed,
        .disabledLabelColor      = "brls/text_disabled",
        .disabledBorderColor     = dimmed,
    };
}

// In the order of ButtonKind.
const brls::ButtonStyle STYLES[] = {
    flatStyle("o2n/accent", "o2n/on_accent", "o2n/tonal"),
    flatStyle("o2n/tonal", "brls/text", "o2n/raised"),
    flatStyle("o2n/danger_bg", "o2n/danger_fg", "o2n/raised"),
};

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
    {"o2n/accent", color::accent()},
    {"o2n/on_accent", nvgRGB(9, 24, 36)},
    {"o2n/raised", color::raised()},
    {"o2n/tonal", nvgRGB(38, 49, 64)},
    {"o2n/stroke", color::stroke()},
    {"o2n/danger", nvgRGBA(248, 113, 113, 220)},
    {"o2n/danger_bg", nvgRGBA(248, 113, 113, 42)},
    {"o2n/danger_fg", color::bad()},
    {"brls/clear", color::background()},
    {"brls/background", color::card()},
    {"brls/text", color::text()},
    {"brls/text_disabled", nvgRGBA(237, 241, 245, 80)},
    {"brls/backdrop", nvgRGBA(0, 0, 0, 190)},
    {"brls/accent", color::accent()},
    {"brls/click_pulse", nvgRGBA(56, 189, 248, 40)},
    {"brls/highlight/background", color::raised()},
    {"brls/highlight/color1", color::accent()},
    {"brls/highlight/color2", nvgRGB(125, 211, 252)},
    {"brls/applet_frame/separator", color::stroke()},
    {"brls/sidebar/background", nvgRGB(13, 17, 22)},
    {"brls/sidebar/active_item", color::accent()},
    {"brls/sidebar/separator", color::stroke()},
    {"brls/header/border", color::stroke()},
    {"brls/header/rectangle", color::accent()},
    {"brls/header/subtitle", color::secondary()},
    {"brls/button/primary_enabled_background", color::accent()},
    {"brls/button/primary_enabled_text", nvgRGB(9, 24, 36)},
    {"brls/button/default_enabled_background", color::raised()},
    {"brls/button/default_enabled_text", color::text()},
    {"brls/button/enabled_border_color", color::stroke()},
    {"brls/list/listItem_value_color", color::accent()},
    {"brls/spinner/bar_color", color::accent()},
};

} // namespace

void readArguments(int argc, char* argv[])
{
    const std::string_view more = "-d";
    if (std::find(argv, argv + argc, more) != argv + argc)
        brls::Logger::setLogLevel(brls::LogLevel::LOG_DEBUG);
}

bool openWindow(const std::string& locale)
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

void applyStyle()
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

brls::Box* column()
{
    auto* box = new brls::Box(brls::Axis::COLUMN);
    box->setAlignItems(brls::AlignItems::STRETCH);
    return box;
}

brls::Box* row()
{
    auto* box = new brls::Box(brls::Axis::ROW);
    box->setAlignItems(brls::AlignItems::CENTER);
    return box;
}

brls::Label* text(const std::string& value, float size, NVGcolor c)
{
    auto* lbl = new brls::Label();
    lbl->setText(value);
    lbl->setFontSize(size);
    lbl->setTextColor(c);
    return lbl;
}

brls::Label* note(const std::string& value, float size)
{
    auto* lbl = text(value, size, color::secondary());
    lbl->setIsWrapping(true);
    return lbl;
}

brls::Box* card()
{
    auto* box = framed(column(), 14.0f, color::card(), color::stroke(), 1.0f);
    box->setPadding(18.0f, INSET, 18.0f, INSET);
    return box;
}

brls::Box* pill(const std::string& value, NVGcolor c)
{
    auto* box = framed(row(), 13.0f, withAlpha(c, 0.16f), c, 1.5f);
    box->setPadding(4.0f, 12.0f, 4.0f, 12.0f);
    box->addView(text(value, 15.0f, c));
    return box;
}

brls::Header* section(const std::string& title)
{
    auto* hdr = new brls::Header();
    hdr->setTitle(title);
    hdr->setMarginTop(28.0f);
    return hdr;
}

brls::Button* button(const std::string& label, ButtonKind kind, std::function<void()> onClick)
{
    auto* btn = new brls::Button();
    btn->setText(label);
    btn->setHeight(48.0f);
    btn->setStyle(&STYLES[static_cast<int>(kind)]);
    btn->registerClickAction([onClick](brls::View*) {
        if (onClick)
            onClick();
        return true;
    });
    return btn;
}

Page::Page()
{
    content = column();
    content->setPadding(24.0f, SIDE, 40.0f, SIDE);
    setContentView(content);

    // The page itself can take the focus, for one with nothing to select; it is not seen.
    setFocusable(true);
    setHideClickAnimation(true);
    setHideHighlight(true);
    setScrollingBehavior(brls::ScrollingBehavior::CENTERED);

    // Up and down scroll: no hints for them, and they repeat while held.
    const auto onVertical = [this](brls::ControllerButton pressed, brls::FocusDirection towards) {
        registerAction(
            "", pressed, [this, towards](brls::View*) { return handleVertical(towards); }, true,
            true);
    };
    onVertical(brls::BUTTON_NAV_UP, brls::FocusDirection::UP);
    onVertical(brls::BUTTON_NAV_DOWN, brls::FocusDirection::DOWN);
}

brls::View* Page::getDefaultFocus()
{
    if (brls::View* inner = content->getDefaultFocus())
        return inner;
    // Nothing to select: the page itself, so that it can be scrolled if it is longer than what
    // is seen of it.
    return content->getHeight() > getVisibleFrame().getHeight() + 1.0f ? this : nullptr;
}

brls::View* Page::getNextFocus(brls::FocusDirection direction, brls::View* currentView)
{
    const bool vertical = direction == brls::FocusDirection::UP || direction == brls::FocusDirection::DOWN;
    if (vertical && search != Search::None && (currentView == content || currentView == this))
    {
        search = Search::AtEdge;
        return nullptr;
    }
    // Out of the page: from its content past what a scrolling frame does with that, and from the
    // page, which is no part of itself, straight to what is around it.
    if (vertical && currentView == content)
        return brls::Box::getNextFocus(direction, currentView);
    if (currentView == this)
        return hasParent() ? getParent()->getNextFocus(direction, this) : nullptr;
    return brls::ScrollingFrame::getNextFocus(direction, currentView);
}

bool Page::hasNeighbour(brls::View* view, brls::FocusDirection direction)
{
    search                  = Search::Running;
    const brls::View* found = view->getNextFocus(direction, view);
    return std::exchange(search, Search::None) == Search::Running && found;
}

// True when it scrolled. Else borealis moves the focus, inside the page or out of it.
bool Page::handleVertical(brls::FocusDirection direction)
{
    brls::View* const focused = brls::Application::getCurrentFocus();
    if (!focused)
        return false;
    // A row scrolled out of sight on this side is not gone on from: first it has to come back.
    // Both frames are on the screen; getVisibleFrame counts from the content's top.
    const bool down       = direction == brls::FocusDirection::DOWN;
    const brls::Rect page = getFrame(), row = focused->getFrame();
    const bool inSight    = down ? row.getMinY() < page.getMaxY() : row.getMaxY() > page.getMinY();
    if (focused != this && inSight && hasNeighbour(focused, direction))
        return false;
    return stepScroll(down ? 1 : -1);
}

// By a third of what is seen, up (-1) or down (1). False at the end.
bool Page::stepScroll(int sign)
{
    const float seen = getVisibleFrame().getHeight(), now = getContentOffsetY();
    const float last = std::max(0.0f, content->getHeight() - seen);
    const float next = std::clamp(now + sign * (seen / 3.0f), 0.0f, last);
    if (std::fabs(next - now) < 0.5f)
        return false;
    setContentOffsetY(next, true);
    return true;
}

void addSetting(brls::Box* box, Setting& s)
{
    s.cell->setHeight(64.0f);
    s.cell->setLineBottom(0.0f);

    // The line under a setting goes below its note, not between the two.
    s.noteLabel = note("");
    s.noteLabel->setLineHeight(1.35f);
    s.noteLabel->setMargins(8.0f, INSET, 16.0f, INSET);

    auto* both = column();
    both->setLineBottom(1.0f);
    both->setLineColor(color::stroke());
    both->addView(s.cell);
    both->addView(s.noteLabel);
    box->addView(both);
}

void setNote(Setting& s, const std::string& value, NVGcolor c)
{
    brls::Label* const under = s.noteLabel;
    if (!under)
        return;
    // Nothing to say takes no room either.
    under->setVisibility(value.empty() ? brls::Visibility::GONE : brls::Visibility::VISIBLE);
    under->setTextColor(c);
    under->setText(value);
}

void toast(const std::string& message) { brls::Application::notify(message); }

namespace
{
// A dialog with its first button, which only closes it.
brls::Dialog* dialogWith(const std::string& body, const char* dismiss)
{
    auto* box = new brls::Dialog(body);
    box->addButton(dismiss, [] {});
    return box;
}
} // namespace

void alert(const std::string& title, const std::string& message)
{
    // borealis' dialog has no title of its own.
    dialogWith(title.empty() ? message : title + "\n\n" + message, "OK")->open();
}

void confirm(const std::string& message, const std::string& yes, std::function<void()> onYes)
{
    auto* question = dialogWith(message, "Cancel");
    question->addButton(yes, [onYes] {
        if (onYes)
            onYes();
    });
    question->open();
}

} // namespace o2n::ui
