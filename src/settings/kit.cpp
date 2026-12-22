// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "kit.hpp"

#include <algorithm>
#include <cmath>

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

const brls::ButtonStyle kPrimaryStyle = {
    .shadowType              = brls::ShadowType::NONE,
    .hideHighlightBackground = true,
    .highlightPadding        = "brls/button/primary_highlight_padding",
    .borderThickness         = "o2n/button/border_thickness",
    .enabledBackgroundColor  = "o2n/accent",
    .enabledLabelColor       = "o2n/on_accent",
    .enabledBorderColor      = "o2n/accent",
    .disabledBackgroundColor = "o2n/tonal",
    .disabledLabelColor      = "brls/text_disabled",
    .disabledBorderColor     = "o2n/tonal",
};

const brls::ButtonStyle kPlainStyle = {
    .shadowType              = brls::ShadowType::NONE,
    .hideHighlightBackground = true,
    .highlightPadding        = "brls/button/primary_highlight_padding",
    .borderThickness         = "o2n/button/border_thickness",
    .enabledBackgroundColor  = "o2n/tonal",
    .enabledLabelColor       = "brls/text",
    .enabledBorderColor      = "o2n/tonal",
    .disabledBackgroundColor = "o2n/raised",
    .disabledLabelColor      = "brls/text_disabled",
    .disabledBorderColor     = "o2n/raised",
};

const brls::ButtonStyle kDangerStyle = {
    .shadowType              = brls::ShadowType::NONE,
    .hideHighlightBackground = true,
    .highlightPadding        = "brls/button/primary_highlight_padding",
    .borderThickness         = "o2n/button/border_thickness",
    .enabledBackgroundColor  = "o2n/danger_bg",
    .enabledLabelColor       = "o2n/danger_fg",
    .enabledBorderColor      = "o2n/danger_bg",
    .disabledBackgroundColor = "o2n/raised",
    .disabledLabelColor      = "brls/text_disabled",
    .disabledBorderColor     = "o2n/raised",
};

void populateTheme(brls::Theme& th)
{
    th.addColor("o2n/accent", color::accent());
    th.addColor("o2n/on_accent", nvgRGB(9, 24, 36));
    th.addColor("o2n/raised", color::raised());
    th.addColor("o2n/tonal", nvgRGB(38, 49, 64));
    th.addColor("o2n/stroke", color::stroke());
    th.addColor("o2n/danger", nvgRGBA(248, 113, 113, 220));
    th.addColor("o2n/danger_bg", nvgRGBA(248, 113, 113, 42));
    th.addColor("o2n/danger_fg", color::bad());

    th.addColor("brls/clear", color::background());
    th.addColor("brls/background", color::card());
    th.addColor("brls/text", color::text());
    th.addColor("brls/text_disabled", nvgRGBA(237, 241, 245, 80));
    th.addColor("brls/backdrop", nvgRGBA(0, 0, 0, 190));
    th.addColor("brls/accent", color::accent());
    th.addColor("brls/click_pulse", nvgRGBA(56, 189, 248, 40));
    th.addColor("brls/highlight/background", color::raised());
    th.addColor("brls/highlight/color1", color::accent());
    th.addColor("brls/highlight/color2", nvgRGB(125, 211, 252));
    th.addColor("brls/applet_frame/separator", color::stroke());
    th.addColor("brls/sidebar/background", nvgRGB(13, 17, 22));
    th.addColor("brls/sidebar/active_item", color::accent());
    th.addColor("brls/sidebar/separator", color::stroke());
    th.addColor("brls/header/border", color::stroke());
    th.addColor("brls/header/rectangle", color::accent());
    th.addColor("brls/header/subtitle", color::secondary());
    th.addColor("brls/button/primary_enabled_background", color::accent());
    th.addColor("brls/button/primary_enabled_text", nvgRGB(9, 24, 36));
    th.addColor("brls/button/default_enabled_background", color::raised());
    th.addColor("brls/button/default_enabled_text", color::text());
    th.addColor("brls/button/enabled_border_color", color::stroke());
    th.addColor("brls/list/listItem_value_color", color::accent());
    th.addColor("brls/spinner/bar_color", color::accent());
}

} // namespace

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

    populateTheme(brls::Theme::getDarkTheme());
    populateTheme(brls::Theme::getLightTheme());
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
    auto* lbl = new brls::Label();
    lbl->setText(value);
    lbl->setFontSize(size);
    lbl->setTextColor(color::secondary());
    lbl->setIsWrapping(true);
    return lbl;
}

brls::Box* card()
{
    auto* box = column();
    box->setBackgroundColor(color::card());
    box->setCornerRadius(14.0f);
    box->setBorderColor(color::stroke());
    box->setBorderThickness(1.0f);
    box->setPadding(18.0f, INSET, 18.0f, INSET);
    return box;
}

brls::Box* pill(const std::string& value, NVGcolor c)
{
    auto* box = row();
    box->setBackgroundColor(withAlpha(c, 0.16f));
    box->setBorderColor(c);
    box->setBorderThickness(1.5f);
    box->setCornerRadius(13.0f);
    box->setPadding(4.0f, 12.0f, 4.0f, 12.0f);
    box->addView(text(value, 15.0f, c));
    return box;
}

void setPill(brls::Box* p, const std::string& value, NVGcolor c)
{
    p->setBackgroundColor(withAlpha(c, 0.16f));
    p->setBorderColor(c);
    if (!p->getChildren().empty())
    {
        if (auto* lbl = dynamic_cast<brls::Label*>(p->getChildren()[0]))
        {
            lbl->setText(value);
            lbl->setTextColor(c);
        }
    }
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
    switch (kind)
    {
    case ButtonKind::Primary:
        btn->setStyle(&kPrimaryStyle);
        break;
    case ButtonKind::Plain:
        btn->setStyle(&kPlainStyle);
        break;
    case ButtonKind::Danger:
        btn->setStyle(&kDangerStyle);
        break;
    }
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
    setScrollingBehavior(brls::ScrollingBehavior::CENTERED);
    setFocusable(true);
    setHideHighlight(true);
    setHideClickAnimation(true);

    // Hidden from the hints, and repeating while the direction is held.
    registerAction(
        "", brls::BUTTON_NAV_UP,
        [this](brls::View*) { return handleVertical(brls::FocusDirection::UP); }, true, true);
    registerAction(
        "", brls::BUTTON_NAV_DOWN,
        [this](brls::View*) { return handleVertical(brls::FocusDirection::DOWN); }, true, true);
}

brls::View* Page::getDefaultFocus()
{
    if (content)
    {
        if (brls::View* inner = content->getDefaultFocus())
            return inner;
        if (content->getHeight() > getVisibleFrame().getHeight() + 1.0f)
            return this;
    }
    return nullptr;
}

brls::View* Page::getNextFocus(brls::FocusDirection direction, brls::View* currentView)
{
    bool vertical = (direction == brls::FocusDirection::UP || direction == brls::FocusDirection::DOWN);
    if (probingEdge && vertical && (currentView == this || currentView == content))
    {
        hitEdge = true;
        return nullptr;
    }

    if (vertical && currentView == content)
        return brls::Box::getNextFocus(direction, currentView);

    if (currentView == this)
    {
        if (brls::Box* p = getParent())
            return p->getNextFocus(direction, this);
        return nullptr;
    }

    return brls::ScrollingFrame::getNextFocus(direction, currentView);
}

bool Page::handleVertical(brls::FocusDirection direction)
{
    brls::View* focused = brls::Application::getCurrentFocus();
    if (!focused)
        return false;

    bool goingDown    = (direction == brls::FocusDirection::DOWN);
    brls::Rect vis    = getFrame(); // on the screen, as the row's (getVisibleFrame counts from the content's top)
    brls::Rect bounds = focused->getFrame();
    bool onScreen     = goingDown ? (bounds.getMinY() < vis.getMaxY())
                                  : (bounds.getMaxY() > vis.getMinY());

    if (focused != this && onScreen)
    {
        probingEdge = true;
        hitEdge     = false;
        brls::View* next = focused->getNextFocus(direction, focused);
        probingEdge = false;
        if (next && !hitEdge)
            return false;
    }

    return stepScroll(goingDown ? 1 : -1);
}

bool Page::stepScroll(int sign)
{
    if (!content)
        return false;
    float visibleH = getVisibleFrame().getHeight();
    float maxOff   = std::max(0.0f, content->getHeight() - visibleH);
    float curOff   = getContentOffsetY();
    float nextOff  = std::clamp(curOff + sign * (visibleH / 3.0f), 0.0f, maxOff);
    if (std::fabs(nextOff - curOff) < 0.5f)
        return false;
    setContentOffsetY(nextOff, true);
    return true;
}

void addSetting(brls::Box* box, Setting& s)
{
    auto* wrap = column();
    wrap->setLineColor(color::stroke());
    wrap->setLineBottom(1.0f);

    s.cell->setLineBottom(0.0f);
    s.cell->setHeight(64.0f);
    wrap->addView(s.cell);

    s.noteLabel = note("");
    s.noteLabel->setMarginLeft(INSET);
    s.noteLabel->setMarginRight(INSET);
    s.noteLabel->setMarginTop(8.0f);
    s.noteLabel->setMarginBottom(16.0f);
    s.noteLabel->setLineHeight(1.35f);
    wrap->addView(s.noteLabel);

    box->addView(wrap);
}

void setNote(Setting& s, const std::string& value, NVGcolor c)
{
    if (!s.noteLabel)
        return;
    s.noteLabel->setText(value);
    s.noteLabel->setTextColor(c);
    s.noteLabel->setVisibility(value.empty() ? brls::Visibility::GONE : brls::Visibility::VISIBLE);
}

void toast(const std::string& message)
{
    brls::Application::notify(message);
}

void alert(const std::string& title, const std::string& message)
{
    std::string body = title.empty() ? message : (title + "\n\n" + message);
    auto* dlg        = new brls::Dialog(body);
    dlg->addButton("OK", [] {});
    dlg->open();
}

void confirm(const std::string& message, const std::string& yes, std::function<void()> onYes,
             bool /*destructive*/)
{
    auto* dlg = new brls::Dialog(message);
    dlg->addButton("Cancel", [] {});
    dlg->addButton(yes, [onYes] {
        if (onYes)
            onYes();
    });
    dlg->open();
}

} // namespace o2n::ui
