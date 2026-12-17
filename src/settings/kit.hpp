// The settings app's look and its building blocks: one palette, page and
// card layout, setting rows with a note under each, buttons and dialogs.
#pragma once

#include <borealis.hpp>

#include <functional>
#include <string>

namespace o2n::ui
{
namespace color
{
NVGcolor background();
NVGcolor card();
NVGcolor raised();
NVGcolor stroke();
NVGcolor text();
NVGcolor secondary();
NVGcolor accent();
NVGcolor good();
NVGcolor warn();
NVGcolor bad();
}

// Content sits SIDE in from the page edge; cards and rows span the width.
// Text in cards and rows starts INSET in from their edge.
constexpr float SIDE = 88;
constexpr float INSET = 20;

// borealis colours and metrics mapped onto the palette. Once, after the
// window exists and before the first view.
void applyStyle();

brls::Box* column();
brls::Box* row();
brls::Label* text(const std::string& value, float size = 20, NVGcolor c = color::text());
// Secondary text that wraps, for notes under rows and in cards.
brls::Label* note(const std::string& value, float size = 16);
brls::Box* card();
// A small rounded label: "Ready", "Running", "Inactive".
brls::Box* pill(const std::string& value, NVGcolor c);
void setPill(brls::Box* pill, const std::string& value, NVGcolor c);
brls::Header* section(const std::string& title);

enum class ButtonKind { Primary, Plain, Danger };
brls::Button* button(const std::string& label, ButtonKind kind, std::function<void()> onClick);

// A tab's page; add views to `content`. Up and down move the focus and
// scroll to it. Where nothing more can take focus that way (text below the
// last button, or a page of text only), they scroll the page instead.
class Page : public brls::ScrollingFrame
{
  public:
    Page();
    brls::Box* content;

    brls::View* getNextFocus(brls::FocusDirection direction, brls::View* currentView) override;
    brls::View* getDefaultFocus() override;

  private:
    bool probing = false;
    bool atEdge = false;
    bool move(brls::FocusDirection direction);
    bool scrollBy(float dy);
};

// A setting: a cell and a note under it that says what the current choice
// does. `refresh` updates both from the settings.
struct Setting
{
    brls::DetailCell* cell = nullptr;
    brls::Label* noteLabel = nullptr;
    std::function<void()> refresh;
};
// Adds the cell and its note to `box`.
void addSetting(brls::Box* box, Setting& s);
// Sets the note; an empty note takes no space.
void setNote(Setting& s, const std::string& value, NVGcolor c = color::secondary());

void toast(const std::string& message);
void alert(const std::string& title, const std::string& message);
void confirm(const std::string& message, const std::string& yes, std::function<void()> onYes,
             bool destructive = false);
}
