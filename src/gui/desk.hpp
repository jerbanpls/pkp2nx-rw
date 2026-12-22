// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include <borealis.hpp>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

union SDL_Event;

namespace o2n::desk
{

namespace color
{
NVGcolor window();
NVGcolor panel();
NVGcolor field();
NVGcolor hover();
NVGcolor line();
NVGcolor text();
NVGcolor text2();
NVGcolor text3();
NVGcolor accent();
NVGcolor accentHover();
NVGcolor onAccent();
NVGcolor ok();
NVGcolor warn();
NVGcolor bad();
NVGcolor alpha(NVGcolor c, float a);
} // namespace color

namespace gap
{
constexpr float xs = 4, s = 8, m = 12, l = 16, xl = 24, xxl = 32;
}

namespace size
{
constexpr float caption = 12, body = 14, lead = 16, title = 22;
}

constexpr float RADIUS            = 10;
constexpr float CONTROL_RADIUS    = 7;
constexpr float CONTROL_HEIGHT    = 34;
constexpr float BUTTON_PAD        = gap::m;
constexpr float BUTTON_WIDTH      = 192;
constexpr float BUTTON_WIDTH_WIDE = 2 * BUTTON_WIDTH + gap::s;
constexpr float TAB_WIDTH         = 120;
constexpr float TAB_WIDTH_WIDE    = BUTTON_WIDTH;
constexpr float LINE_HEIGHT       = 20;

void install();
void setCloseGuard(std::function<bool()> guard);
void closeWindow();
bool dialogOpen();
void setEscapeHandler(std::function<void()> f);

bool focusVisible();
bool hovered(brls::View* v);
void beginFrame(brls::View* root);
void drawOverlay(NVGcontext* vg, brls::View* root);
void setParkingFocus(brls::View* v);
void drawFocusRing(NVGcontext* vg, float x, float y, float w, float h, float radius);

struct Tipped
{
    virtual ~Tipped() = default;
    std::string tip;
};

enum class Face
{
    Regular,
    SemiBold,
    Mono,
};

int fontId(Face f);
void drawGlyph(NVGcontext* vg, uint32_t codepoint, float cx, float cy, float size, NVGcolor c);

class Text : public brls::Label
{
  public:
    Text(const std::string& value, float size, NVGcolor c, Face face);
    void setFace(Face face);
};

Text* text(const std::string& value, float size = size::body, NVGcolor c = color::text(),
           Face face = Face::Regular);
Text* pageTitle(const std::string& value);
Text* heading(const std::string& value);
Text* body(const std::string& value);
Text* caption(const std::string& value);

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
    std::string path;
    float fontSize;
    NVGcolor textColor;
};

std::string homeShort(const std::string& path);

namespace glyph
{
constexpr uint32_t CHECK    = 0xe86c;
constexpr uint32_t ERROR    = 0xe000;
constexpr uint32_t WARN     = 0xe002;
constexpr uint32_t TODO     = 0xe836;
constexpr uint32_t NEXT     = 0xe837;
constexpr uint32_t BUSY     = 0xe627;
constexpr uint32_t FOLDER   = 0xe2c7;
constexpr uint32_t BACK     = 0xe5c4;
constexpr uint32_t CHEVRON  = 0xe5cc;
constexpr uint32_t EXPAND   = 0xe5cf;
constexpr uint32_t COLLAPSE = 0xe5ce;
constexpr uint32_t GAMES    = 0xe338;
constexpr uint32_t SETUP    = 0xe869;
constexpr uint32_t CONSOLE  = 0xe1e0;
constexpr uint32_t ACTIVITY = 0xe896;
constexpr uint32_t SETTINGS = 0xe8b8;
constexpr uint32_t DOWNLOAD = 0xf090;
constexpr uint32_t TICK     = 0xe5ca;
constexpr uint32_t BANG     = 0xe645;
constexpr uint32_t REFRESH  = 0xe5d5;
} // namespace glyph

class Icon : public brls::View, public Tipped
{
  public:
    Icon(uint32_t codepoint, float size, NVGcolor c);
    void setIcon(uint32_t codepoint, NVGcolor c);
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override;

  private:
    uint32_t codepoint;
    float iconSize;
    NVGcolor iconColor;
};

class Pressable : public brls::Box, public Tipped
{
  public:
    explicit Pressable(std::function<void()> onClick = {});
    ~Pressable() override;
    void setOnClick(std::function<void()> f)
    {
        onClick = std::move(f);
    }
    virtual void setEnabled(bool on);
    bool isEnabled() const
    {
        return enabled;
    }
    bool isPressed() const
    {
        return pressed;
    }
    void click();
    void hold(double seconds);

  protected:
    bool enabled = true;
    bool pressed = false;
    std::function<void()> onClick;
    double heldUntil = 0;
};

enum class Kind
{
    Primary,
    Secondary,
    Ghost,
    Danger,
};

class Button : public Pressable
{
  public:
    Button(const std::string& label, Kind kind, std::function<void()> onClick);
    void setLabel(const std::string& label);
    void setKind(Kind kind);
    void setEnabled(bool on) override;
    void setSelected(bool on);
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override;

  private:
    friend class Segmented;
    void restyle();
    void fit();
    Text* label;
    Kind kind;
    bool selected = false;
    bool fixed    = true;
};

class ButtonRow : public brls::Box
{
  public:
    explicit ButtonRow(int cells = 0);
    void add(brls::View* b);
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override;

  private:
    int cells;
    float laidFor = -1;
    void reserve(float width);
};

Button* button(const std::string& label, Kind kind, std::function<void()> onClick);
void enable(Button* b, bool on);

class Check : public Pressable
{
  public:
    Check(const std::string& label, bool on, std::function<void(bool)> onChange = {});
    void setChecked(bool on);
    bool isChecked() const
    {
        return checked;
    }
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override;

  private:
    bool checked;
    std::function<void(bool)> onChange;
};

class Row : public Pressable
{
  public:
    explicit Row(std::function<void()> onClick);
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override;
};

class TextField : public brls::View
{
  public:
    explicit TextField(const std::string& placeholder = "");
    ~TextField() override;
    void setText(const std::string& value);
    const std::string& getText() const
    {
        return value;
    }
    void setSecret(bool secret);
    void setPlaceholder(const std::string& text);
    void onCommit(std::function<void(const std::string&)> f);
    void onEnter(std::function<void()> f);
    void setEnabled(bool on);
    void beginEdit(float clickX = -1);
    void endEdit(bool keep);
    bool isEditing() const;
    bool handleKey(const SDL_Event& e);
    void handleText(const char* utf8);
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override;

  private:
    std::string shown() const;
    size_t caretFromX(float x);
    std::string value, before, placeholder;
    size_t caret   = 0;
    bool selectAll = false;
    bool secret    = false;
    bool enabled   = true;
    float scroll   = 0;
    float lastX = 0, lastW = 0;
    std::function<void(const std::string&)> commit;
    std::function<void()> enter;
};

struct PathField
{
    brls::Box* box;
    TextField* field;
    Button* browse;
};

PathField pathField(const std::string& placeholder,
                    std::function<void(std::function<void(const std::string&)>)> pick,
                    std::function<void(const std::string&)> commit);

class ProgressBar : public brls::View
{
  public:
    ProgressBar();
    void setFraction(float f);
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override;

  private:
    float fraction = 0;
};

class Segmented : public brls::Box
{
  public:
    Segmented(const std::vector<std::string>& labels, int chosen,
              std::function<void(int)> onChange);
    void setChosen(int i);
    void setEnabled(bool on);

  private:
    std::vector<Button*> buttons;
    int chosen;
    std::function<void(int)> onChange;
};

brls::Box* vbox();
brls::Box* hbox();
brls::View* spacer();
brls::Box* panel();
brls::View* divider();
void add(brls::Box* box, brls::View* v, float before = 0);
void clear(brls::Box* box, brls::View* keep = nullptr);

constexpr float PAGE_MAX_WIDTH = 1040;

struct Page
{
    brls::View* root;
    brls::Box* header;
    brls::Box* column;
    brls::ScrollingFrame* scroller;
};

Page page(bool stickToEnd = false, float maxWidth = PAGE_MAX_WIDTH);

struct PageHead
{
    brls::View* back;
    Text* title;
    brls::Box* actions;
    Text* meta;
};

PageHead pageHead(brls::Box* header, const std::string& title, bool withMeta = false,
                  std::function<void()> back = {}, const std::string& backTip = "");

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
    float breakpoint, sideWidth, stackGap;
    int wide = -1;
};

class Stack : public brls::Box
{
  public:
    Stack();
    void addPage(brls::View* v);
    void showPage(size_t i);

  private:
    std::vector<brls::View*> pages;
};

class StatusLine : public brls::View, public Tipped
{
  public:
    explicit StatusLine(int lines = 1);
    void clear();
    void setText(const std::string& text, NVGcolor c);
    void setProgress(float fraction, const std::string& text);
    bool isEmpty() const
    {
        return value.empty() && !progress;
    }
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override;

  private:
    int lines;
    std::string value;
    NVGcolor textColor{};
    bool progress  = false;
    float fraction = 0;
};

void confirm(const std::string& title, const std::string& message, const std::string& yes,
             std::function<void()> onYes, bool danger = false, bool enterYes = true);
void choose(const std::string& title, const std::string& message, const std::string& other,
            std::function<void()> onOther, const std::string& yes, std::function<void()> onYes);
void alert(const std::string& title, const std::string& message);
void ask(const std::string& title, const std::string& message, const std::string& current,
         const std::string& ok, std::function<void(const std::string&)> done);
void form(const std::string& title, brls::View* content, float width, const std::string& yes,
          Kind yesKind, std::function<void()> collect, std::function<void()> onYes);

} // namespace o2n::desk
