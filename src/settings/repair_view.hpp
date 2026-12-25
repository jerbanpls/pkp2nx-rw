// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The picture of the repair screen, drawn by the processor alone: it has to show when the
// settings app and its graphics do not start.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace o2n::repair
{

constexpr int WIDTH = 1280, HEIGHT = 720;

// What the screen says, from the top.
struct Words
{
    std::string title;
    std::string body;              // wrapped
    std::vector<std::string> list; // each with a tick
    std::string hold;              // what holding A does; empty: nothing
    std::string leave;             // what B does; empty: nothing, B is not shown
    std::string detail;            // small, for a bug report
    enum class Face { Asks, Fine, Trouble } face = Face::Fine;
};

class View
{
  public:
    // A TrueType font, which has to stay in memory. False when it cannot be used.
    bool useFont(const unsigned char* data);
    // Draws all of it; `held` is how far A was held, 0 to 1.
    void draw(const Words& words, float held);
    // WIDTH by HEIGHT, a line after the other, red in the lowest byte.
    const std::vector<uint32_t>& pixels() const { return picture; }

  private:
    struct Ink
    {
        int r, g, b;
    };
    void put(int x, int y, Ink ink, float part);
    void box(float x, float y, float w, float h, float round, Ink ink, float opacity = 1.0f);
    float write(float x, float base, const std::string& words, float size, Ink ink);
    float widthOf(const std::string& words, float size) const;
    float wrap(float x, float base, float room, const std::string& words, float size, Ink ink);
    void drawConsole(float x, float y, float scale, Words::Face face);

    const unsigned char* font = nullptr;
    std::vector<unsigned char> info; // stbtt_fontinfo
    std::vector<uint32_t> picture = std::vector<uint32_t>(size_t(WIDTH) * HEIGHT);
};

} // namespace o2n::repair
