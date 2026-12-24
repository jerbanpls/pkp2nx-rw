// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "widgets.hpp"

#include "paths.hpp"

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

namespace
{
// "3 of 8 files"; empty when it is not known how much there is.
std::string amount(const Task& t)
{
    if (t.total <= 0.0)
        return {};
    if (t.unit == "bytes")
        return decimalBytes(t.done) + " of " + decimalBytes(t.total);
    char numbers[96];
    std::snprintf(numbers, sizeof(numbers), "%.0f of %.0f", t.done, t.total);
    return t.unit.empty() ? numbers : numbers + (" " + t.unit);
}
} // namespace

// "Copying: 3 of 8 files, 2 min left", or what of it there is.
std::string progressText(const Task& t)
{
    const std::string count = amount(t);
    const std::string now   = t.text + (t.text.empty() || count.empty() ? "" : ": ") + count;
    if (now.empty())
        return "Working\u2026";
    return t.left.empty() ? now : now + ", " + t.left;
}

float progressFraction(const Task& t)
{
    if (t.total > 0.0)
        return static_cast<float>(t.done / t.total);
    return -1.0f;
}

// Every mention of the home folder becomes ~.
std::string tidy(const std::string& text)
{
    const std::string home = homeFolder();
    if (home.size() < 2)
        return text;
    std::string out;
    size_t from = 0;
    for (size_t at; (at = text.find(home, from)) != std::string::npos;)
    {
        const size_t end = at + home.size();
        const bool whole = (at == 0 || isHomeBoundaryBefore(text[at - 1])) &&
                           (end == text.size() || isHomeBoundaryAfter(text[end]));
        out.append(text, from, at - from);
        out += whole ? '~' : text[at];
        from = whole ? end : at + 1;
    }
    return out.append(text, from);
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
