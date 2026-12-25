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
#include <memory>
#include <optional>
#include <string>
#include <vector>

struct SDL_Keysym; // from SDL, only referred to

namespace o2n::desk
{

// ---- look ------------------------------------------------------------------

// The palette.
namespace color
{
// surfaces
NVGcolor bar(), window(), panel(), field(), lit(), hover(), line();
// text, from the strongest to the faintest
NVGcolor text(), text2(), text3();
// the main button, the same under the pointer, and text on it
NVGcolor action(), actionHover(), onAction();
// marks and text that stand out
NVGcolor accent();
// states
NVGcolor ok(), warn(), bad();
// c with its opacity scaled by a
NVGcolor alpha(NVGcolor c, float a);
}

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
constexpr float CONTROL_HEIGHT    = 34; // of a button, a field, a tab
constexpr float LINE_HEIGHT       = 20; // of running text
constexpr float BUTTON_PAD        = gap::m; // left and right of a label
constexpr float BUTTON_WIDTH      = 192;    // the usual button
constexpr float BUTTON_WIDTH_WIDE = 2 * BUTTON_WIDTH + gap::s; // two of them and the gap
constexpr float PAGE_MAX_WIDTH    = 1040; // a page's column

// ---- drawing ---------------------------------------------------------------

struct Area
{
    float x, y, w, h;

    Area inset(float by) const { return {x + by, y + by, w - 2 * by, h - 2 * by}; }
    float middle() const { return y + h / 2.0f; }
};

void fillBox(NVGcontext* vg, const Area& at, float radius, NVGcolor c);
void strokeBox(NVGcontext* vg, const Area& at, float radius, float thick, NVGcolor c);

enum class Face
{
    Regular,
    SemiBold,
    Mono,  // fixed width
    Icons, // the signs of namespace glyph
};

// Writes and measures in one font. What it changes in nanovg's state (and what
// is changed while it lives) is put back at its end.
class Pen
{
  public:
    // As aligned here, y is the middle of a line.
    Pen(NVGcontext* context, Face face, float size, int align = NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    Pen(const Pen&)            = delete;
    Pen& operator=(const Pen&) = delete;
    ~Pen() { nvgRestore(vg); }

    void ink(NVGcolor c) { nvgFillColor(vg, c); }
    void write(float x, float y, const std::string& s) { nvgText(vg, x, y, s.c_str(), nullptr); }
    // Of the first `bytes` of a text.
    float width(const std::string& s, size_t bytes) const
    {
        return nvgTextBounds(vg, 0, 0, s.c_str(), s.c_str() + bytes, nullptr);
    }
    float width(const std::string& s) const { return width(s, s.size()); }

  private:
    NVGcontext* vg;
};

// Views that draw themselves. borealis hands a place over as four numbers, with
// a style and a frame that nothing here needs; theirs is only paint().
class Drawn : public brls::View
{
  public:
    void draw(NVGcontext* vg, float x, float y, float w, float h, brls::Style, brls::FrameContext*) final
    {
        paint(vg, {x, y, w, h});
    }

  protected:
    virtual void paint(NVGcontext* vg, const Area& at) = 0;
};

// The same for a box, below and above what is in it.
class DrawnBox : public brls::Box
{
  public:
    using brls::Box::Box;
    void draw(NVGcontext* vg, float x, float y, float w, float h, brls::Style look, brls::FrameContext* frame) final
    {
        paintUnder(vg, {x, y, w, h});
        brls::Box::draw(vg, x, y, w, h, look, frame);
        paintOver(vg, {x, y, w, h});
    }

  protected:
    virtual void paintUnder(NVGcontext* vg, const Area& at) {}
    virtual void paintOver(NVGcontext* vg, const Area& at) {}
};

// ---- focus and pointer -----------------------------------------------------

// True once the keyboard is in use; only then is the focus ring drawn.
bool focusVisible();
// Where borealis' focus is left while no control has it.
void setParkingFocus(brls::View* v);
bool hovered(brls::View* v); // the pointer is over v

// The outermost view of a page or a dialog: it follows the pointer, and has the
// tooltips over everything else.
class Root : public DrawnBox
{
  public:
    Root();

  protected:
    void paintUnder(NVGcontext* vg, const Area& at) override;
    void paintOver(NVGcontext* vg, const Area& at) override;
};

// A view has one as a member. What may come after the view's end holds a watch on
// it: that has expired by then.
class Life
{
  public:
    Life() = default;
    Life(const Life&) = delete;
    std::weak_ptr<const bool> watch() const { return lives; }

  private:
    std::shared_ptr<const bool> lives = std::make_shared<bool>(true);
};

// What can have a tooltip, beside being a view.
struct Tipped
{
    std::string tip; // empty: none

    virtual ~Tipped(); // one that is shown goes with it
};

// ---- text and icons --------------------------------------------------------

// A label in one of our fonts.
class Text : public brls::Label
{
  public:
    explicit Text(const std::string& value, float fontSize = size::body, NVGcolor c = color::text(),
                  Face face = Face::Regular);
    void setFace(Face face);
};

// The texts that have a role.
Text* pageTitle(const std::string& value); // the large one atop a page
Text* heading(const std::string& value);   // of a section
Text* body(const std::string& value);      // running text
Text* caption(const std::string& value);   // small print

// The path with the home folder written short.
std::string homeShort(const std::string& path);

// A file path on one line, fitted to the room there is.
// The whole of it is the tooltip.
class PathText : public Drawn, public Tipped
{
  public:
    explicit PathText(const std::string& path, float fontSize = size::body);
    void setPath(const std::string& path) { tip = path; }

    NVGcolor ink = color::text2();

  protected:
    void paint(NVGcontext* vg, const Area& at) override;

  private:
    const float fontSize;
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
// the sections of the app
constexpr uint32_t GAMES    = 0xe338;
constexpr uint32_t SETUP    = 0xe869;
constexpr uint32_t CONSOLE  = 0xe1e0;
constexpr uint32_t ACTIVITY = 0xe896;
constexpr uint32_t SETTINGS = 0xe8b8;
}

// Draws one glyph centred on (cx, cy).
void drawGlyph(NVGcontext* vg, uint32_t codepoint, float cx, float cy, float size, NVGcolor c);

// A square with one glyph as large as itself.
class Icon : public Drawn
{
  public:
    Icon(uint32_t codepoint, float side, NVGcolor c);
    void setIcon(uint32_t codepoint, NVGcolor c);

  protected:
    void paint(NVGcontext* vg, const Area& at) override;

  private:
    uint32_t sign;
    NVGcolor ink;
};

// ---- things to click -------------------------------------------------------

// The base of all of them: a row with an action, what is in it centred.
// It runs after the frame, as it may remove views.
class Pressable : public DrawnBox, public Tipped
{
  public:
    explicit Pressable(std::function<void()> action);
    void setEnabled(bool on);
    bool isEnabled() const
    {
        return enabled;
    }
    void click(); // as if the user had
    // For one that just took another's place under the pointer: it takes no
    // clicks for a moment.
    void settle();

  protected:
    // How it shows that it is on or off: dimmed as a whole, unless it knows better.
    virtual void enabledChanged();
    // Where the focus ring goes for a control in this place.
    virtual Area ringed(const Area& at) const { return at; }
    void paintOver(NVGcontext* vg, const Area& at) override;

    bool enabled = true;  // takes clicks
    bool pressed = false; // button held down on it

  private:
    void clickSoon(); // after this frame
    std::function<void()> action;
    double settled = 0; // when it takes clicks, see settle()
    Life life;
};

// How much a button stands out.
enum class Kind
{
    Primary,   // the page's main action
    Secondary, // the usual one
    Danger,    // destroys something
};

// A button with a label, in one of two widths.
// (a longer label gets the wide one)
class Button : public Pressable
{
  public:
    Button(const std::string& label, Kind kind, std::function<void()> action);
    void setLabel(const std::string& words); // the width follows it
    void setKind(Kind k);

  protected:
    // Its colours; without one that part is left out.
    struct Look
    {
        NVGcolor words;
        std::optional<NVGcolor> fill = {}, border = {};
    };
    virtual Look look(bool over) const; // over: the pointer is
    void enabledChanged() override { showWords(); }
    void showWords(); // the label in its colour
    void paintUnder(NVGcontext* vg, const Area& at) override;

    Text* label;

  private:
    void fit(); // width from the label
    Kind kind;
};

// The usual way to make one.
Button* button(const std::string& label, Kind kind, std::function<void()> onClick);

// Buttons side by side, wrapping onto further lines. It keeps the height for so
// many of them, there or not.
class ButtonRow : public DrawnBox
{
  public:
    explicit ButtonRow(int places);

  protected:
    void paintUnder(NVGcontext* vg, const Area& at) override;

  private:
    void keepLines(int lines); // height for that many
    int places;
    float laidFor = -1;        // width last laid out for
};

// A box to tick with its label.
class Check : public Pressable
{
  public:
    // Ticked at first if `on`; onChange is told after each click.
    Check(const std::string& label, bool on, std::function<void(bool)> onChange = {});
    bool isChecked() const
    {
        return checked;
    }

  protected:
    Area ringed(const Area& at) const override;
    void paintUnder(NVGcontext* vg, const Area& at) override;

  private:
    bool checked;
};

// A clickable entry of a list; its content is added to it as to a box.
// Highlights under the pointer.
class Row : public Pressable
{
  public:
    using Pressable::Pressable;

  protected:
    Area ringed(const Area& at) const override { return at.inset(1.0f); }
    void paintUnder(NVGcontext* vg, const Area& at) override;
};

// One of several, as joined buttons.
class Segmented : public brls::Box
{
  public:
    // `chosen` counts from 0, -1 for none. onChange is told what the user chose, not setChosen.
    Segmented(const std::vector<std::string>& labels, int chosen,
              std::function<void(int)> onChange);
    void setChosen(int i); // index into labels
    void setEnabled(bool on); // all of them

  private:
    class Part;
    std::vector<Part*> parts;           // one per label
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
class TextField : public Drawn
{
  public:
    explicit TextField(const std::string& placeholder = "");
    ~TextField() override;
    void setText(const std::string& text); // not while it is typed into
    const std::string& getText() const
    {
        return line.text;
    }
    void setSecret(bool secret); // show dots, as for a password
    void setPlaceholder(const std::string& hint); // shown while the field is empty
    void setEnabled(bool on); // off ends the typing, too

    // Told after the frame: the text, once typing has changed it, and Enter.
    std::function<void(const std::string&)> onCommit;
    std::function<void()> onEnter;

    // Typing starts at the click. It ends with the text as it is then, or as it was.
    void beginEdit(float clickX = -1); // < 0: no click
    void keep();
    void undo();
    // While it is typed into: a key, and characters.
    void key(const SDL_Keysym& key);
    void type(const std::string& characters);

  protected:
    void paint(NVGcontext* vg, const Area& at) override;

  private:
    static constexpr float TEXT_INSET = 10; // from the field's left edge
    bool typing() const;
    bool leave();                 // gives up the keyboard; false if it does not have it
    std::string shown() const;    // the text, or dots
    size_t caretFromX(float x);   // byte position under a click
    void drawLine(NVGcontext* vg, float left, float middle, float room);
    void paste();                 // from the clipboard
    void copyAll() const;         // to it; never a secret

    EditLine line;
    std::string placeholder;
    bool secret = false, enabled = true;
    float scroll = 0; // text shifted left by this much
    float lastX  = 0; // x of the last draw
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

// What is going on, as text, or as a bar with a line of text.
class StatusLine : public Drawn, public Tipped
{
  public:
    explicit StatusLine(int lines = 1);
    void clear();
    void setText(const std::string& text, NVGcolor c);
    void setProgress(float fraction, const std::string& text); // fraction < 0: not known

  protected:
    void paint(NVGcontext* vg, const Area& at) override;

  private:
    int lines;          // the most lines of text
    std::string value;  // the text
    NVGcolor textColor{};
    bool progress  = false; // a bar is shown
    float fraction = 0;     // of that bar
};

// ---- layout ----------------------------------------------------------------

// Plain boxes, and what goes between things in them.
brls::Box* vbox();     // a column, its things as wide as itself
brls::Box* hbox();
brls::Box* panel();    // a box with the panel look
brls::View* spacer();  // takes the room left
brls::View* rule(float width = brls::View::AUTO, float height = 1); // a thin line

// Puts v at the end of the box; before is the gap to the view above it (or at
// its left), if any. Gives v back.
void append(brls::Box* box, brls::View* v, float before);
template <class V>
V* add(brls::Box* box, V* v, float before = 0)
{
    append(box, v, before);
    return v;
}
// Removes and destroys the box's views. A focus among them goes to `next`, or
// is parked.
void clear(brls::Box* box, brls::View* next = nullptr);

// A page, made in the empty box of its tab: a fixed header above a scrolling
// column.
struct Page
{
    // stickToEnd: keep the end in view as content is added.
    explicit Page(brls::Box* tab, bool stickToEnd = false, float maxWidth = PAGE_MAX_WIDTH);

    brls::Box *header, *column;
    brls::ScrollingFrame* scroller; // around the column
};

// What a page's header has in it.
struct PageHead
{
    PageHead(brls::Box* header, const std::string& title);
    void addBack(std::function<void()> action, const std::string& tip); // an arrow before the title
    void addMeta(); // a second line, small

    brls::View* back = nullptr;
    Text* title;
    brls::Box* actions; // room for buttons at the right
    Text* meta = nullptr;

  private:
    brls::Box *header, *line;
};

// Two boxes, beside each other from breakpoint on, else side under main.
class Columns : public DrawnBox
{
  public:
    explicit Columns(float breakpoint, float sideWidth = 440, float stackGap = gap::xl);

    brls::Box *const main, *const side;

  protected:
    void paintUnder(NVGcontext* vg, const Area& at) override;

  private:
    void arrange(bool isWide);
    float breakpoint, sideWidth, stackGap; // sideWidth 0: equal halves
    bool wide = false;                     // the present arrangement
};

// Several pages of which one is shown.
class Stack : public brls::Box
{
  public:
    // The first gives the size, so it is the tallest.
    explicit Stack(const std::vector<brls::View*>& pages);
    void showPage(size_t i); // by its place among them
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
// What to be careful about before a yes.
enum class Care
{
    None,     // Enter alone means yes
    Think,    // only the button does
    Destroys, // the same, and it is red
};
void confirm(const std::string& title, const std::string& message, const std::string& yes,
             std::function<void()> onYes, Care care = Care::None);
void alert(const std::string& title, const std::string& message);
void ask(const std::string& title, const std::string& current, const std::string& ok,
         std::function<void(const std::string&)> done);


// ---- the window ------------------------------------------------------------

// Once, after borealis has its fonts and before the first page.
// `closing` is asked before the window closes: a question if that needs one, and
// then the window closes with its yes. `escape` is what Escape does when no dialog
// or field takes it. While `saving` says yes, the window waits a few seconds before it closes.
void install(std::function<std::optional<Dialog>()> closing, std::function<bool()> saving,
             std::function<void()> escape);

} // namespace o2n::desk
