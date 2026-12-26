// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "drawings.hpp"

#include <initializer_list>
#include <utility>

using namespace o2n::ui;

namespace
{

void fill(NVGcontext* vg, const NVGcolor& ink)
{
    nvgFillColor(vg, ink);
    nvgFill(vg);
}

void dot(NVGcontext* vg, float x, float y, float r, const NVGcolor& ink)
{
    nvgBeginPath(vg);
    nvgCircle(vg, x, y, r);
    fill(vg, ink);
}

// What is on the drawn console's screen, which is 200 by 144 from 100, 20.
void drawScene(NVGcontext* vg, Scene scene)
{
    const NVGcolor deep = nvgRGB(11, 122, 127), soft = nvgRGB(93, 183, 173);
    const NVGcolor coral = nvgRGB(255, 107, 74), white = nvgRGB(255, 255, 255);
    // From a line across the picture down to its lower edge.
    const auto land = [vg](const NVGcolor& ink) {
        nvgLineTo(vg, 300, 158);
        nvgArcTo(vg, 300, 164, 294, 164, 6);
        nvgLineTo(vg, 106, 164);
        nvgArcTo(vg, 100, 164, 100, 158, 6);
        nvgClosePath(vg);
        fill(vg, ink);
    };
    nvgBeginPath(vg);
    switch (scene)
    {
        case Scene::Hills:
            nvgMoveTo(vg, 100, 120);
            nvgQuadTo(vg, 150, 78, 200, 112);
            nvgQuadTo(vg, 250, 146, 300, 96);
            land(soft);
            nvgBeginPath(vg);
            nvgMoveTo(vg, 100, 144);
            nvgQuadTo(vg, 160, 112, 220, 140);
            nvgQuadTo(vg, 262, 158, 300, 132);
            land(deep);
            dot(vg, 258, 56, 15, white);
            break;
        case Scene::Peaks:
            nvgMoveTo(vg, 100, 140);
            nvgLineTo(vg, 146, 78);
            nvgLineTo(vg, 178, 118);
            nvgLineTo(vg, 214, 62);
            nvgLineTo(vg, 300, 146);
            land(deep);
            nvgBeginPath(vg);
            nvgMoveTo(vg, 214, 62);
            for (const auto& [x, y] : {std::pair{236, 84}, {222, 90}, {214, 83}, {204, 90}, {198, 87}})
                nvgLineTo(vg, x, y);
            nvgClosePath(vg);
            fill(vg, white);
            dot(vg, 262, 50, 13, coral);
            break;
        case Scene::Sliders:
            for (const auto& [y, at] : {std::pair{56, 230}, {92, 156}, {128, 196}})
            {
                nvgBeginPath(vg);
                nvgRoundedRect(vg, 124, y - 4, 152, 8, 4);
                fill(vg, deep);
                dot(vg, at, y, 13, coral);
            }
            break;
        case Scene::Question:
            nvgMoveTo(vg, 179, 78);
            nvgBezierTo(vg, 179, 44, 223, 44, 222, 76);
            nvgBezierTo(vg, 221, 96, 200, 94, 200, 116);
            nvgLineCap(vg, NVG_ROUND);
            nvgStrokeWidth(vg, 9);
            nvgStrokeColor(vg, white);
            nvgStroke(vg);
            dot(vg, 200, 138, 6, white);
            break;
    }
}

void line(NVGcontext* vg, std::initializer_list<std::pair<float, float>> points)
{
    bool first = true;
    for (const auto& [x, y] : points)
    {
        if (first)
            nvgMoveTo(vg, x, y);
        else
            nvgLineTo(vg, x, y);
        first = false;
    }
}

} // namespace

// It is drawn 400 by 190 and scaled.
ConsolePicture::ConsolePicture(float width, Scene shown) : scene(shown), scale(width / 400.0f)
{
    setWidth(width);
    setHeight(190.0f * scale);
    setShrink(0.0f);
}

void ConsolePicture::draw(NVGcontext* vg, float x, float y, float, float, brls::Style, brls::FrameContext*)
{
    const NVGcolor shade = nvgRGBA(0, 0, 0, 85);
    nvgSave(vg);
    nvgTranslate(vg, x, y);
    nvgScale(vg, scale, scale);
    nvgBeginPath(vg);
    nvgRoundedRect(vg, 6, 14, 388, 172, 44);
    fill(vg, nvgRGBA(0, 0, 0, 50));
    nvgBeginPath(vg);
    nvgRoundedRectVarying(vg, 6, 6, 86, 172, 44, 0, 0, 44);
    fill(vg, nvgRGB(255, 107, 74));
    nvgBeginPath(vg);
    nvgRoundedRectVarying(vg, 308, 6, 86, 172, 0, 44, 44, 0);
    fill(vg, nvgRGB(247, 243, 234));
    nvgBeginPath(vg);
    nvgRect(vg, 88, 6, 224, 172);
    fill(vg, nvgRGB(7, 47, 56));
    nvgBeginPath(vg);
    nvgRoundedRect(vg, 100, 20, 200, 144, 6);
    fill(vg, scene == Scene::Question ? nvgRGB(30, 9, 5) : nvgRGB(191, 233, 230));
    drawScene(vg, scene);
    dot(vg, 49, 56, 17, shade);
    dot(vg, 351, 118, 17, shade);
    for (const auto& [cx, cy] : {std::pair{49, 120}, {351, 60}})
        for (const auto& [dx, dy] : {std::pair{0, -14}, {0, 14}, {-14, 0}, {14, 0}})
            dot(vg, cx + dx, cy + dy, 6, shade);
    nvgRestore(vg);
}

// They are drawn on a field of 48 by 48.
MarkPicture::MarkPicture(float size, Mark shown, const NVGcolor& color) : mark(shown), ink(color)
{
    setWidth(size);
    setHeight(size);
    setShrink(0.0f);
}

void MarkPicture::draw(NVGcontext* vg, float x, float y, float w, float, brls::Style, brls::FrameContext*)
{
    nvgSave(vg);
    nvgTranslate(vg, x, y);
    nvgScale(vg, w / 48.0f, w / 48.0f);
    nvgLineCap(vg, NVG_ROUND);
    nvgLineJoin(vg, NVG_ROUND);
    nvgStrokeWidth(vg, 3.6f);
    nvgStrokeColor(vg, ink);
    nvgBeginPath(vg);
    switch (mark)
    {
        case Mark::Save:
            line(vg, {{8, 8}, {34, 8}, {40, 14}, {40, 40}, {8, 40}, {8, 8}});
            line(vg, {{16, 8}, {16, 18}, {31, 18}, {31, 8}});
            line(vg, {{15, 40}, {15, 28}, {33, 28}, {33, 40}});
            break;
        case Mark::Star:
            line(vg, {{24, 6}, {29.5f, 17.5f}, {42, 19}, {33, 28}, {35, 41}, {24, 35}, {13, 41},
                      {15, 28}, {6, 19}, {18.5f, 17.5f}, {24, 6}});
            break;
        case Mark::Question:
            nvgCircle(vg, 24, 24, 18);
            nvgMoveTo(vg, 18.5f, 19.5f);
            nvgBezierTo(vg, 18.5f, 12, 30, 12, 29.8f, 19.8f);
            nvgBezierTo(vg, 29.5f, 24, 24, 23.5f, 24, 28.5f);
            nvgStroke(vg);
            dot(vg, 24, 34.5f, 2.2f, ink);
            nvgBeginPath(vg);
            break;
        case Mark::Half:
            nvgCircle(vg, 24, 24, 18);
            nvgStroke(vg);
            nvgBeginPath(vg);
            nvgArc(vg, 24, 24, 18, -NVG_PI / 2, NVG_PI / 2, NVG_CW);
            nvgClosePath(vg);
            fill(vg, ink);
            nvgBeginPath(vg);
            break;
        case Mark::Tick:
            line(vg, {{9, 25}, {20, 36}, {40, 13}});
            break;
        case Mark::Waves:
            for (const float r : {11.0f, 21.0f, 31.0f})
            {
                nvgMoveTo(vg, 24 - r * 0.7071f, 38 - r * 0.7071f);
                nvgArc(vg, 24, 38, r, -NVG_PI * 0.75f, -NVG_PI * 0.25f, NVG_CW);
            }
            nvgStroke(vg);
            dot(vg, 24, 38, 3.2f, ink);
            nvgBeginPath(vg);
            break;
        case Mark::Person:
            nvgCircle(vg, 24, 16, 8);
            nvgMoveTo(vg, 8, 41);
            nvgBezierTo(vg, 9, 24, 39, 24, 40, 41);
            break;
        case Mark::Bag:
            line(vg, {{10, 17}, {38, 17}, {41, 41}, {7, 41}, {10, 17}});
            nvgMoveTo(vg, 17, 22);
            nvgBezierTo(vg, 16, 3, 32, 3, 31, 22);
            break;
        case Mark::House:
            line(vg, {{6, 24}, {24, 8}, {42, 24}});
            line(vg, {{11, 21}, {11, 41}, {37, 41}, {37, 21}});
            line(vg, {{20, 41}, {20, 30}, {28, 30}, {28, 41}});
            break;
        case Mark::Bolt:
            line(vg, {{27, 6}, {11, 27}, {23, 27}, {20, 42}, {37, 20}, {25, 20}, {27, 6}});
            break;
        case Mark::Wheel:
            nvgCircle(vg, 24, 24, 18);
            nvgMoveTo(vg, 31, 24);
            nvgCircle(vg, 24, 24, 6);
            for (const auto& [dx, dy] : {std::pair{0, -1}, {0, 1}, {-1, 0}, {1, 0}})
                line(vg, {{24.0f + 6 * dx, 24.0f + 6 * dy}, {24.0f + 18 * dx, 24.0f + 18 * dy}});
            break;
        case Mark::Book:
            line(vg, {{24, 13}, {24, 41}});
            line(vg, {{24, 13}, {17, 9}, {6, 9}, {6, 36}, {17, 36}, {24, 41}, {31, 36}, {42, 36}, {42, 9},
                      {31, 9}, {24, 13}});
            break;
        case Mark::Rise:
            line(vg, {{24, 41}, {24, 8}});
            line(vg, {{10, 22}, {24, 8}, {38, 22}});
            break;
        case Mark::Picture:
            line(vg, {{7, 9}, {41, 9}, {41, 39}, {7, 39}, {7, 9}});
            line(vg, {{12, 33}, {21, 21}, {28, 30}, {32, 25}, {37, 33}});
            break;
    }
    nvgStroke(vg);
    nvgRestore(vg);
}
