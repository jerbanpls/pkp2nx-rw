// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The tiles of the settings app's pages.
#pragma once

#include "drawings.hpp"
#include "kit.hpp"

#include <borealis.hpp>
#include <functional>
#include <string>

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

} // namespace o2n::ui
