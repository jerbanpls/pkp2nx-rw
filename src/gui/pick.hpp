// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include <functional>
#include <string>
#include <vector>

namespace o2n::gui
{
bool pickersAvailable();
void pickFolder(const std::string& title, const std::string& start,
                std::function<void(const std::string&)> done);
void pickFile(const std::string& title, const std::string& start,
              const std::vector<std::string>& filters,
              std::function<void(const std::string&)> done);
void pickSaveFile(const std::string& title, const std::string& start,
                  std::function<void(const std::string&)> done);
void openFolder(const std::string& path);
} // namespace o2n::gui
