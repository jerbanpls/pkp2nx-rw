#include "kit.hpp"

#include <algorithm>
#include <cmath>

namespace o2n::ui
{
// Dark slate palette with sky-cyan accent (aligned with the PKP2NX desktop launcher).
namespace color
{
NVGcolor background() { return nvgRGB(17, 21, 27); }
NVGcolor card() { return nvgRGB(24, 30, 38); }
NVGcolor raised() { return nvgRGB(32, 40, 52); }
NVGcolor stroke() { return nvgRGB(39, 49, 63); }
NVGcolor text() { return nvgRGB(237, 241, 245); }
NVGcolor secondary() { return nvgRGBA(237, 241, 245, 165); }
NVGcolor accent() { return nvgRGB(56, 189, 248); }
NVGcolor good() { return nvgRGB(52, 211, 153); }
NVGcolor warn() { return nvgRGB(251, 191, 36); }
NVGcolor bad() { return nvgRGB(248, 113, 113); }
}

namespace
{
const brls::ButtonStyle STYLE_PRIMARY = {
    .shadowType = brls::ShadowType::NONE,
    .hideHighlightBackground = true,
    .highlightPadding = "brls/button/primary_highlight_padding",
    .borderThickness = "o2n/button/border_thickness",
    .enabledBackgroundColor = "o2n/accent",
    .enabledLabelColor = "o2n/on_accent",
    .enabledBorderColor = "o2n/accent",
    .disabledBackgroundColor = "o2n/tonal",
    .disabledLabelColor = "brls/text_disabled",
    .disabledBorderColor = "o2n/tonal",
};
const brls::ButtonStyle STYLE_PLAIN = {
    .shadowType = brls::ShadowType::NONE,
    .hideHighlightBackground = true,
    .highlightPadding = "brls/button/primary_highlight_padding",
    .borderThickness = "o2n/button/border_thickness",
    .enabledBackgroundColor = "o2n/tonal",
    .enabledLabelColor = "brls/text",
    .enabledBorderColor = "o2n/tonal",
    .disabledBackgroundColor = "o2n/raised",
    .disabledLabelColor = "brls/text_disabled",
    .disabledBorderColor = "o2n/raised",
};
const brls::ButtonStyle STYLE_DANGER = {
    .shadowType = brls::ShadowType::NONE,
    .hideHighlightBackground = true,
    .highlightPadding = "brls/button/primary_highlight_padding",
    .borderThickness = "o2n/button/border_thickness",
    .enabledBackgroundColor = "o2n/danger_bg",
    .enabledLabelColor = "o2n/danger_fg",
    .enabledBorderColor = "o2n/danger_bg",
    .disabledBackgroundColor = "o2n/raised",
    .disabledLabelColor = "brls/text_disabled",
    .disabledBorderColor = "o2n/raised",
};
}

void applyStyle()
{
    brls::Style style = brls::getStyle();
    style.addMetric("brls/button/corner_radius", 24);
    style.addMetric("o2n/button/border_thickness", 0);
    style.addMetric("brls/button/text_size", 19);
    style.addMetric("brls/sidebar/item_font_size", 20);
    style.addMetric("brls/sidebar/padding_top", 24);
    // The sidebar's items sit as far from its right edge as from the
    // screen's, and their text lines up with the header's icon.
    style.addMetric("brls/sidebar/padding_left", 45);
    style.addMetric("brls/sidebar/padding_right", 45);
    // Text inside setting rows starts where text inside cards starts.
    style.addMetric("brls/listitem/descriptionIndent", INSET);
    style.addMetric("brls/tab_frame/sidebar_width", 330);
    style.addMetric("brls/tab_frame/content_padding_sides", 0);
    style.addMetric("brls/tab_frame/content_padding_top_bottom", 0);
    style.addMetric("brls/header/font_size", 19);

    NVGcolor accentLight = nvgRGB(125, 211, 252);
    for (brls::Theme* theme : {&brls::Theme::getDarkTheme(), &brls::Theme::getLightTheme()}) {
        theme->addColor("o2n/accent", color::accent());
        theme->addColor("o2n/on_accent", nvgRGB(9, 24, 36));
        theme->addColor("o2n/raised", color::raised());
        theme->addColor("o2n/tonal", nvgRGB(38, 49, 64));
        theme->addColor("o2n/stroke", color::stroke());
        theme->addColor("o2n/danger", nvgRGBA(248, 113, 113, 220));
        theme->addColor("o2n/danger_bg", nvgRGBA(248, 113, 113, 42));
        theme->addColor("o2n/danger_fg", color::bad());

        theme->addColor("brls/clear", color::background());
        theme->addColor("brls/background", color::card()); // dialogs, dropdowns
        theme->addColor("brls/text", color::text());
        theme->addColor("brls/text_disabled", nvgRGBA(237, 241, 245, 80));
        theme->addColor("brls/backdrop", nvgRGBA(0, 0, 0, 190));
        theme->addColor("brls/accent", color::accent());
        theme->addColor("brls/click_pulse", nvgRGBA(56, 189, 248, 40));

        theme->addColor("brls/highlight/background", color::raised());
        theme->addColor("brls/highlight/color1", color::accent());
        theme->addColor("brls/highlight/color2", accentLight);

        theme->addColor("brls/applet_frame/separator", color::stroke());
        theme->addColor("brls/sidebar/background", nvgRGB(13, 17, 22));
        theme->addColor("brls/sidebar/active_item", color::accent());
        theme->addColor("brls/sidebar/separator", color::stroke());
        theme->addColor("brls/header/border", color::stroke());
        theme->addColor("brls/header/rectangle", color::accent());
        theme->addColor("brls/header/subtitle", color::secondary());

        theme->addColor("brls/button/primary_enabled_background", color::accent());
        theme->addColor("brls/button/primary_enabled_text", nvgRGB(9, 24, 36));
        theme->addColor("brls/button/default_enabled_background", color::raised());
        theme->addColor("brls/button/default_enabled_text", color::text());
        theme->addColor("brls/button/enabled_border_color", color::stroke());

        theme->addColor("brls/list/listItem_value_color", color::accent());
        theme->addColor("brls/spinner/bar_color", color::accent());
    }
}

brls::Box* column()
{
    auto b = new brls::Box(brls::Axis::COLUMN);
    b->setAlignItems(brls::AlignItems::STRETCH);
    return b;
}

brls::Box* row()
{
    auto b = new brls::Box(brls::Axis::ROW);
    b->setAlignItems(brls::AlignItems::CENTER);
    return b;
}

brls::Label* text(const std::string& value, float size, NVGcolor c)
{
    auto l = new brls::Label();
    l->setText(value);
    l->setFontSize(size);
    l->setTextColor(c);
    return l;
}

brls::Label* note(const std::string& value, float size)
{
    auto l = text(value, size, color::secondary());
    l->setIsWrapping(true);
    return l;
}

brls::Box* card()
{
    auto b = column();
    b->setBackgroundColor(color::card());
    b->setCornerRadius(14);
    b->setBorderColor(color::stroke());
    b->setBorderThickness(1);
    b->setPadding(18, INSET, 18, INSET);
    return b;
}

brls::Box* pill(const std::string& value, NVGcolor c)
{
    auto b = row();
    NVGcolor fill = c;
    fill.a = 0.16f;
    b->setBackgroundColor(fill);
    b->setBorderColor(c);
    b->setBorderThickness(1.5f);
    b->setCornerRadius(13);
    b->setPadding(4, 12, 4, 12);
    b->addView(text(value, 15, c));
    return b;
}

void setPill(brls::Box* b, const std::string& value, NVGcolor c)
{
    NVGcolor fill = c;
    fill.a = 0.16f;
    b->setBackgroundColor(fill);
    b->setBorderColor(c);
    if (!b->getChildren().empty()) {
        if (auto l = dynamic_cast<brls::Label*>(b->getChildren()[0])) {
            l->setText(value);
            l->setTextColor(c);
        }
    }
}

brls::Header* section(const std::string& title)
{
    auto h = new brls::Header();
    h->setTitle(title);
    h->setMarginTop(28);
    return h;
}

brls::Button* button(const std::string& label, ButtonKind kind, std::function<void()> onClick)
{
    auto b = new brls::Button();
    b->setText(label);
    b->setStyle(kind == ButtonKind::Primary ? &STYLE_PRIMARY
                : kind == ButtonKind::Danger ? &STYLE_DANGER
                                             : &STYLE_PLAIN);
    b->setHeight(48);
    b->registerClickAction([onClick](brls::View*) {
        onClick();
        return true;
    });
    return b;
}

Page::Page()
{
    content = column();
    // A small gap under the tab bar, and the cards centred by SIDE.
    content->setPadding(24, SIDE, 40, SIDE);
    setContentView(content);
    // Every press moves focus and scrolls to it, as in the system settings
    // (NATURAL scrolls only while a direction is held and skips rows that
    // are not fully on screen).
    setScrollingBehavior(brls::ScrollingBehavior::CENTERED);
    // A page with nothing to focus takes the focus itself (getDefaultFocus),
    // without a frame, so that up and down can scroll it.
    setFocusable(true);
    setHideHighlight(true);
    setHideClickAnimation(true);
    registerAction(
        "", brls::BUTTON_NAV_DOWN, [this](brls::View*) { return move(brls::FocusDirection::DOWN); },
        true, true);
    registerAction(
        "", brls::BUTTON_NAV_UP, [this](brls::View*) { return move(brls::FocusDirection::UP); },
        true, true);
}

brls::View* Page::getNextFocus(brls::FocusDirection direction, brls::View* currentView)
{
    bool vertical = direction == brls::FocusDirection::UP || direction == brls::FocusDirection::DOWN;
    if (vertical && (currentView == content || currentView == this)) {
        // Nothing on the page can take the focus further that way.
        if (probing) {
            atEdge = true;
            return nullptr;
        }
        // ScrollingFrame answers the page itself here while it can scroll,
        // which sends the focus back to the page's first view.
        if (currentView == content) {
            return brls::Box::getNextFocus(direction, currentView);
        }
    }
    if (currentView == this) {
        return hasParent() ? getParent()->getNextFocus(direction, this) : nullptr;
    }
    return brls::ScrollingFrame::getNextFocus(direction, currentView);
}

brls::View* Page::getDefaultFocus()
{
    if (brls::View* v = content->getDefaultFocus()) {
        return v;
    }
    return getContentHeight() > getScrollingAreaHeight() + 1 ? this : nullptr;
}

// Runs before borealis navigates (an action on an ancestor of the focus).
// False lets the focus move as usual.
bool Page::move(brls::FocusDirection direction)
{
    brls::View* cur = brls::Application::getCurrentFocus();
    if (!cur) {
        return false;
    }
    bool down = direction == brls::FocusDirection::DOWN;
    float area = getScrollingAreaHeight();
    if (cur != this) {
        // A focused view scrolled out of sight that way is scrolled back to
        // first; else the focus moves if anything on the page can take it.
        brls::Rect f = cur->getFrame();
        float top = getY(), bottom = top + area;
        bool hidden = down ? f.getMinY() >= bottom : f.getMaxY() <= top;
        if (!hidden) {
            probing = true;
            atEdge = false;
            brls::View* next = cur->getNextFocus(direction, cur);
            probing = false;
            if (next && !atEdge) {
                return false;
            }
        }
    }
    return scrollBy(down ? area / 3 : -area / 3);
}

bool Page::scrollBy(float dy)
{
    float max = std::max(0.0f, getContentHeight() - getScrollingAreaHeight());
    float from = getContentOffsetY();
    float to = std::clamp(from + dy, 0.0f, max);
    if (std::fabs(to - from) < 0.5f) {
        return false;
    }
    setContentOffsetY(to, true);
    return true;
}

void addSetting(brls::Box* box, Setting& s)
{
    // The cell and its note in one box, so scrolling to the focused cell
    // also brings its note into view. The line goes under the note, not
    // between the cell and its note.
    // The note starts below the focus frame, which reaches a few pixels past
    // the cell.
    auto pair = column();
    s.cell->setLineBottom(0);
    s.cell->setHeight(64);
    pair->addView(s.cell);
    s.noteLabel = note("");
    s.noteLabel->setMarginLeft(INSET);
    s.noteLabel->setMarginRight(INSET);
    s.noteLabel->setLineHeight(1.35f);
    s.noteLabel->setMarginTop(8);
    s.noteLabel->setMarginBottom(16);
    pair->addView(s.noteLabel);
    pair->setLineBottom(1);
    pair->setLineColor(color::stroke());
    box->addView(pair);
}

void setNote(Setting& s, const std::string& value, NVGcolor c)
{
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
    auto d = new brls::Dialog(title.empty() ? message : title + "\n\n" + message);
    d->addButton("OK", [] {});
    d->open();
}

void confirm(const std::string& message, const std::string& yes, std::function<void()> onYes,
             bool destructive)
{
    auto d = new brls::Dialog(message);
    d->addButton("Cancel", [] {});
    d->addButton(yes, [onYes] { onYes(); });
    (void)destructive;
    d->open();
}
}
