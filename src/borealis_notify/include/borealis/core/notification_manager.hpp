// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

// Short messages in a corner of the screen, for borealis programs.
//
// This header and notification_manager.cpp stand in for borealis' files of the
// same names (notification_manager.cmake swaps them in at build time). The
// class name, its place in the brls namespace and notify() are borealis'
// interface: brls::Application creates one manager, forwards notify() to it and
// draws it with frame() on top of the views. The code is our own.
#pragma once

#include <string> // the message
#include <vector> // the messages on screen

#include <borealis/core/time.hpp> // Time
// the base class, and the types draw() takes
#include <borealis/core/box.hpp>
#include <borealis/core/animation.hpp>
#include <borealis/views/label.hpp>

namespace brls
{

class NotificationManager : public Box
{
  public:
    // Puts the text up, top right; it leaves by itself after a few seconds.
    void notify(const std::string& words);

    // borealis calls this every frame. The place and size are those of a view in a layout, which
    // this is not: the cards go by the screen.
    void draw(NVGcontext* vg, float, float, float, float, Style style, FrameContext*) override;

  private:
    struct Message
    {
        std::string body;
        Time posted; // in microseconds, by borealis' clock
    };

    std::vector<Message> messages; // oldest first
};

}
