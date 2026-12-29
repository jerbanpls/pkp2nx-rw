// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The whole screen while long work goes on: how far it is, then how it ended.
#pragma once

#include "kit.hpp"
#include "drawings.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <pthread.h>
#include <string>

namespace o2n::ui
{

// The work has a thread of its own. A class made from this one starts it (begin), says how far it
// is (refresh), and calls finish in its destructor: the work uses that class's members.
class WorkView : public brls::Box
{
  public:
    // `then` once it is closed.
    explicit WorkView(std::function<void()> then);

  protected:
    // Shows the start, and runs `work` on a thread with a stack of this many bytes (0: the usual).
    void begin(const std::string& title, const std::string& below, const std::string& label,
               std::function<void()> work, size_t stack = 0);
    // Ten times a second while the work goes on.
    virtual void refresh() = 0;
    // The button or B while the work goes on.
    virtual void pressed() = 0;
    // The work has ended: calls show.
    virtual void ended() = 0;
    void show(bool good, const std::string& title, const std::string& text);
    // Waits for the thread.
    void finish();

    void setPart(uint64_t done, uint64_t total);
    brls::Label* line       = nullptr;
    brls::Button* theButton = nullptr;

  private:
    // Puts another surface in the place of the one that is there.
    void place(const Surface& on, Scene scene, const std::string& words, const std::string& below,
               const std::string& label, brls::View* more);
    void tick();
    void press();

    const std::function<void()> after;
    std::function<void()> work;
    std::atomic_bool over{false};
    pthread_t worker{};
    bool working = false;
    brls::RepeatingTimer timer;
    brls::Box* fill = nullptr;
};

} // namespace o2n::ui
