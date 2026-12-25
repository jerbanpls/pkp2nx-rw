// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "desk.hpp"
#include "engine.hpp"
#include "paths.hpp"
#include "pick.hpp"
#include "screens.hpp"
#include "widgets.hpp"

#include <fstream>
#include <string>

using namespace o2n;
using namespace o2n::gui;

namespace
{

constexpr size_t kMaxShownLines = 300;

const char* levelPrefix(LogLevel lvl)
{
    // In LogLevel's order: Info, Warn, Error, Command, Fix.
    static constexpr const char* kMarks[] = {"", "warning: ", "error: ", "> ", "fix: "};
    return kMarks[static_cast<size_t>(lvl)];
}

NVGcolor levelColor(LogLevel lvl)
{
    if (lvl == LogLevel::Command)
        return desk::color::text();
    if (lvl == LogLevel::Error)
        return desk::color::bad();
    return lvl == LogLevel::Info ? desk::color::text2() : desk::color::warn();
}

// All of the log, not only what the page shows. False if it could not be written.
bool writeLog(const std::string& file)
{
    std::ofstream out(fromUtf8(file));
    for (const auto& entry : logLines())
    {
        if (entry.level == LogLevel::Command)
            out << entry.when << " ";
        out << levelPrefix(entry.level) << entry.text << "\n";
    }
    out.close();
    return !out.fail();
}

class LogTab : public brls::Box
{
  public:
    LogTab() : brls::Box(brls::Axis::COLUMN)
    {
        const desk::Page page(this, true);
        desk::PageHead head(page.header, "Activity");
        head.addBack(goBack, "Back");
        head.title->setShrink(0.0f);
        head.actions->setShrink(1.0f);
        head.actions->setMinWidth(0.0f);

        statusLine = desk::add(head.actions, new desk::StatusLine());
        statusLine->setWidth(320.0f);
        statusLine->setShrink(1.0f);
        statusLine->setMinWidth(0.0f);
        statusLine->setMarginRight(desk::gap::m);

        const auto save = [this, here = life.watch()](const std::string& file) {
            if (file.empty())
                return;
            const bool written = writeLog(file);
            if (here.expired()) // the page was left while the dialog was open
                return;
            statusLine->setText((written ? "Saved to " : "Could not write ") + desk::homeShort(file),
                                written ? desk::color::text3() : desk::color::bad());
        };
        head.actions->addView(desk::button("Save\u2026", desk::Kind::Secondary, [save]() {
            pick(Pick::SaveAs, "Save the activity", "ounce2nx-activity.txt", save);
        }));

        auto* clearBtn = desk::button("Clear", desk::Kind::Secondary, []() { clearLog(); });
        clearBtn->setMarginLeft(desk::gap::s);
        head.actions->addView(clearBtn);

        auto* box = desk::panel();
        emptyNote = new desk::Text("Nothing yet.", desk::size::body, desk::color::text3());
        box->addView(emptyNote);

        linesBox = desk::vbox();
        box->addView(linesBox);
        page.column->addView(box);

        rebuildAll();
        listener = logChanged().listen([this]() { onLogChanged(); });
    }

  private:
    desk::Life life;
    Signal<>::Ear listener;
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

        auto* lbl = new desk::Text(line, 12.5f, levelColor(entry.level), desk::Face::Mono);
        lbl->setIsWrapping(true);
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
        showIf(emptyNote, shownCount == 0);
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

brls::View* gui::makeLogTab() { return new LogTab(); }
