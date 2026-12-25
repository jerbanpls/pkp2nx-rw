// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// What the pages of the settings app are built from, and the start that both apps share.
#pragma once

#include <borealis.hpp>
#include <functional>
#include <initializer_list>
#include <string>

namespace o2n::ui
{

// ---- The look ----

// The colours by what they are for.
struct Palette
{
    // surfaces, from the furthest back
    NVGcolor background = nvgRGB(17, 21, 27);
    NVGcolor card       = nvgRGB(24, 30, 38);
    NVGcolor raised     = nvgRGB(32, 40, 52);
    NVGcolor stroke     = nvgRGB(39, 49, 63);
    // writing
    NVGcolor text      = nvgRGB(237, 241, 245);
    NVGcolor secondary = nvgRGBA(237, 241, 245, 165);
    // marks
    NVGcolor accent = nvgRGB(56, 189, 248);
    NVGcolor good   = nvgRGB(52, 211, 153);
    NVGcolor warn   = nvgRGB(251, 191, 36);
    NVGcolor bad    = nvgRGB(248, 113, 113);
};
inline const Palette color;

// Space at the sides of a page, and inside a card or under a setting.
constexpr float SIDE  = 88.0f;
constexpr float INSET = 20.0f;

// ---- The start of the app ----

// -d on the command line: borealis tells more in its log.
void readArguments(int argc, char* argv[]);
// Starts borealis with this language and opens the window. False, with a line in the log, when
// it cannot.
bool openWindow(const std::string& locale);
// Gives borealis our colours and sizes. After the window is open and before the first page.
void applyStyle();

// ---- Views to build a page from ----

// What goes into a box, from its start to its end.
using Views = std::initializer_list<brls::View*>;

brls::Box* column(Views inside = {});
brls::Box* row(Views inside = {});
// A column on a surface of its own.
brls::Box* card(Views inside = {});

brls::Label* text(const std::string& words, float size = 20.0f, const NVGcolor& ink = color.text);
// Grey text that wraps.
brls::Label* note(const std::string& words, float size = 16.0f);
// The title over a part of a page.
brls::Header* section(const std::string& title);
// A word or two in a coloured frame.
brls::Box* pill(const std::string& words, const NVGcolor& ink);

enum class ButtonKind
{
    Primary,
    Plain,
    Danger,
};

// Without a width it is as wide as its place lets it be.
brls::Button* button(const std::string& label, ButtonKind kind, std::function<void()> onClick,
                     float width = brls::View::AUTO);

// The same view with this much room above it.
template <class AnyView>
AnyView* spaced(float above, AnyView* view)
{
    view->setMarginTop(above);
    return view;
}

// A tab's content: scrolls, also over parts that cannot take the focus.
class Page : public brls::ScrollingFrame
{
  public:
    Page();
    void add(Views views);

    brls::View* getDefaultFocus() override;
    brls::View* getNextFocus(brls::FocusDirection towards, brls::View* from) override;

    brls::Box* const content = column();

  private:
    bool goVertically(bool down);
    bool hasNeighbour(brls::View* from, bool down);
    bool scroll(bool down);
};

// ---- Settings and dialogs ----

// One setting: its cell, the note under it, and a line below both.
class Setting : public brls::Box
{
  public:
    explicit Setting(brls::DetailCell* cell);
    // What the note says now; nothing takes no room.
    void say(const std::string& words, const NVGcolor& ink = color.secondary);

  private:
    brls::Label* remark;
};

// Something to know, with one button to close it. The title may be empty.
void alert(const std::string& title, const std::string& message);
void confirm(const std::string& message, const std::string& yes, std::function<void()> onYes);
void toast(const std::string& message);
} // namespace o2n::ui
