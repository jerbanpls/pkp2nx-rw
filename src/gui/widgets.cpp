// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "widgets.hpp"

#include "paths.hpp"

#include <cstdio>
#include <cstdlib>

using namespace o2n;
using namespace o2n::gui;

namespace
{

bool isHomeBoundaryBefore(char c)
{
    return c == ' ' || c == '\n' || c == '(';
}

bool isHomeBoundaryAfter(char c)
{
    return c == '/' || c == '\\';
}

} // namespace

std::string gui::decimalBytes(double bytes)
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

std::string gui::consoleSize(double bytes)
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
std::string amount(const Progress& p)
{
    if (p.total <= 0.0)
        return {};
    if (p.unit == "bytes")
        return decimalBytes(p.done) + " of " + decimalBytes(p.total);
    char numbers[96];
    std::snprintf(numbers, sizeof(numbers), "%.0f of %.0f", p.done, p.total);
    return p.unit.empty() ? numbers : numbers + (" " + p.unit);
}
} // namespace

// "Copying: 3 of 8 files, 2 min left", or what of it there is.
std::string gui::progressText(const Progress& p, const std::string& silent)
{
    const std::string count = amount(p);
    const std::string now   = p.text + (p.text.empty() || count.empty() ? "" : ": ") + count;
    if (now.empty())
        return silent;
    return p.left.empty() ? now : now + ", " + p.left;
}

// Every mention of the home folder becomes ~.
std::string gui::tidy(const std::string& text)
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

std::string gui::sentence(const std::string& s)
{
    std::string out = s;
    while (!out.empty() && (out.back() == ' ' || out.back() == '\n'))
        out.pop_back();
    if (out.empty())
        return out;
    // A file's name in front stays as it is.
    const std::string first = out.substr(0, out.find(' '));
    const bool isName       = first.find_first_of("._/\\") < first.size() - 1;
    if (!isName && out[0] >= 'a' && out[0] <= 'z')
        out[0] = static_cast<char>(out[0] - ('a' - 'A'));
    char last = out.back();
    if (last != '.' && last != '?' && last != '!' && last != ':' && last != ')')
        out.push_back('.');
    return out;
}

std::string gui::capital(const std::string& s)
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

std::string gui::errorText(const Task& t)
{
    const std::string what = sentence(t.trouble.text), fix = sentence(t.trouble.fix);
    return tidy(t.trouble.fix.empty() ? what : what + "\n" + fix);
}

void gui::showIf(brls::View* v, bool on)
{
    v->setVisibility(on ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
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

    showIf(this, false);
}

void Problem::set(const Task* failed)
{
    const Trouble none;
    const Trouble& trouble = failed ? failed->trouble : none;
    const std::string what = tidy(sentence(trouble.text)), fix = tidy(sentence(trouble.fix));
    whatText->setText(what);
    fixText->setText(fix);
    showIf(fixText, !fix.empty());
    showIf(this, !what.empty() || !fix.empty());
}

bool gui::isNumber(const std::string& text, int lo, int hi)
{
    if (text.empty() || text.size() > 6 || text.find_first_not_of("0123456789") != std::string::npos)
        return false;
    const int n = std::stoi(text);
    return n >= lo && n <= hi;
}

brls::Box* gui::formRow(const std::string& label, bool first)
{
    auto* row = desk::hbox();
    if (!first)
        row->setMarginTop(desk::gap::m);
    auto* words = desk::add(row, new desk::Text(label, desk::size::body, desk::color::text2()));
    words->setWidth(112.0f);
    words->setShrink(0.0f);
    return row;
}

void gui::updateTaskNote(const Task& t, desk::StatusLine* status, Problem* prob,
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
        status->setProgress(t.progress.share(), progressText(t.progress));
    else if (t.ran && !t.ok && t.trouble.code == "stopped")
        status->setText("Stopped.", desk::color::text2());
    else if (t.ran && t.ok)
        status->setText(okText, desk::color::ok());
    else
        status->clear();
}
