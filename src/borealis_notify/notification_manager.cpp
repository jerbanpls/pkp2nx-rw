// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

// Draws the notifications straight with nanovg: no child views, only a list of
// texts with their arrival times. Each card slides in from the right while it
// fades in, stays, then fades where it is.

#include <borealis/core/notification_manager.hpp>

#include <borealis/core/font.hpp>        // FONT_REGULAR
#include <borealis/core/application.hpp> // fonts, width, redraws

#include <algorithm>

namespace brls
{

namespace
{

// The look, in pixels unless said otherwise.
const size_t CARD_LIMIT = 4;     // on screen at once; a new one pushes out the oldest
const float TEXT_SIZE   = 18.0f;
const float LINE_FACTOR = 1.35f; // line height over text size
const float EDGE        = 24.0f; // from the top and right of the screen
const float SPACING     = 8.0f;  // between cards
const float ROUNDING    = 6.0f;  // card corners

// What borealis' style says about notifications.
struct Metrics
{
    float holdMs, fadeMs;       // how long one stays, and takes to come or go
    float width, inset, travel; // card width, text inset, slide distance

    explicit Metrics(Style& style)
    {
        holdMs = style["brls/animations/notification_timeout"] * 1000.0f;
        fadeMs = std::max(1.0f, style["brls/animations/notification_show"] * 1000.0f);
        width  = style["brls/notification/width"];
        inset  = style["brls/notification/padding"];
        travel = style["brls/notification/slide"];
    }

    // True once a card of this age is gone.
    bool over(float age) const
    {
        return age >= holdMs + fadeMs;
    }

    // 0 to 1: rising at the start, falling after the hold.
    float strength(float age) const
    {
        float s = 1.0f;
        if (age < fadeMs)
            s = age / fadeMs;
        else if (age > holdMs)
            s = 1.0f - (age - holdMs) / fadeMs;
        return std::min(1.0f, std::max(0.0f, s));
    }
};

// Draws one card with its top left corner at (x, y) and returns its height.
float paintCard(NVGcontext* vg, const Metrics& m, const char* body, float x, float y,
    float strength)
{
    const float wrap = m.width - 2.0f * m.inset;

    float box[4]; // left, top, right, bottom of the wrapped text
    nvgTextBoxBounds(vg, 0.0f, 0.0f, wrap, body, nullptr, box);
    const float height = (box[3] - box[1]) + 2.0f * m.inset;

    // the dark card
    nvgBeginPath(vg);
    nvgRoundedRect(vg, x, y, m.width, height, ROUNDING);
    nvgFillColor(vg, nvgRGBA(0x26, 0x26, 0x26, (unsigned char)(0xeb * strength)));
    nvgFill(vg);

    // the white text
    nvgFillColor(vg, nvgRGBA(0xff, 0xff, 0xff, (unsigned char)(0xff * strength)));
    nvgTextBox(vg, x + m.inset, y + m.inset, wrap, body, nullptr);
    return height;
}

} // namespace

// Nothing to set up or tear down beyond the members.
NotificationManager::NotificationManager()  = default;
NotificationManager::~NotificationManager() = default;

void NotificationManager::notify(const std::string& text)
{
    if (messages.size() >= CARD_LIMIT)
        messages.erase(messages.begin());
    messages.push_back({ text, getCPUTimeUsec() });
    Application::setActiveEvent(true);
}

void NotificationManager::draw(NVGcontext* vg, float, float, float, float, Style style,
    FrameContext*)
{
    const Metrics m(style);
    const Time clock = getCPUTimeUsec();
    const auto ageOf = [clock](const Message& msg)
    { return (float)(clock - msg.posted); };

    // drop what has run its time
    const auto gone = std::remove_if(messages.begin(), messages.end(),
        [&](const Message& msg)
        { return m.over(ageOf(msg)); });
    messages.erase(gone, messages.end());
    if (messages.empty())
        return;
    // the desktop app sleeps when idle: ask for the next frame
    Application::setActiveEvent(true);

    nvgFontFaceId(vg, Application::getFont(FONT_REGULAR));
    nvgFontSize(vg, TEXT_SIZE);
    nvgTextLineHeight(vg, LINE_FACTOR);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);

    const float column = Application::contentWidth - EDGE - m.width;
    float y            = EDGE;
    for (const Message& msg : messages)
    {
        const float age      = ageOf(msg);
        const float strength = m.strength(age);
        // only an arriving card is still to the right of its place
        const float shift = age < m.fadeMs ? (1.0f - strength) * m.travel : 0.0f;
        y += paintCard(vg, m, msg.body.c_str(), column + shift, y, strength) + SPACING;
    }
}

} // namespace brls
