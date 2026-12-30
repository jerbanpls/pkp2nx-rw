// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "paths.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <regex>

using namespace o2n;

std::string gui::lower(std::string text)
{
    for (char& c : text)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

namespace
{

constexpr const char* BLANKS  = " \t\r\n";
constexpr const char* SLASHES = "/\\";

// The text without these characters at its start and end.
std::string without(const char* these, const std::string& text)
{
    const size_t first = text.find_first_not_of(these);
    if (first == std::string::npos)
        return {};
    return text.substr(first, text.find_last_not_of(these) + 1 - first);
}

// File managers copy a path with quotes around it.
std::string unquoted(const std::string& path)
{
    const bool quoted = path.size() > 1 && path.front() == path.back() &&
                        (path.front() == '"' || path.front() == '\'');
    return quoted ? without(BLANKS, path.substr(1, path.size() - 2)) : path;
}

// Where WSL has a folder that Windows names: a drive, or a share of the distribution's own
// files. Empty for any other path.
std::string fromWindows(const std::string& path)
{
    static const std::regex drive(R"(^[A-Za-z]:(?=[/\\]|$))");
    static const std::regex share(R"(^[/\\]{2}(wsl\.localhost|wsl\$)[/\\])", std::regex::icase);

    std::string mount, rest;
    std::smatch found;
    if (std::regex_search(path, found, drive))
    {
        mount = "/mnt/" + gui::lower(path.substr(0, 1));
        rest  = found.suffix();
    }
    else if (std::regex_search(path, found, share))
    {
        // The name of the distribution comes first.
        rest = found.suffix();
        rest.erase(0, rest.find_first_of(SLASHES));
    }
    else
    {
        return {};
    }
    rest = without(SLASHES, rest);
    std::replace(rest.begin(), rest.end(), '\\', '/');
    return mount.empty() || !rest.empty() ? mount + "/" + rest : mount;
}

} // namespace

std::filesystem::path gui::fromUtf8(const std::string& text)
{
#ifdef __cpp_char8_t
    return std::u8string(text.begin(), text.end());
#else
    return std::filesystem::u8path(text);
#endif
}

std::string gui::toUtf8(const std::filesystem::path& path)
{
    const auto text = path.u8string();
    return {text.begin(), text.end()};
}

std::string gui::trimmed(const std::string& text)
{
    return without(BLANKS, text);
}

std::string gui::bare(std::string folder)
{
    const size_t last = folder.find_last_not_of(SLASHES);
    const size_t size = last == std::string::npos ? 1 : last + 1;
    folder.resize(std::min(folder.size(), size));
    return folder;
}

bool gui::sameFolder(const std::string& a, const std::string& b)
{
    return bare(a) == bare(b);
}

std::string gui::homeFolder()
{
#ifdef _WIN32
    const wchar_t* home = _wgetenv(L"USERPROFILE");
    return home ? bare(toUtf8(home)) : "";
#else
    const char* home = std::getenv("HOME");
    return home ? bare(home) : "";
#endif
}

std::string gui::underHome(const std::string& path, const std::string& home)
{
    if (home.empty() || path.compare(0, home.size(), home) != 0)
        return path;
    const std::string rest = path.substr(home.size());
    return rest.empty() || rest.find_first_of(SLASHES) == 0 ? "~" + rest : path;
}

std::string gui::withoutHome(const std::string& text, const std::string& home)
{
    // Programs write a path with either slash, a quoted one with two of them,
    // and Windows takes any case.
    // The folder of all homes is a link into /var on some systems, and programs write either.
    std::string pattern = home.compare(0, 1, "/") == 0 ? "(?:/var)?" : "";
    size_t names        = 0;
    for (char c : home)
    {
        if (c == '/' || c == '\\')
        {
            if (pattern.empty() || pattern.back() != '+')
                pattern += R"([\\/]+)";
            continue;
        }
        names += pattern.empty() || pattern.back() == '+';
        if (std::strchr("^$.*+?()[]{}|", c))
            pattern += '\\';
        pattern += c == '+' ? std::string("x2b") : std::string(1, c);
    }
    if (names < 2)
        return text; // none, or a folder that says nothing about a person
    if (pattern.back() == '+')
        pattern.erase(pattern.rfind('['));
    return std::regex_replace(text, std::regex(pattern + R"((?![\w.-]))", std::regex::icase), "~");
}

std::string gui::typedPath(const std::string& text, const std::string& home, bool wsl)
{
    const std::string path = unquoted(trimmed(text));
    if (wsl)
    {
        const std::string mounted = fromWindows(path);
        if (!mounted.empty())
            return mounted;
    }
    const bool atHome = path[0] == '~' && (path.size() == 1 || path.find_first_of(SLASHES) == 1);
    return atHome && !home.empty() ? bare(home) + path.substr(1) : path;
}

#ifndef _WIN32
namespace
{
// WSL gives each program the distribution's name, and has a kernel of Microsoft's.
bool looksLikeWsl()
{
    const char* distribution = std::getenv("WSL_DISTRO_NAME");
    if (distribution && *distribution)
        return true;
    std::string kernel;
    std::ifstream("/proc/sys/kernel/osrelease") >> kernel;
    return gui::lower(kernel).find("microsoft") != std::string::npos;
}
} // namespace
#endif

bool gui::inWsl()
{
#ifdef _WIN32
    return false;
#else
    static const bool it = looksLikeWsl(); // it stays so
    return it;
#endif
}
