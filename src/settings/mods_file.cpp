// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include "mods_file.hpp"

#include <cerrno>
#include <cstdio>
#include <vector>

extern "C" {
#include "o2n/wholefile.h"
}

namespace o2n::ui
{
namespace
{

const char* const BLANK = " \t\r\n";

// The lines of the file with their ends. False when there is a file that cannot be read.
bool readLines(const std::string& path, std::vector<std::string>& lines)
{
    errno   = 0;
    FILE* f = o2n_file_open(path.c_str());
    if (!f)
        return errno == ENOENT;
    std::string line;
    int c;
    while ((c = std::fgetc(f)) != EOF)
    {
        line += static_cast<char>(c);
        if (c == '\n')
        {
            lines.push_back(line);
            line.clear();
        }
    }
    if (!line.empty())
        lines.push_back(line + "\n");
    const bool whole = !std::ferror(f);
    std::fclose(f);
    return whole;
}

// "name = value": the value, when the line is one of this name.
bool valueOf(const std::string& line, const std::string& name, std::string& value)
{
    const size_t equals = line.find('=');
    const size_t start  = line.find_first_not_of(BLANK);
    if (equals == std::string::npos || start >= equals)
        return false;
    const size_t end = line.find_last_not_of(BLANK, equals - 1);
    if (line.compare(start, end - start + 1, name) != 0)
        return false;
    const size_t from = line.find_first_not_of(BLANK, equals + 1);
    value             = from == std::string::npos ? "" : line.substr(from);
    return true;
}

} // namespace

bool modSwitch(const std::string& dir, const std::string& name, bool fallback)
{
    std::vector<std::string> lines;
    readLines(dir + "/mods.ini", lines);
    std::string value;
    for (const std::string& line : lines)
        if (valueOf(line, name, value))
            fallback = value.rfind("on", 0) == 0 || value.rfind("true", 0) == 0 || value.rfind("1", 0) == 0;
    return fallback;
}

bool setModSwitch(const std::string& dir, const std::string& name, bool on)
{
    const std::string path = dir + "/mods.ini";
    std::vector<std::string> lines;
    if (!readLines(path, lines))
        return false;
    const std::string wanted = name + (on ? " = on\n" : " = off\n");
    std::string out, value;
    bool placed = false;
    for (const std::string& line : lines)
    {
        const bool ours = valueOf(line, name, value);
        if (!ours || !placed)
            out += ours ? wanted : line;
        placed |= ours;
    }
    if (!placed)
        out += wanted;
    return o2n_file_replace(path.c_str(), out.data(), out.size());
}

} // namespace o2n::ui
