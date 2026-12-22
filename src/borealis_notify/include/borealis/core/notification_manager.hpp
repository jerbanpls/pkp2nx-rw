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
    // the members set themselves up
    NotificationManager()           = default;
    ~NotificationManager() override = default;

    // Puts the text up, top right; it leaves by itself after a few seconds.
    void notify(const std::string& text);

    // borealis calls this every frame.
    void draw(NVGcontext* vg, float x, float y, float width, float height, Style style,
        FrameContext* ctx) override;

  private:
    // One message and when it arrived, in microseconds.
    struct Message
    {
        std::string body;
        Time posted;
    };

    std::vector<Message> messages; // oldest first
};

} // namespace brls
