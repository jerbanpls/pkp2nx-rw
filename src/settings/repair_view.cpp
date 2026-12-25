// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "repair_view.hpp"

#include <algorithm>
#include <cmath>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "stb_truetype.h"

using namespace o2n::repair;

namespace
{
const stbtt_fontinfo* infoOf(const std::vector<unsigned char>& bytes)
{
    return reinterpret_cast<const stbtt_fontinfo*>(bytes.data());
}

// The next letter of a UTF-8 text; a broken one is skipped as "?".
int letterAt(const std::string& s, size_t& i)
{
    const unsigned char c = s[i++];
    const int more        = c < 0x80 ? 0 : c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : -1;
    if (more < 0 || i + more > s.size())
        return '?';
    int code = more ? c & (0x3F >> more) : c;
    for (int k = 0; k < more; ++k)
        code = code << 6 | (s[i++] & 0x3F);
    return code;
}
} // namespace

bool View::useFont(const unsigned char* data)
{
    info.assign(sizeof(stbtt_fontinfo), 0);
    const int start = data ? stbtt_GetFontOffsetForIndex(data, 0) : -1;
    font            = data;
    if (start >= 0 && stbtt_InitFont(reinterpret_cast<stbtt_fontinfo*>(info.data()), data, start))
        return true;
    font = nullptr;
    return false;
}

void View::put(int x, int y, Ink ink, float part)
{
    if (x < 0 || y < 0 || x >= WIDTH || y >= HEIGHT || part <= 0.0f)
        return;
    part             = std::min(part, 1.0f);
    uint32_t& at     = picture[size_t(y) * WIDTH + x];
    const auto mixed = [&](int shift, int to) {
        const int from = at >> shift & 255;
        return uint32_t(std::lround(from + (to - from) * part)) << shift;
    };
    at = 0xFF000000u | mixed(0, ink.r) | mixed(8, ink.g) | mixed(16, ink.b);
}

// A box with round corners; its edge is softened over one pixel.
void View::box(float x, float y, float w, float h, float round, Ink ink, float opacity)
{
    const float cx = x + w / 2, cy = y + h / 2;
    for (int py = int(y) - 1; py <= int(y + h) + 1; ++py)
        for (int px = int(x) - 1; px <= int(x + w) + 1; ++px)
        {
            const float dx  = std::fabs(px + 0.5f - cx) - (w / 2 - round);
            const float dy  = std::fabs(py + 0.5f - cy) - (h / 2 - round);
            const float out = std::hypot(std::max(dx, 0.0f), std::max(dy, 0.0f)) +
                              std::min(std::max(dx, dy), 0.0f) - round;
            put(px, py, ink, std::clamp(0.5f - out, 0.0f, 1.0f) * opacity);
        }
}

float View::widthOf(const std::string& words, float size) const
{
    if (!font)
        return 0;
    const float scale = stbtt_ScaleForPixelHeight(infoOf(info), size);
    float wide        = 0;
    for (size_t i = 0; i < words.size();)
    {
        int step = 0, side = 0;
        stbtt_GetCodepointHMetrics(infoOf(info), letterAt(words, i), &step, &side);
        wide += step * scale;
    }
    return wide;
}

// Gives back where the next letter would stand.
float View::write(float x, float base, const std::string& words, float size, Ink ink)
{
    if (!font)
        return x;
    const float scale = stbtt_ScaleForPixelHeight(infoOf(info), size);
    for (size_t i = 0; i < words.size();)
    {
        const int letter = letterAt(words, i);
        int step = 0, side = 0, w = 0, h = 0, left = 0, top = 0;
        stbtt_GetCodepointHMetrics(infoOf(info), letter, &step, &side);
        unsigned char* shape = stbtt_GetCodepointBitmapSubpixel(
            infoOf(info), scale, scale, x - std::floor(x), 0, letter, &w, &h, &left, &top);
        for (int py = 0; py < h; ++py)
            for (int px = 0; px < w; ++px)
                put(int(std::floor(x)) + left + px, int(base) + top + py, ink,
                    shape[py * w + px] / 255.0f);
        stbtt_FreeBitmap(shape, nullptr);
        x += step * scale;
    }
    return x;
}

// Gives back the base of the line after the last.
float View::wrap(float x, float base, float room, const std::string& words, float size, Ink ink)
{
    std::string line;
    const auto flush = [&] {
        write(x, base, line, size, ink);
        base += size * 1.35f;
        line.clear();
    };
    for (size_t i = 0; i < words.size();)
    {
        const size_t end = std::min(words.find(' ', i), words.size());
        const std::string word = words.substr(i, end - i), longer = line.empty() ? word : line + " " + word;
        if (!line.empty() && widthOf(longer, size) > room)
            flush();
        line = line.empty() ? word : line + " " + word;
        i    = end + 1;
    }
    if (!line.empty())
        flush();
    return base;
}

void View::drawConsole(float x, float y, float s, Words::Face face)
{
    const auto part = [&](float px, float py, float w, float h, float round, Ink ink, float o = 1) {
        box(x + px * s, y + py * s, w * s, h * s, round * s, ink, o);
    };
    const Ink black{0, 0, 0}, mark{255, 255, 255};
    part(6, 14, 388, 172, 44, black, 0.2f);
    part(6, 6, 130, 172, 44, {255, 107, 74});
    part(264, 6, 130, 172, 44, {247, 243, 234});
    part(88, 6, 224, 172, 0, {7, 47, 56});
    const bool bad = face == Words::Face::Trouble;
    part(100, 20, 200, 144, 6, bad ? Ink{122, 52, 38} : Ink{11, 122, 127});
    part(32, 39, 34, 34, 17, black, 0.33f);
    part(334, 101, 34, 34, 17, black, 0.33f);
    for (const auto& c : {std::pair<float, float>{49, 120}, {351, 60}})
        for (const auto& d : {std::pair<float, float>{0, -14}, {0, 14}, {-14, 0}, {14, 0}})
            part(c.first + d.first - 6, c.second + d.second - 6, 12, 12, 6, black, 0.33f);
    // On its screen: a way back, a tick or an exclamation mark.
    const auto line = [&](float ax, float ay, float bx, float by) {
        const int steps = int(std::hypot(bx - ax, by - ay) * 2);
        for (int i = 0; i <= steps; ++i)
            part(ax + (bx - ax) * i / steps - 5, ay + (by - ay) * i / steps - 5, 10, 10, 5, mark);
    };
    if (face == Words::Face::Fine)
    {
        line(172, 94, 192, 114);
        line(192, 114, 230, 70);
    }
    else if (bad)
    {
        line(200, 60, 200, 98);
        line(200, 121, 200, 122);
    }
    else
    {
        line(166, 92, 234, 92);
        line(166, 92, 188, 70);
        line(166, 92, 188, 114);
    }
}

void View::draw(const Words& words, float held)
{
    const Ink ground{11, 85, 99}, white{255, 255, 255}, soft{201, 230, 229}, coral{255, 107, 74},
        dark{43, 13, 5};
    std::fill(picture.begin(), picture.end(), 0xFF000000u | ground.b << 16 | ground.g << 8 | ground.r);

    constexpr float LEFT = 80, ROOM = 640, TOP = 562; // TOP: the button's
    write(LEFT, 76, "PKP2NX", 30, white);
    drawConsole(800, 220, 1.0f, words.face);

    float y = wrap(LEFT, 176, ROOM, words.title, 56, white) + 4;
    y       = wrap(LEFT, y, ROOM, words.body, 28, soft) + 14;
    for (const std::string& item : words.list)
    {
        box(LEFT, y - 23, 28, 28, 14, {127, 224, 210});
        for (int i = 0; i <= 24; ++i)
        {
            const float t = i / 24.0f;
            const float px = t < 0.35f ? 7 + t / 0.35f * 5 : 12 + (t - 0.35f) / 0.65f * 10;
            const float py = t < 0.35f ? 14 + t / 0.35f * 6 : 20 - (t - 0.35f) / 0.65f * 12;
            box(LEFT + px - 1.6f, y - 23 + py - 1.6f, 3.2f, 3.2f, 1.6f, {6, 40, 47});
        }
        write(LEFT + 42, y, item, 26, white);
        y += 42;
    }

    if (!words.hold.empty())
    {
        const std::string say = "Hold A " + words.hold;
        const float wide      = widthOf(say, 28) + 72;
        box(LEFT - 7, TOP - 7, wide + 14, 88, 23, white);
        box(LEFT - 3, TOP - 3, wide + 6, 80, 19, ground);
        box(LEFT, TOP, wide, 74, 16, coral);
        if (held > 0)
            box(LEFT, TOP, std::max(32.0f, wide * std::min(held, 1.0f)), 74, 16, {255, 214, 200});
        write(LEFT + 36, TOP + 47, say, 28, dark);
    }
    if (!words.leave.empty())
    {
        const float at = WIDTH - 80 - widthOf(words.leave, 24);
        write(at, 671, words.leave, 24, white);
        box(at - 46, 647, 34, 34, 17, white);
        write(at - 29 - widthOf("B", 22) / 2, 671, "B", 22, ground);
    }
    if (!words.detail.empty())
        wrap(LEFT, 652, 860, words.detail, 18, soft);
}
