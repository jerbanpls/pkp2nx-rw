// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "desk.hpp"
#include "engine.hpp"
#include "pick.hpp"
#include "screens.hpp"

#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

namespace o2n::gui
{
namespace
{

constexpr size_t kMaxShownLines = 300;

const char* levelPrefix(LogLevel lvl)
{
    switch (lvl)
    {
    case LogLevel::Command:
        return "> ";
    case LogLevel::Error:
        return "error: ";
    case LogLevel::Warn:
        return "warning: ";
    case LogLevel::Fix:
        return "fix: ";
    default:
        return "";
    }
}

NVGcolor levelColor(LogLevel lvl)
{
    switch (lvl)
    {
    case LogLevel::Command:
        return desk::color::text();
    case LogLevel::Error:
        return desk::color::bad();
    case LogLevel::Warn:
    case LogLevel::Fix:
        return desk::color::warn();
    default:
        return desk::color::text2();
    }
}

class LogTab : public brls::Box
{
  public:
    LogTab() : brls::Box(brls::Axis::COLUMN), alive(std::make_shared<bool>(true))
    {
        desk::Page pg = desk::page(true);
        pg.root->setGrow(1.0f);
        addView(pg.root);

        desk::PageHead head = desk::pageHead(pg.header, "Activity");
        head.title->setShrink(0.0f);
        head.actions->setShrink(1.0f);
        head.actions->setMinWidth(0.0f);

        statusLine = new desk::StatusLine();
        statusLine->setWidth(320.0f);
        statusLine->setShrink(1.0f);
        statusLine->setMinWidth(0.0f);
        statusLine->setMarginRight(desk::gap::m);
        head.actions->addView(statusLine);

        auto guard = alive;
        auto* saveBtn =
            desk::button("Save\u2026", desk::Kind::Secondary, [this, guard]() {
                pickSaveFile("Save the activity", "ounce2nx-activity.txt",
                             [this, guard](const std::string& file) {
                                 if (file.empty())
                                     return;
#ifdef _WIN32
                                 std::ofstream out(std::filesystem::u8path(file));
#else
                                 std::ofstream out(file);
#endif
                                 bool ok = static_cast<bool>(out);
                                 if (ok)
                                 {
                                     for (const auto& entry : logLines())
                                     {
                                         if (entry.level == LogLevel::Command)
                                             out << entry.when << " ";
                                         out << levelPrefix(entry.level) << entry.text << "\n";
                                     }
                                     out.close();
                                     ok = !out.fail();
                                 }
                                 if (!*guard)
                                     return;
                                 if (ok)
                                     statusLine->setText("Saved to " + desk::homeShort(file),
                                                         desk::color::text3());
                                 else
                                     statusLine->setText("Could not write " + desk::homeShort(file),
                                                         desk::color::bad());
                             });
            });
        head.actions->addView(saveBtn);

        auto* clearBtn = desk::button("Clear", desk::Kind::Secondary, []() { clearLog(); });
        clearBtn->setMarginLeft(desk::gap::s);
        head.actions->addView(clearBtn);

        auto* box = desk::panel();
        emptyNote = desk::text("Nothing yet.", desk::size::body, desk::color::text3());
        box->addView(emptyNote);

        linesBox = desk::vbox();
        box->addView(linesBox);
        pg.column->addView(box);

        rebuildAll();
        setLogListener([this]() { onLogChanged(); });
    }

    ~LogTab() override
    {
        *alive = false;
        setLogListener({});
    }

  private:
    std::shared_ptr<bool> alive;
    desk::StatusLine* statusLine = nullptr;
    desk::Text* emptyNote        = nullptr;
    brls::Box* linesBox          = nullptr;
    size_t shownCount            = 0;

    void appendEntry(const LogLine& entry)
    {
        std::string line;
        if (entry.level == LogLevel::Command)
            line = entry.when + "  ";
        line += levelPrefix(entry.level);
        line += entry.text;

        auto* lbl = desk::text(line, 12.5f, levelColor(entry.level), desk::Face::Mono);
        lbl->setSingleLine(false);
        lbl->setLineHeight(1.45f);
        if (shownCount > 0)
            lbl->setMarginTop(entry.level == LogLevel::Command ? desk::gap::m : desk::gap::xs);
        linesBox->addView(lbl);
        ++shownCount;

        if (linesBox->getChildren().size() > kMaxShownLines)
            linesBox->removeView(linesBox->getChildren().front(), true);
    }

    void updateEmpty()
    {
        emptyNote->setVisibility(shownCount == 0 ? brls::Visibility::VISIBLE
                                                 : brls::Visibility::GONE);
    }

    void rebuildAll()
    {
        desk::clear(linesBox);
        shownCount        = 0;
        const auto& all   = logLines();
        size_t startIndex = all.size() > kMaxShownLines ? all.size() - kMaxShownLines : 0;
        for (size_t i = startIndex; i < all.size(); ++i)
            appendEntry(all[i]);
        updateEmpty();
    }

    void onLogChanged()
    {
        const auto& all = logLines();
        if (all.empty())
        {
            desk::clear(linesBox);
            shownCount = 0;
            updateEmpty();
            return;
        }
        appendEntry(all.back());
        updateEmpty();
    }
};

} // namespace

brls::View* makeLogTab()
{
    return new LogTab();
}

} // namespace o2n::gui
