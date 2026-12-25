// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

// Draws the notifications straight with nanovg: no child views, only a list of
// texts with their arrival times. Each card slides in from the right while it
// fades in, stays, then fades where it is.

#include <borealis/core/notification_manager.hpp>

#include <borealis/core/font.hpp>        // FONT_REGULAR
#include <borealis/core/application.hpp> // fonts, width, redraws

#include <algorithm>

using namespace brls;

namespace
{

// The look, in pixels unless said otherwise.
const size_t CARD_LIMIT = 4;     // on screen at once; a new one pushes out the oldest
const float TEXT_SIZE   = 18.0f;
const float LINE_FACTOR = 1.35f; // line height over text size
const float EDGE        = 24.0f; // from the top and right of the screen
const float SPACING     = 8.0f;  // between cards
const float ROUNDING    = 6.0f;  // card corners

// What borealis' style says about notifications. Times in microseconds, as its clock counts.
struct Metrics
{
    float hold, fade;           // how long one stays, and takes to come or go
    float width, inset, travel; // card width, text inset, slide distance

    explicit Metrics(Style& style)
    {
        hold   = style["brls/animations/notification_timeout"] * 1000.0f;
        fade   = std::max(1.0f, style["brls/animations/notification_show"] * 1000.0f);
        width  = style["brls/notification/width"];
        inset  = style["brls/notification/padding"];
        travel = style["brls/notification/slide"];
    }

    // 0 to 1: rising at the start, falling after the hold.
    float strength(float age) const
    {
        const float risen = age / fade, fallen = (age - hold) / fade;
        return std::clamp(risen < 1.0f ? risen : 1.0f - std::max(0.0f, fallen), 0.0f, 1.0f);
    }
};

// Draws one card with its top left corner at (x, y) and returns its height.
float paintCard(NVGcontext* vg, const Metrics& m, const std::string& body, float x, float y,
    float strength)
{
    // Whoever drew last left the pen as it was: all that text depends on is set here.
    nvgFontFaceId(vg, Application::getFont(FONT_REGULAR));
    nvgFontSize(vg, TEXT_SIZE);
    nvgTextLineHeight(vg, LINE_FACTOR);
    nvgTextAlign(vg, NVG_ALIGN_TOP | NVG_ALIGN_LEFT);

    const float wrap = m.width - 2.0f * m.inset;
    float box[4]; // left, top, right, bottom of the wrapped text
    nvgTextBoxBounds(vg, 0.0f, 0.0f, wrap, body.c_str(), nullptr, box);
    const float height = (box[3] - box[1]) + 2.0f * m.inset;

    // the dark card
    nvgBeginPath(vg);
    nvgRoundedRect(vg, x, y, m.width, height, ROUNDING);
    nvgFillColor(vg, nvgRGBA(0x26, 0x26, 0x26, (unsigned char)(0xeb * strength)));
    nvgFill(vg);

    // the white text
    nvgFillColor(vg, nvgRGBA(0xff, 0xff, 0xff, (unsigned char)(0xff * strength)));
    nvgTextBox(vg, x + m.inset, y + m.inset, wrap, body.c_str(), nullptr);
    return height;
}

// The desktop app sleeps when idle: this asks for the next frame.
void keepAwake()
{
    Application::setActiveEvent(true);
}

} // namespace

void NotificationManager::notify(const std::string& words)
{
    messages.push_back({ words, getCPUTimeUsec() });
    // over the limit: the oldest card gives way
    if (messages.size() > CARD_LIMIT)
        messages.erase(messages.begin());
    keepAwake();
}

void NotificationManager::draw(NVGcontext* vg, float, float, float, float, Style style, FrameContext*)
{
    const Metrics m(style);
    const Time clock = getCPUTimeUsec();
    const auto ageOf = [clock](const Message& msg)
    { return (float)(clock - msg.posted); };

    // drop what has run its time
    const auto gone = std::remove_if(messages.begin(), messages.end(),
        [&](const Message& msg)
        { return ageOf(msg) >= m.hold + m.fade; });
    messages.erase(gone, messages.end());
    if (messages.empty())
        return;
    keepAwake();

    const float column = Application::contentWidth - EDGE - m.width;
    float y            = EDGE;
    for (const Message& msg : messages)
    {
        const float age      = ageOf(msg);
        const float strength = m.strength(age);
        // only an arriving card is still to the right of its place
        const float shift = age < m.fade ? (1.0f - strength) * m.travel : 0.0f;
        y += paintCard(vg, m, msg.body, column + shift, y, strength) + SPACING;
    }
}
