// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Prints langpackLine() of a pack folder and a RomFS folder; a third word is a path that the
// profile hides. Run by tests/test_langpack_line.py.
#include "langpack.hpp"

#include <cstdio>
#include <memory>

int main(int argc, char** argv)
{
    auto info = std::make_unique<O2nGameInfo>();
    if (argc > 3)
        std::snprintf(info->romfs_hide[info->romfs_hide_count++], sizeof(info->romfs_hide[0]), "%s", argv[3]);
    std::puts(o2n::ui::langpackLine(info.get(), argv[1], argv[2]).c_str());
}
