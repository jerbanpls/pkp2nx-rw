// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "paths.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <regex>

namespace o2n::gui
{
namespace
{

std::string trimWs(const std::string& s)
{
    auto isWs = [](unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    size_t a  = 0;
    while (a < s.size() && isWs(static_cast<unsigned char>(s[a])))
        ++a;
    size_t b = s.size();
    while (b > a && isWs(static_cast<unsigned char>(s[b - 1])))
        --b;
    return s.substr(a, b - a);
}

bool isSlash(char c)
{
    return c == '/' || c == '\\';
}

bool startsWithNoCase(const std::string& s, size_t offset, const char* prefix)
{
    size_t i = 0;
    while (prefix[i] != '\0')
    {
        if (offset + i >= s.size())
            return false;
        unsigned char a = static_cast<unsigned char>(s[offset + i]);
        unsigned char b = static_cast<unsigned char>(prefix[i]);
        if (std::tolower(a) != std::tolower(b))
            return false;
        ++i;
    }
    return true;
}

std::string normalizeSlashesTrim(std::string s)
{
    std::replace(s.begin(), s.end(), '\\', '/');
    size_t a = 0;
    while (a < s.size() && s[a] == '/')
        ++a;
    size_t b = s.size();
    while (b > a && s[b - 1] == '/')
        --b;
    return s.substr(a, b - a);
}

} // namespace

std::string withoutHome(const std::string& text, const std::string& home)
{
    // Programs write a path with either slash, a quoted one with two of them,
    // and Windows takes any case.
    std::string pattern;
    size_t names = 0;
    for (char c : home)
    {
        if (isSlash(c))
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

std::string typedPath(const std::string& text, const std::string& home, bool wsl)
{
    std::string p = trimWs(text);
    if (p.empty())
        return {};

    if (p.size() >= 2 && (p.front() == '"' || p.front() == '\'') && p.front() == p.back())
    {
        p = trimWs(p.substr(1, p.size() - 2));
        if (p.empty())
            return {};
    }

    if (wsl)
    {
        if (p.size() >= 2 && std::isalpha(static_cast<unsigned char>(p[0])) && p[1] == ':' &&
            (p.size() == 2 || isSlash(p[2])))
        {
            char drive = static_cast<char>(std::tolower(static_cast<unsigned char>(p[0])));
            std::string rest = normalizeSlashesTrim(p.substr(2));
            std::string out  = std::string("/mnt/") + drive;
            if (!rest.empty())
                out += "/" + rest;
            return out;
        }

        if (p.size() > 2 && isSlash(p[0]) && isSlash(p[1]))
        {
            size_t hostLen = 0;
            if (startsWithNoCase(p, 2, "wsl.localhost"))
                hostLen = 13;
            else if (startsWithNoCase(p, 2, "wsl$"))
                hostLen = 4;

            if (hostLen > 0 && p.size() > 2 + hostLen && isSlash(p[2 + hostLen]))
            {
                size_t distroStart = 2 + hostLen + 1;
                size_t slashPos    = distroStart;
                while (slashPos < p.size() && !isSlash(p[slashPos]))
                    ++slashPos;
                std::string rest =
                    slashPos < p.size() ? normalizeSlashesTrim(p.substr(slashPos)) : std::string{};
                return "/" + rest;
            }
        }
    }

    if (!home.empty() && p[0] == '~' && (p.size() == 1 || isSlash(p[1])))
    {
        std::string h = home;
        while (h.size() > 1 && isSlash(h.back()))
            h.pop_back();
        return h + p.substr(1);
    }

    return p;
}

bool inWsl()
{
#ifdef _WIN32
    return false;
#else
    static const bool detected = []() {
        const char* distro = std::getenv("WSL_DISTRO_NAME");
        if (distro && distro[0] != '\0')
            return true;
        std::ifstream f("/proc/sys/kernel/osrelease");
        if (!f)
            return false;
        std::string line;
        std::getline(f, line);
        std::transform(line.begin(), line.end(), line.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return line.find("microsoft") != std::string::npos;
    }();
    return detected;
#endif
}

std::string typedPath(const std::string& text)
{
#ifdef _WIN32
    const char* envHome = std::getenv("USERPROFILE");
#else
    const char* envHome = std::getenv("HOME");
#endif
    return typedPath(text, envHome ? envHome : "", inWsl());
}

} // namespace o2n::gui
