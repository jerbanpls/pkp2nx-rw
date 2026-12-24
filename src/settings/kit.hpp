// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include <borealis.hpp>
#include <functional>
#include <string>

namespace o2n::ui
{

// ---- The look: colours, spacing, theme ----

namespace color
{
// Surfaces, from the furthest back.
NVGcolor background();
NVGcolor card();
NVGcolor raised();
NVGcolor stroke();
// Writing and marks.
NVGcolor text();
NVGcolor secondary();
NVGcolor accent();
NVGcolor good();
NVGcolor warn();
NVGcolor bad();
} // namespace color

// Space at the sides of a page, and inside a card or under a setting.
constexpr float SIDE  = 88.0f;
constexpr float INSET = 20.0f;

// ---- The start of the app ----

// -d on the command line: borealis tells more in its log.
void readArguments(int argc, char* argv[]);
// Starts borealis with this language and opens the window. False, with a line in the log, when
// it cannot.
bool openWindow(const std::string& locale);
// Puts the colours and sizes into borealis' theme and style; both apps are dark.
void applyStyle();

// ---- Views to build a page from ----

brls::Label* text(const std::string& value, float size = 20.0f, NVGcolor c = color::text());
// Grey text that wraps.
brls::Label* note(const std::string& value, float size = 16.0f);
brls::Header* section(const std::string& title);
brls::Box* row();
brls::Box* column();
brls::Box* card();
brls::Box* pill(const std::string& value, NVGcolor c);

enum class ButtonKind
{
    Primary,
    Plain,
    Danger,
};

brls::Button* button(const std::string& label, ButtonKind kind, std::function<void()> onClick);

// A tab's content: scrolls, also over parts that cannot take the focus.
class Page : public brls::ScrollingFrame
{
  public:
    brls::Box* content = nullptr;

    Page();
    brls::View* getDefaultFocus() override;
    brls::View* getNextFocus(brls::FocusDirection direction, brls::View* currentView) override;

  private:
    bool handleVertical(brls::FocusDirection direction);
    bool stepScroll(int sign);

    // Whether a view has a neighbour above or below in this page. While it is asked, the question
    // must not leave the page: when it comes to the page itself, there is none.
    bool hasNeighbour(brls::View* view, brls::FocusDirection direction);
    enum class Search
    {
        None,
        Running,
        AtEdge,
    } search = Search::None;
};

// ---- Settings and dialogs ----

// One setting: its cell and the note under it.
struct Setting
{
    std::function<void()> refresh;
    brls::DetailCell* cell = nullptr;
    brls::Label* noteLabel = nullptr;
};

void addSetting(brls::Box* box, Setting& s);
void setNote(Setting& s, const std::string& value, NVGcolor c = color::secondary());

void alert(const std::string& title, const std::string& message);
void confirm(const std::string& message, const std::string& yes, std::function<void()> onYes);
void toast(const std::string& message);
} // namespace o2n::ui
