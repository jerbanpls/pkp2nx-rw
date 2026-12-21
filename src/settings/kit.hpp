// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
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
} // namespace color

constexpr float SIDE  = 88.0f;
constexpr float INSET = 20.0f;

void applyStyle();

brls::Box* column();
brls::Box* row();
brls::Label* text(const std::string& value, float size = 20.0f, NVGcolor c = color::text());
brls::Label* note(const std::string& value, float size = 16.0f);
brls::Box* card();
brls::Box* pill(const std::string& value, NVGcolor c);
void setPill(brls::Box* p, const std::string& value, NVGcolor c);
brls::Header* section(const std::string& title);

enum class ButtonKind
{
    Primary,
    Plain,
    Danger,
};

brls::Button* button(const std::string& label, ButtonKind kind, std::function<void()> onClick);

class Page : public brls::ScrollingFrame
{
  public:
    Page();

    brls::Box* content = nullptr;

    brls::View* getDefaultFocus() override;
    brls::View* getNextFocus(brls::FocusDirection direction, brls::View* currentView) override;

  private:
    bool probingEdge = false;
    bool hitEdge     = false;

    bool handleVertical(brls::FocusDirection direction);
    bool stepScroll(int sign);
};

struct Setting
{
    brls::DetailCell* cell    = nullptr;
    brls::Label* noteLabel    = nullptr;
    std::function<void()> refresh;
};

void addSetting(brls::Box* box, Setting& s);
void setNote(Setting& s, const std::string& value, NVGcolor c = color::secondary());

void toast(const std::string& message);
void alert(const std::string& title, const std::string& message);
void confirm(const std::string& message, const std::string& yes, std::function<void()> onYes,
             bool destructive = false);
} // namespace o2n::ui
