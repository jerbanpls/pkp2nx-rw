// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include "desk.hpp"
#include "tasks.hpp"

#include <string>

namespace o2n::gui
{

std::string progressText(const Task& t);
std::string consoleSize(double bytes);
float progressFraction(const Task& t);
std::string tidy(const std::string& text);
std::string errorText(const Task& t);
std::string sentence(const std::string& s);
std::string capital(const std::string& s);

class Problem : public brls::Box
{
  public:
    Problem();
    void set(const Task* failed);
    void setText(const std::string& what, const std::string& fix);

  private:
    desk::Text* whatText = nullptr;
    desk::Text* fixText  = nullptr;
};

} // namespace o2n::gui
