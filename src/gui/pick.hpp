// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include <functional>
#include <string>
#include <vector>

// The system's file dialogs and file manager.
namespace o2n::gui
{
enum class Pick
{
    File,
    Folder,
    SaveAs,
};

// Opens the system's dialog for one of these at `start`, or a line to type the path where there
// is no dialog program. `done` gets the choice on the UI thread, "" when it was cancelled. While
// a dialog is open another one is not opened.
// `kinds`, for Pick::File: a name and its patterns by turns; "All files" is always added.
void pick(Pick what, const std::string& title, const std::string& start,
          std::function<void(const std::string&)> done, std::vector<std::string> kinds = {});
// Whether there is a dialog program to ask.
bool pickersAvailable();

// Shows a folder in the file manager, or a page in the browser.
void openFolder(const std::string& path);
} // namespace o2n::gui
