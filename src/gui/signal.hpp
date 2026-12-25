// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include <algorithm>
#include <functional>
#include <memory>
#include <vector>

namespace o2n::gui
{

// Tells whoever listens. One does for as long as the ear exists that listen() gave.
template <typename... News>
class Signal
{
  public:
    using Heard = std::function<void(const News&...)>;
    using Ear   = std::shared_ptr<const Heard>;

    Ear listen(Heard f)
    {
        auto ear = std::make_shared<const Heard>(std::move(f));
        ears.push_back(ear);
        return ear;
    }

    void tell(const News&... news)
    {
        ears.erase(std::remove_if(ears.begin(), ears.end(), [](const auto& ear) { return ear.expired(); }),
                   ears.end());
        // Whoever hears it may add and remove others, itself too: so a copy, each looked at again.
        const auto round = ears;
        for (const auto& listener : round)
        {
            if (const auto ear = listener.lock())
                (*ear)(news...);
        }
    }

  private:
    std::vector<std::weak_ptr<const Heard>> ears; // in the order they came
};

} // namespace o2n::gui
