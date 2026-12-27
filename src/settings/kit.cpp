// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "kit.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <utility>
#include <vector>

// The functions of the header are defined by their full name: one that does not match its
// declaration does not compile.
using namespace o2n::ui;

Palette o2n::ui::color;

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

const Palette LIGHT = {
    nvgRGB(217, 234, 232), nvgRGB(238, 247, 246), nvgRGB(255, 255, 255), nvgRGB(222, 237, 235),
    nvgRGB(200, 224, 221), nvgRGB(190, 212, 210),
    nvgRGB(8, 49, 58), nvgRGB(66, 97, 104), nvgRGB(92, 119, 125),
    nvgRGB(255, 107, 74), nvgRGB(255, 130, 101), nvgRGB(43, 13, 5),
    nvgRGB(11, 85, 99), nvgRGB(14, 107, 70), nvgRGB(138, 84, 0), nvgRGB(179, 38, 30),
    {nvgRGB(11, 85, 99), nvgRGB(255, 255, 255), nvgRGB(201, 230, 229)},
    {nvgRGB(138, 214, 202), nvgRGB(6, 40, 47), nvgRGB(6, 40, 47)},
    {nvgRGB(255, 201, 187), nvgRGB(58, 18, 11), nvgRGB(58, 18, 11)},
    {nvgRGB(211, 231, 229), nvgRGB(8, 49, 58), nvgRGB(8, 49, 58)},
    {nvgRGB(255, 255, 255), nvgRGB(8, 49, 58), nvgRGB(66, 97, 104)},
};
const Palette DARK = {
    nvgRGB(5, 24, 29), nvgRGB(7, 31, 37), nvgRGB(15, 49, 58), nvgRGB(24, 67, 80),
    nvgRGB(33, 84, 98), nvgRGB(39, 80, 91),
    nvgRGB(234, 247, 246), nvgRGB(166, 196, 200), nvgRGB(128, 160, 165),
    nvgRGB(255, 124, 94), nvgRGB(255, 148, 122), nvgRGB(43, 13, 5),
    nvgRGB(127, 224, 210), nvgRGB(110, 220, 160), nvgRGB(255, 200, 87), nvgRGB(255, 157, 146),
    {nvgRGB(15, 86, 102), nvgRGB(255, 255, 255), nvgRGB(185, 220, 221)},
    {nvgRGB(95, 184, 172), nvgRGB(6, 32, 31), nvgRGB(6, 32, 31)},
    {nvgRGB(122, 52, 38), nvgRGB(255, 255, 255), nvgRGB(255, 226, 219)},
    {nvgRGB(20, 58, 68), nvgRGB(234, 247, 246), nvgRGB(190, 215, 217)},
    {nvgRGB(15, 49, 58), nvgRGB(234, 247, 246), nvgRGB(166, 196, 200)},
};

NVGcolor thin(NVGcolor c, float opacity)
{
    c.a *= opacity;
    return c;
}

// Every color that is not borealis' own, by the name it has in the theme.
std::vector<std::pair<const char*, NVGcolor>> themeOf(const Palette& p)
{
    return {
        {"o2n/accent", p.action},
        {"o2n/on_accent", p.onAction},
        {"o2n/raised", p.raised},
        {"o2n/tonal", p.lit},
        {"o2n/stroke", p.stroke},
        {"o2n/danger", thin(p.bad, 0.86f)},
        {"o2n/danger_bg", thin(p.bad, 0.16f)},
        {"o2n/danger_fg", p.bad},
        {"brls/clear", p.background},
        {"brls/background", p.card},
        {"brls/text", p.text},
        {"brls/text_disabled", thin(p.text, 0.4f)},
        {"brls/backdrop", nvgRGBA(0, 0, 0, 170)},
        {"brls/accent", p.accent},
        {"brls/click_pulse", thin(p.accent, 0.16f)},
        {"brls/highlight/background", p.raised},
        {"brls/highlight/color1", p.accent},
        {"brls/highlight/color2", p.text},
        {"brls/applet_frame/separator", p.stroke},
        {"brls/sidebar/background", p.bar},
        {"brls/sidebar/active_item", p.accent},
        {"brls/sidebar/separator", p.stroke},
        {"brls/header/border", p.stroke},
        {"brls/header/rectangle", p.accent},
        {"brls/header/subtitle", p.secondary},
        {"brls/button/primary_enabled_background", p.action},
        {"brls/button/primary_enabled_text", p.onAction},
        {"brls/button/default_enabled_background", p.raised},
        {"brls/button/default_enabled_text", p.text},
        {"brls/button/enabled_border_color", p.stroke},
        {"brls/list/listItem_value_color", p.accent},
        {"brls/spinner/bar_color", p.accent},
    };
}

#if defined(__linux__) && !defined(__ANDROID__)
// Whether the desktop asks for dark; borealis does not know it here. The portal answers
// "(<<uint32 1>>,)" for dark, 2 for light and 0 for no wish. Without an answer it is light, as
// with borealis on the other systems.
bool desktopIsDark()
{
    FILE* answer = popen("timeout 2 gdbus call --session --timeout 1 "
                         "--dest org.freedesktop.portal.Desktop "
                         "--object-path /org/freedesktop/portal/desktop "
                         "--method org.freedesktop.portal.Settings.Read "
                         "org.freedesktop.appearance color-scheme 2>/dev/null", "r");
    if (!answer)
        return false;
    char line[128] = "";
    const bool said = fgets(line, sizeof(line), answer) != nullptr;
    pclose(answer);
    return said && std::strstr(line, "uint32 1");
}
#endif

bool systemIsDark()
{
#if defined(__linux__) && !defined(__ANDROID__)
    if (!std::getenv("BOREALIS_THEME"))
        return desktopIsDark();
#endif
    return brls::Application::getThemeVariant() == brls::ThemeVariant::DARK;
}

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
        brls::Logger::error("PKP2NX cannot open its window: borealis did not start");
        return false;
    }
    brls::Application::createWindow("PKP2NX");
    return true;
}

Look o2n::ui::lookFrom(const std::string& word)
{
    return word == "light" ? Look::Light : word == "dark" ? Look::Dark : Look::System;
}

void o2n::ui::applyStyle(Look look)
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

    // Asked before the first choice is put in place: some systems tell only that one afterwards.
    static const bool systemDark = systemIsDark();
    const bool dark              = look == Look::System ? systemDark : look == Look::Dark;
    color           = dark ? DARK : LIGHT;
    // Both of borealis' themes get it, as other parts of borealis ask for the one in use.
    for (brls::Theme theme : {brls::Theme::getDarkTheme(), brls::Theme::getLightTheme()})
        for (const auto& [name, value] : themeOf(color))
            theme.addColor(name, value);
    brls::Application::getPlatform()->setThemeVariant(dark ? brls::ThemeVariant::DARK
                                                           : brls::ThemeVariant::LIGHT);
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

namespace
{
// Drawn twice, a little apart.
class Headline : public brls::Label
{
  public:
    void draw(NVGcontext* vg, float x, float y, float w, float h, brls::Style style,
              brls::FrameContext* ctx) override
    {
        brls::Label::draw(vg, x, y, w, h, style, ctx);
        brls::Label::draw(vg, x + getFontSize() / 45.0f, y, w, h, style, ctx);
    }
};
} // namespace

brls::Label* o2n::ui::headline(const std::string& words, float size, const NVGcolor& ink)
{
    auto* label = new Headline();
    label->setFontSize(size);
    label->setTextColor(ink);
    label->setText(words);
    label->setSingleLine(true);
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
    // The selected view is kept in the middle. The other way of borealis scrolls by itself, against
    // goVertically. A page with nothing to select takes the focus itself, unseen, to be scrolled:
    // every scrolling frame can.
    setScrollingBehavior(brls::ScrollingBehavior::CENTERED);
    setContentView(content);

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
    remark->setMargins(12.0f, INSET, 16.0f, INSET); // the frame of a chosen cell needs room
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
// Opens a dialog with one button or two.
brls::Dialog* ask(const std::string& body, const char* dismiss, const std::string& yes = "",
         std::function<void()> onYes = nullptr, std::function<void()> onDismiss = [] {})
{
    auto* dialog = new brls::Dialog(body);
    dialog->addButton(dismiss, std::move(onDismiss));
    if (!yes.empty())
        dialog->addButton(yes, onYes ? onYes : [] {});
    dialog->open();
    return dialog;
}
} // namespace

void o2n::ui::alert(const std::string& title, const std::string& message, std::function<void()> then)
{
    // borealis' dialog has no title of its own.
    const std::string body = title.empty() ? message : title + "\n\n" + message;
    if (then)
        ask(body, "OK", "", nullptr, std::move(then))->setCancelable(false);
    else
        ask(body, "OK");
}

void o2n::ui::confirm(const std::string& message, const std::string& yes,
                      std::function<void()> onYes)
{
    ask(message, "Cancel", yes, std::move(onYes));
}

void o2n::ui::decide(const std::string& message, const std::string& no, std::function<void()> onNo,
                     const std::string& yes, std::function<void()> onYes)
{
    ask(message, no.c_str(), yes, std::move(onYes), std::move(onNo));
}

void o2n::ui::toast(const std::string& message) { brls::Application::notify(message); }

void o2n::ui::stayAwake(bool on)
{
    static int working = 0;
    working += on ? 1 : -1;
    brls::Application::getPlatform()->disableScreenDimming(working > 0);
}
