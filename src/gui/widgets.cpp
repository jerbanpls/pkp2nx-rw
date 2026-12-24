// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "widgets.hpp"

#include <cstdio>
#include <cstdlib>

namespace o2n::gui
{
namespace
{

std::string decimalBytes(double bytes)
{
    char buf[64];
    if (bytes >= 1e9)
        std::snprintf(buf, sizeof(buf), "%.2f GB", bytes / 1e9);
    else if (bytes >= 1e6)
        std::snprintf(buf, sizeof(buf), "%.0f MB", bytes / 1e6);
    else
    {
        double kb = bytes / 1e3;
        if (bytes > 0.0 && kb < 1.0)
            kb = 1.0;
        std::snprintf(buf, sizeof(buf), "%.0f KB", kb);
    }
    return buf;
}

bool isHomeBoundaryBefore(char c)
{
    return c == ' ' || c == '\n' || c == '(';
}

bool isHomeBoundaryAfter(char c)
{
    return c == '/' || c == '\\';
}

} // namespace

std::string consoleSize(double bytes)
{
    constexpr double kb = 1024.0;
    constexpr double mb = kb * 1024.0;
    constexpr double gb = mb * 1024.0;
    char buf[64];
    if (bytes >= gb)
        std::snprintf(buf, sizeof(buf), "%.1f GB", bytes / gb);
    else if (bytes >= mb)
        std::snprintf(buf, sizeof(buf), "%.1f MB", bytes / mb);
    else
        std::snprintf(buf, sizeof(buf), "%.0f KB", bytes / kb);
    return buf;
}

std::string progressText(const Task& t)
{
    std::string out = t.text;
    if (t.total > 0.0)
    {
        std::string counts;
        if (t.unit == "bytes")
        {
            counts = decimalBytes(t.done) + " of " + decimalBytes(t.total);
        }
        else
        {
            char buf[96];
            std::snprintf(buf, sizeof(buf), "%.0f of %.0f", t.done, t.total);
            counts = buf;
            if (!t.unit.empty())
                counts += " " + t.unit;
        }
        out = out.empty() ? counts : (out + ": " + counts);
    }

    if (!t.left.empty() && !out.empty())
        out += ", " + t.left;

    return out.empty() ? "Working\u2026" : out;
}

float progressFraction(const Task& t)
{
    if (t.total > 0.0)
        return static_cast<float>(t.done / t.total);
    return -1.0f;
}

std::string tidy(const std::string& text)
{
#ifdef _WIN32
    const char* rawHome = std::getenv("USERPROFILE");
#else
    const char* rawHome = std::getenv("HOME");
#endif
    if (!rawHome)
        return text;
    std::string home(rawHome);
    while (home.size() > 1 && (home.back() == '/' || home.back() == '\\'))
        home.pop_back();
    if (home.size() < 2)
        return text;

    std::string out;
    out.reserve(text.size());
    size_t i = 0;
    while (i < text.size())
    {
        if (i + home.size() <= text.size() && text.compare(i, home.size(), home) == 0)
        {
            bool okBefore = (i == 0) || isHomeBoundaryBefore(text[i - 1]);
            bool okAfter =
                (i + home.size() == text.size()) || isHomeBoundaryAfter(text[i + home.size()]);
            if (okBefore && okAfter)
            {
                out.push_back('~');
                i += home.size();
                continue;
            }
        }
        out.push_back(text[i]);
        ++i;
    }
    return out;
}

std::string sentence(const std::string& s)
{
    std::string out = s;
    while (!out.empty() && (out.back() == ' ' || out.back() == '\n'))
        out.pop_back();
    if (out.empty())
        return out;
    if (out[0] >= 'a' && out[0] <= 'z')
        out[0] = static_cast<char>(out[0] - ('a' - 'A'));
    char last = out.back();
    if (last != '.' && last != '?' && last != '!' && last != ':' && last != ')')
        out.push_back('.');
    return out;
}

std::string capital(const std::string& s)
{
    size_t i = 0;
    while (i < s.size() && s[i] >= 'a' && s[i] <= 'z')
        ++i;
    if (i == 0)
        return s;
    if (i < s.size() && s[i] != ' ' && s[i] != ',')
        return s;
    std::string out = s;
    out[0]          = static_cast<char>(out[0] - ('a' - 'A'));
    return out;
}

std::string errorText(const Task& t)
{
    const std::string what = sentence(t.trouble.text), fix = sentence(t.trouble.fix);
    return tidy(t.trouble.fix.empty() ? what : what + "\n" + fix);
}

Problem::Problem() : brls::Box(brls::Axis::COLUMN)
{
    setAlignItems(brls::AlignItems::STRETCH);
    whatText = desk::body("");
    whatText->setTextColor(desk::color::bad());
    addView(whatText);

    fixText = desk::body("");
    fixText->setTextColor(desk::color::text());
    fixText->setMarginTop(desk::gap::xs);
    addView(fixText);

    setVisibility(brls::Visibility::GONE);
}

void Problem::set(const Task* failed)
{
    if (!failed)
        setText("", "");
    else
        setText(failed->trouble.text, failed->trouble.fix);
}

void Problem::setText(const std::string& what, const std::string& fix)
{
    std::string w = tidy(sentence(what));
    std::string f = tidy(sentence(fix));
    whatText->setText(w);
    fixText->setText(f);
    fixText->setVisibility(f.empty() ? brls::Visibility::GONE : brls::Visibility::VISIBLE);
    setVisibility((w.empty() && f.empty()) ? brls::Visibility::GONE : brls::Visibility::VISIBLE);
}

void updateTaskNote(const Task& t, desk::StatusLine* status, Problem* prob,
                    const std::string& okText)
{
    if (!t.running)
    {
        if (t.ran && !t.ok && t.trouble.code != "stopped")
            prob->set(&t);
        else
            prob->set(nullptr);
    }

    if (t.running)
        status->setProgress(progressFraction(t), progressText(t));
    else if (t.ran && !t.ok && t.trouble.code == "stopped")
        status->setText("Stopped.", desk::color::text2());
    else if (t.ran && t.ok)
        status->setText(okText, desk::color::ok());
    else
        status->clear();
}

} // namespace o2n::gui
