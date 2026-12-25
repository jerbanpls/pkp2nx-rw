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

// A colored surface, what is written on it, and the same for lines that matter less.
struct Surface
{
    NVGcolor fill, ink, soft;
};

// The colors by what they are for.
struct Palette
{
    // surfaces, from the furthest back
    NVGcolor bar;        // over and beside the page
    NVGcolor background;
    NVGcolor card;
    NVGcolor raised;
    NVGcolor lit;        // raised, and chosen or under the pointer
    NVGcolor stroke;
    // writing, from the strongest to the faintest
    NVGcolor text;
    NVGcolor secondary;
    NVGcolor faint;
    // the main button: its surface, the same under the pointer, the writing on it
    NVGcolor action;
    NVGcolor actionLit;
    NVGcolor onAction;
    // marks and writing that stand out on a surface
    NVGcolor accent;
    NVGcolor good;
    NVGcolor warn;
    NVGcolor bad;
    // tiles: the one that matters most, two that stand out, and the others
    Surface main, sea, warm, quiet, plain;
};
// The palette in use. It is filled by applyStyle, so nothing may copy a color before that.
extern Palette color;

// Which palette: the one the system asks for, or always the same.
enum class Look
{
    System,
    Light,
    Dark,
};
// "light" and "dark" as they stand in a settings file; anything else is System.
Look lookFrom(const std::string& word);

// Space at the sides of a page, and inside a card or under a setting.
constexpr float SIDE  = 88.0f;
constexpr float INSET = 20.0f;

// ---- The start of the app ----

// -d on the command line: borealis tells more in its log.
void readArguments(int argc, char* argv[]);
// Starts borealis with this language and opens the window. False, with a line in the log, when
// it cannot.
bool openWindow(const std::string& locale);
// Gives borealis our colors and sizes. After the window is open and before the first page.
void applyStyle(Look look = Look::System);

// ---- Views to build a page from ----

// What goes into a box, from its start to its end.
using Views = std::initializer_list<brls::View*>;

brls::Box* column(Views inside = {});
brls::Box* row(Views inside = {});
// A column on a surface of its own.
brls::Box* card(Views inside = {});

brls::Label* text(const std::string& words, float size = 20.0f, const NVGcolor& ink = color.text);
// The same, bolder. The console has no bold font.
brls::Label* headline(const std::string& words, float size, const NVGcolor& ink = color.text);
// Gray text that wraps.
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

    // The first view that can be selected; the page itself when it has none and is worth scrolling.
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

// Something to know, with one button to close it. The title may be empty. With `then` only the
// button closes it, and `then` is next.
void alert(const std::string& title, const std::string& message, std::function<void()> then = nullptr);
void confirm(const std::string& message, const std::string& yes, std::function<void()> onYes);
// Two ways to go on. Closing it with B is neither.
void decide(const std::string& message, const std::string& no, std::function<void()> onNo,
            const std::string& yes, std::function<void()> onYes);
// A short message at the edge of the screen that goes away by itself.
void toast(const std::string& message);

// Keeps the console from going to sleep by itself during long work: true when it begins, false when
// it ends. It may sleep again once all that began has ended.
void stayAwake(bool on);
} // namespace o2n::ui
