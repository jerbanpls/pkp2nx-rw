// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

// Controls and style of the desktop app, built on borealis views. The app is
// used with a mouse and a keyboard, so sizes are fixed and nothing shows
// gamepad hints.

// borealis views and nanovg
#include <borealis.hpp>

#include <cstdint>    // glyph codepoints
#include <functional> // click and change handlers
#include <string>
#include <vector>

union SDL_Event; // from SDL, only referred to

namespace o2n::desk
{

// ---- look ------------------------------------------------------------------

// The palette.
namespace color
{
// surfaces
NVGcolor window(), panel(), field(), hover(), line();
// text, from the strongest to the faintest
NVGcolor text(), text2(), text3();
// the accent, under the pointer, and text on it
NVGcolor accent(), accentHover(), onAccent();
// states
NVGcolor ok(), warn(), bad();
// c with its opacity scaled by a
NVGcolor alpha(NVGcolor c, float a);
} // namespace color

// Spacing between things, in pixels.
namespace gap
{
constexpr float xs = 4, s = 8, m = 12, l = 16, xl = 24, xxl = 32;
}

// Text sizes.
namespace size
{
constexpr float caption = 12, body = 14, lead = 16, title = 22;
}

// Shapes and measures of controls.
constexpr float RADIUS            = 10; // corners of panels
constexpr float CONTROL_RADIUS    = 7;  // corners of controls
constexpr float CONTROL_HEIGHT    = 34;
constexpr float LINE_HEIGHT       = 20; // of running text
constexpr float BUTTON_PAD        = gap::m; // left and right of a label
constexpr float BUTTON_WIDTH      = 192;    // the usual button
constexpr float BUTTON_WIDTH_WIDE = 2 * BUTTON_WIDTH + gap::s; // two and a gap
constexpr float TAB_WIDTH         = 120;
constexpr float TAB_WIDTH_WIDE    = BUTTON_WIDTH;
constexpr float PAGE_MAX_WIDTH    = 1040; // a page's column

// ---- the window ------------------------------------------------------------

// Once, after borealis has its fonts.
void install();

// guard says whether the window may close now.
void setCloseGuard(std::function<bool()> guard); // asked before closing
void closeWindow();

bool dialogOpen();
// What Escape does when no dialog or field takes it.
void setEscapeHandler(std::function<void()> f);

// Per frame: before drawing the page, and what lies on top of it.
void beginFrame(brls::View* root);
void drawOverlay(NVGcontext* vg, brls::View* root);

// ---- focus and pointer -----------------------------------------------------

// True once the keyboard is in use; only then is the focus ring drawn.
bool focusVisible();
void drawFocusRing(NVGcontext* vg, float x, float y, float w, float h, float radius);
// Where borealis' focus is left while no control has it.
void setParkingFocus(brls::View* v);
bool hovered(brls::View* v); // the pointer is over v

// A view with a tooltip.
struct Tipped
{
    virtual ~Tipped() = default;
    std::string tip; // empty: none
};

// ---- text and icons --------------------------------------------------------

// The fonts.
enum class Face
{
    Regular,
    SemiBold,
    Mono, // fixed width
};

// nanovg's handle of a font
int fontId(Face f);

// A label in one of our fonts.
// Its size and colour are a Label's own.
class Text : public brls::Label
{
  public:
    Text(const std::string& value, float size, NVGcolor c, Face face);
    void setFace(Face face);
};

// Makers of Text: the general one, and one per role.
Text* text(const std::string& value, float size = size::body, NVGcolor c = color::text(),
           Face face = Face::Regular);
Text* pageTitle(const std::string& value); // the large one atop a page
Text* heading(const std::string& value);   // of a section
Text* body(const std::string& value);      // running text
Text* caption(const std::string& value);   // small print

// The path with the home folder written short.
std::string homeShort(const std::string& path);

// A file path on one line, fitted to the room there is.
// The whole path is in the tip when it is cut.
class PathText : public brls::View, public Tipped
{
  public:
    explicit PathText(const std::string& path = "", float size = size::body,
                      NVGcolor c = color::text2());
    void setPath(const std::string& path);
    void setColor(NVGcolor c);
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override;

  private:
    std::string path; // as given
    float fontSize;
    NVGcolor textColor;
};

// Codepoints of the icon font.
namespace glyph
{
// states of a step
constexpr uint32_t CHECK    = 0xe86c; // done
constexpr uint32_t ERROR    = 0xe000;
constexpr uint32_t WARN     = 0xe002;
constexpr uint32_t TODO     = 0xe836; // open circle
constexpr uint32_t NEXT     = 0xe837; // marked circle
constexpr uint32_t BUSY     = 0xe627;
constexpr uint32_t TICK     = 0xe5ca;
constexpr uint32_t BANG     = 0xe645;
// moving around
constexpr uint32_t BACK     = 0xe5c4;
constexpr uint32_t CHEVRON  = 0xe5cc;
constexpr uint32_t EXPAND   = 0xe5cf;
constexpr uint32_t COLLAPSE = 0xe5ce;
// the sections of the app
constexpr uint32_t GAMES    = 0xe338;
constexpr uint32_t SETUP    = 0xe869;
constexpr uint32_t CONSOLE  = 0xe1e0;
constexpr uint32_t ACTIVITY = 0xe896;
constexpr uint32_t SETTINGS = 0xe8b8;
// actions
constexpr uint32_t FOLDER   = 0xe2c7;
constexpr uint32_t DOWNLOAD = 0xf090;
constexpr uint32_t REFRESH  = 0xe5d5;
} // namespace glyph

// Draws one glyph centred on (cx, cy).
void drawGlyph(NVGcontext* vg, uint32_t codepoint, float cx, float cy, float size, NVGcolor c);

// A view that is one glyph.
class Icon : public brls::View, public Tipped
{
  public:
    Icon(uint32_t codepoint, float size, NVGcolor c);
    void setIcon(uint32_t codepoint, NVGcolor c); // another glyph
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override;

  private:
    uint32_t codepoint;
    float iconSize;
    NVGcolor iconColor;
};

// ---- things to click -------------------------------------------------------

// The base of all of them: a box that runs onClick.
// onClick runs after the frame, as it may remove views.
class Pressable : public brls::Box, public Tipped
{
  public:
    explicit Pressable(std::function<void()> onClick = {});
    ~Pressable() override;
    // replaces the handler
    void setOnClick(std::function<void()> f)
    {
        onClick = std::move(f);
    }
    virtual void setEnabled(bool on);
    bool isEnabled() const
    {
        return enabled;
    }
    void click(); // as if the user had
    // No clicks for that long, for a button that just took another's place.
    void hold(double seconds);

  protected:
    void allow(bool on); // enabled and what follows from it
    bool enabled = true;  // takes clicks
    bool pressed = false; // button held down on it
    std::function<void()> onClick;

  private:
    void clickSoon();     // run onClick after this frame
    double heldUntil = 0; // see hold()
};

// How much a button stands out.
enum class Kind
{
    Primary,   // the page's main action
    Secondary, // the usual one
    Ghost,     // no box
    Danger,    // destroys something
};

// A button with a label, in one of two widths.
// (a longer label gets the wide one)
class Button : public Pressable
{
  public:
    Button(const std::string& label, Kind kind, std::function<void()> onClick);
    void setLabel(const std::string& label);
    void setKind(Kind kind);
    void setEnabled(bool on) override; // greys it too
    void setSelected(bool on);         // the chosen one of a group
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override;

  private:
    friend class Segmented;
    void joinGroup(float width); // becomes a part of a Segmented
    void restyle();              // colours from the state
    void fit();                  // width from the label
    Text* label;
    Kind kind;
    bool selected = false;
    bool inGroup  = false; // part of a Segmented
};

// A new button, and switching one on or off.
Button* button(const std::string& label, Kind kind, std::function<void()> onClick);
void enable(Button* b, bool on);

// Buttons side by side, wrapping onto further lines.
// All its buttons get the same width.
class ButtonRow : public brls::Box
{
  public:
    explicit ButtonRow(int cells = 0);
    void add(brls::View* b);
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override;

  private:
    void keepLines(int lines); // height for that many
    int cells;                 // places it holds open, filled or not
    float laidFor = -1;        // width last laid out for
};

// A box to tick with its label.
class Check : public Pressable
{
  public:
    Check(const std::string& label, bool on, std::function<void(bool)> onChange = {});
    void setChecked(bool on); // without calling onChange
    bool isChecked() const
    {
        return checked;
    }
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override;

  private:
    bool checked;
    std::function<void(bool)> onChange; // after a click
};

// A clickable entry of a list; its content is added to it as to a box.
// Highlights under the pointer.
class Row : public Pressable
{
  public:
    explicit Row(std::function<void()> onClick);
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override;
};

// One of several, as joined buttons.
class Segmented : public brls::Box
{
  public:
    Segmented(const std::vector<std::string>& labels, int chosen,
              std::function<void(int)> onChange);
    void setChosen(int i); // index into labels
    void setEnabled(bool on);

  private:
    std::vector<Button*> buttons;       // one per label
    int chosen;                         // index of the selected one
    std::function<void(int)> onChange;
};

// ---- typing ----------------------------------------------------------------

// The editing of one line, without any drawing. caret counts bytes; all means
// the whole line is selected.
struct EditLine
{
    std::string text;
    size_t caret = 0;
    bool all     = false;

    void set(const std::string& s);  // new text, caret at its end
    void selectAll();
    void type(const std::string& s); // inserts, or replaces the selection
    void erase(bool before);         // backspace (true) or delete
    void moveTo(size_t at);          // caret to a byte position
    void step(bool back);            // one character left or right
};

// The field a line is typed into.
// The editing itself is EditLine's.
class TextField : public brls::View
{
  public:
    explicit TextField(const std::string& placeholder = "");
    ~TextField() override;
    void setText(const std::string& value);
    const std::string& getText() const
    {
        return line.text;
    }
    void setSecret(bool secret); // show dots, as for a password
    void setPlaceholder(const std::string& text); // grey hint when empty
    void onCommit(std::function<void(const std::string&)> f); // edit kept
    void onEnter(std::function<void()> f);                    // Enter pressed
    void setEnabled(bool on);
    // Editing starts at the click, and ends keeping the text or not.
    void beginEdit(float clickX = -1); // < 0: no click
    void endEdit(bool keep);
    bool isEditing() const;
    // Input while editing: a key, and typed characters.
    bool handleKey(const SDL_Event& e); // true: used up
    void handleText(const char* utf8);
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override;

  private:
    static constexpr float TEXT_INSET = 10; // from the field's left edge
    std::string shown() const;    // the text, or dots
    size_t caretFromX(float x);   // byte position under a click
    void drawLine(NVGcontext* vg, float left, float middle, float room);
    void paste();                 // from the clipboard
    void leave();                 // gives up the keyboard

    EditLine line;
    std::string before, placeholder; // before: the text Escape restores
    bool secret  = false;
    bool enabled = true;  // takes clicks
    float scroll = 0; // text shifted left by this much
    float lastX  = 0; // x of the last draw
    std::function<void(const std::string&)> commit;
    std::function<void()> enter;
};

// A path to type, with a Browse button beside it.
class PathField : public brls::Box
{
  public:
    using Take = std::function<void(const std::string&)>;

    // `browse` opens the system's chooser and gives what was chosen to the function it gets.
    // `take` gets a path that was typed or chosen; a typed one may be empty.
    PathField(const std::string& placeholder, std::function<void(Take)> browse, Take take);

    TextField* const field;
    Button* const browse;
};

// ---- progress --------------------------------------------------------------

class ProgressBar : public brls::View
{
  public:
    ProgressBar();
    void setFraction(float f); // 0 to 1, negative: unknown
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override;

  private:
    float fraction = 0;
};

// What is going on, as text, or as a bar with a line of text.
class StatusLine : public brls::View, public Tipped
{
  public:
    explicit StatusLine(int lines = 1);
    void clear();
    void setText(const std::string& text, NVGcolor c);
    void setProgress(float fraction, const std::string& text);
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override;

  private:
    int lines;          // the most lines of text
    std::string value;  // the text
    NVGcolor textColor{};
    bool progress  = false; // a bar is shown
    float fraction = 0;     // of that bar
};

// ---- layout ----------------------------------------------------------------

// Plain boxes and fillers.
brls::Box* vbox();
brls::Box* hbox();
brls::Box* panel();    // a box with the panel look
brls::View* spacer();  // takes the room left
brls::View* divider(); // a thin line

// Adds v; before is the gap to the view above it, if any.
void add(brls::Box* box, brls::View* v, float before = 0);
// Removes the box's views, but keep.
void clear(brls::Box* box, brls::View* keep = nullptr);

// A page: a fixed header above a scrolling column.
struct Page
{
    brls::View* root;
    brls::Box* header;
    brls::Box* column;
    brls::ScrollingFrame* scroller;
};

// stickToEnd: keep the end in view as content is added.
Page page(bool stickToEnd = false, float maxWidth = PAGE_MAX_WIDTH);

// What pageHead() puts into a header.
struct PageHead
{
    brls::View* back;   // the back button
    Text* title;
    brls::Box* actions; // room for buttons at the right
    Text* meta;         // a second line, with withMeta
};

PageHead pageHead(brls::Box* header, const std::string& title, bool withMeta = false,
                  std::function<void()> back = {}, const std::string& backTip = "");

// Two boxes, beside each other from breakpoint on, else side under main.
// main is the first of the two.
class Columns : public brls::Box
{
  public:
    Columns(float breakpoint, float sideWidth = 0, float stackGap = 24);
    brls::Box* main;
    brls::Box* side;
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override;

  private:
    void arrange(bool wide);
    float breakpoint, sideWidth, stackGap; // sideWidth 0: equal halves
    bool wide = false;                     // the present arrangement
};

// Several pages of which one is shown.
class Stack : public brls::Box
{
  public:
    Stack();
    void addPage(brls::View* v);
    void showPage(size_t i); // in the order added

  private:
    std::vector<brls::View*> pages;
};

// ---- dialogs ---------------------------------------------------------------

// A question that lies on the page and has the keyboard until it is answered.
struct Dialog
{
    std::string title;
    std::string message; // under the title, when there is one
    std::string yes;     // the labels of the two buttons
    std::function<void()> onYes = {};
    std::string no              = "Cancel"; // empty: there is only the other
    Kind look                   = Kind::Primary; // of the yes button
    // Whether Enter alone means yes. It never does where yes destroys something.
    bool enterYes       = true;
    float width         = 460;
    brls::View* content = nullptr;   // more than text, below the message
    // Called with either answer while the content still exists; onYes comes after it is gone.
    std::function<void()> read = {};

    void open();
};

// The dialogs most pages need: a question, a message to acknowledge, a line to type.
void confirm(const std::string& title, const std::string& message, const std::string& yes,
             std::function<void()> onYes, bool danger = false, bool enterYes = true);
void alert(const std::string& title, const std::string& message);
void ask(const std::string& title, const std::string& current, const std::string& ok,
         std::function<void(const std::string&)> done);

} // namespace o2n::desk
