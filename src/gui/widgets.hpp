// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include "desk.hpp"
#include "tasks.hpp"

#include <string>

namespace o2n::gui
{

// ---- Wording ----

std::string capital(const std::string& s);
std::string sentence(const std::string& s);
std::string tidy(const std::string& text);
std::string consoleSize(double bytes);

// ---- What a task says about itself ----

float progressFraction(const Task& t);
std::string progressText(const Task& t);
std::string errorText(const Task& t);

// ---- A box for what went wrong and what to do about it ----

class Problem : public brls::Box
{
  public:
    Problem();
    void setText(const std::string& what, const std::string& fix);
    void set(const Task* failed);

  private:
    desk::Text* whatText = nullptr;
    desk::Text* fixText  = nullptr;
};

// How a task goes or went: on the line under its button, and in the box.
void updateTaskNote(const Task& t, desk::StatusLine* status, Problem* prob,
                    const std::string& okText);

} // namespace o2n::gui
