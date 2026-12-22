// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include <functional>
#include <string>
#include <vector>

// The system's file dialogs and file manager.
namespace o2n::gui
{
// Whether there is a dialog program to ask.
bool pickersAvailable();

// Each dialog opens at `start`; `done` gets the choice on the UI thread.
void pickFile(const std::string& title, const std::string& start,
              const std::vector<std::string>& filters,
              std::function<void(const std::string&)> done);
void pickSaveFile(const std::string& title, const std::string& start,
                  std::function<void(const std::string&)> done);
void pickFolder(const std::string& title, const std::string& start,
                std::function<void(const std::string&)> done);

// Shows a folder in the file manager.
void openFolder(const std::string& path);
} // namespace o2n::gui
