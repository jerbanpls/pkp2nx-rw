// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include "desk.hpp"
#include "tasks.hpp"

#include <string>

namespace o2n::gui
{

// ---- Wording ----

std::string capital(const std::string& s); // not a name such as o2n_x
std::string sentence(const std::string& s);
std::string tidy(const std::string& text); // with ~ for the home folder
std::string consoleSize(double bytes);
std::string decimalBytes(double bytes); // as progress is told in: 8.25 GB

// ---- What a task says about itself ----

// `silent`: for a task that has not said anything yet.
std::string progressText(const Progress& progress, const std::string& silent = "Working\u2026");
std::string errorText(const Task& t); // what went wrong, and what to do on a line of its own

// ---- A box for what went wrong and what to do about it ----

class Problem : public brls::Box
{
  public:
    Problem();
    void set(const Task* failed); // null: nothing, and then it takes no room

  private:
    desk::Text* whatText = nullptr;
    desk::Text* fixText  = nullptr;
};

// ---- Forms ----

void showIf(brls::View* v, bool on); // hidden it takes no room

// A row with a label at its left, for the control that belongs to it.
brls::Box* formRow(const std::string& label, bool first = false);
// If the text is a whole number from lo to hi, for a field that takes one.
bool isNumber(const std::string& text, int lo, int hi);

// How a task goes or went: on the line under its button, and in the box.
void updateTaskNote(const Task& t, desk::StatusLine* status, Problem* prob,
                    const std::string& okText);

} // namespace o2n::gui
