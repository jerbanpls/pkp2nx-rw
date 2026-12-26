// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The tiles of the settings app's pages, and the screen that they are on.
#pragma once

#include "drawings.hpp"
#include "kit.hpp"

#include <borealis.hpp>
#include <functional>
#include <string>
#include <vector>

namespace o2n::ui
{

// The room between tiles, and at the sides of a page of them.
constexpr float BETWEEN = 20.0f, EDGE = 44.0f;

// A colored surface that is one button.
class Tile : public brls::Box
{
  public:
    Tile(const Surface& of, std::function<void()> press);
};

// A mark at the top, and two lines of writing at the bottom.
Tile* smallTile(Mark mark, const std::string& title, const std::string& below, const Surface& on,
                std::function<void()> press);

brls::Box* tilePage();   // an empty page for tiles
brls::Box* gapFiller();  // takes the room left
brls::Label* wrapped(const std::string& words, float size, const NVGcolor& ink);

// The whole screen: a header, one page, and what the buttons do. One page after the other.
class Screen : public brls::Box
{
  protected:
    struct Hint
    {
        const char* key;
        const char* does;
    };
    Screen();
    // Takes the page away. Until the next one the focus is on a view of the screen that is not seen.
    void clear();
    void put(const std::string& title, const std::string& aside, brls::View* page,
             const std::vector<Hint>& hints);
    // What is said at the right of the title, from now on.
    void say(const std::string& words);

  private:
    brls::Box* anchor;
    brls::Box* inside;
    brls::Label* aside = nullptr;
};

} // namespace o2n::ui
