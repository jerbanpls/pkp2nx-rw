// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "connection.hpp"
#include "desk.hpp"
#include "engine.hpp"
#include "pick.hpp"
#include "screens.hpp"
#include "selfupdate.hpp"
#include "tasks.hpp"
#include "widgets.hpp"

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <string>
#include <thread>
#include <vector>

using namespace o2n;
using namespace o2n::gui;

namespace
{

brls::Box* numberRow(const std::string& label, bool first, const std::string& placeholder,
                     const std::string& unit, int lo, int hi, const std::string& ruleText,
                     std::string* field)
{
    auto* r  = formRow(label, first);
    auto* tf = new desk::TextField(placeholder);
    tf->setWidth(120.0f);
    tf->setGrow(0.0f);
    tf->setText(*field);
    r->addView(tf);

    if (!unit.empty())
    {
        auto* u = new desk::Text(unit, desk::size::body, desk::color::text2());
        u->setMarginLeft(desk::gap::s);
        u->setShrink(0.0f);
        r->addView(u);
    }

    auto* err = new desk::Text("", desk::size::body, desk::color::bad());
    err->setMarginLeft(desk::gap::m);
    err->setShrink(0.0f);
    r->addView(err);

    tf->onCommit = [tf, err, lo, hi, ruleText, field](const std::string& val) {
        bool valid = val.empty();
        if (!valid && val.size() <= 6)
        {
            valid = true;
            for (char c : val)
            {
                if (c < '0' || c > '9')
                {
                    valid = false;
                    break;
                }
            }
            if (valid)
            {
                int n = std::atoi(val.c_str());
                valid = (n >= lo && n <= hi);
            }
        }
        if (!valid)
        {
            err->setText(ruleText);
            tf->setText(*field);
            return;
        }
        err->setText("");
        *field = val;
        saveSettings();
    };

    return r;
}

// One of two, kept in a setting. `usual` holds for any text the setting may have but the other's.
struct TwoWays
{
    const char* label;
    const char* about;
    std::string Settings::*kept;
    const char* names[2];
    const char* texts[2];
    int usual;
};

int chosenOf(const TwoWays& ways)
{
    const int other = 1 - ways.usual;
    return settings().*ways.kept == ways.texts[other] ? other : ways.usual;
}

void choose(const TwoWays& ways, int which)
{
    settings().*ways.kept = ways.texts[which];
    saveSettings();
}

// `then` is told after a choice.
brls::Box* choiceRow(const TwoWays& ways, bool first, const std::function<void()>& then = {})
{
    auto* row = formRow(ways.label, first);
    row->addView(new desk::Segmented({ways.names[0], ways.names[1]}, chosenOf(ways), [ways, then](int i) {
        choose(ways, i);
        if (then)
            then();
    }));
    return row;
}

// Such a row, and under it what it does.
void addChoice(brls::Box* panel, const TwoWays& ways, bool first, const std::function<void()>& then = {})
{
    panel->addView(choiceRow(ways, first, then));
    desk::add(panel, desk::body(ways.about), desk::gap::xs);
}

constexpr TwoWays BEST_OF_TWO{"Best of two",
                              "Makes each shader in two ways and keeps the better one. Takes far longer, for very little "
                              "gain in the game.",
                              &Settings::bestOfTwo, {"On", "Off"}, {"on", ""}, 1};
constexpr TwoWays REBUILDS{"After a change",
                           "Whole pack: the shader file is written and copied again. Small pack: only the changed shaders "
                           "go into a small extra file, so there is less to copy.",
                           &Settings::fixPack, {"Whole pack", "Small pack"}, {"", "on"}, 0};
constexpr TwoWays EXPERIMENTAL{"Unfinished games", "Shows games whose support is not finished yet.",
                               &Settings::experimental, {"Hidden", "Shown"}, {"off", "on"}, 1};
constexpr TwoWays CHECK_AT_START{"Check at start", "Asks GitHub for a new full release each time this app opens.",
                                 &Settings::autoUpdate, {"Off", "On"}, {"off", "on"}, 0};
constexpr TwoWays TEST_BUILDS{"Test builds", "\"Check for updates\" also names early versions for testers.",
                              &Settings::testBuilds, {"Off", "On"}, {"", "on"}, 0};

// A part of the page under its heading; gives the panel for what is in it.
brls::Box* section(const desk::Page& page, const std::string& title)
{
    auto* head = desk::add(page.column, desk::heading(title), desk::gap::xl);
    head->setMarginBottom(desk::gap::m);
    return desk::add(page.column, desk::panel());
}

class SettingsTab : public brls::Box
{
  public:
    SettingsTab() : brls::Box(brls::Axis::COLUMN)
    {
        const desk::Page page(this);
        desk::PageHead head(page.header, "Settings");
        head.addBack(goBack, "Back");
        section(page, "This app")->addView(lookRow());
        addPages(section(page, "Setup and steps"));
        addShaderPacks(section(page, "Shader packs"));
        addChoice(section(page, "Games"), EXPERIMENTAL, true, gamesChanged);
        // Only what brings a version of its own can update itself.
        if (!payload().repo.empty())
            addUpdates(section(page, "Updates"));
        addLsfg(section(page, "Frame generation files (experimental)"));
        listener = tasksChanged().listen([this](const std::string& key) {
            if (updateStatus && (key.empty() || key == "updates"))
                refreshUpdates();
            if (key.empty() || key == "doctor" || key == "lsfg-preview" || isCardTask(key))
                refreshLsfg();
        });
        refreshLsfg();
    }

  private:
    static brls::Box* lookRow()
    {
        static const std::vector<std::string> WORDS{"", "light", "dark"};
        const auto now = std::find(WORDS.begin(), WORDS.end(), settings().look);
        auto* row      = formRow("App colors", true);
        row->addView(new desk::Segmented({"System", "Light", "Dark"},
                                         now == WORDS.end() ? 0 : int(now - WORDS.begin()), [](int i) {
                                             settings().look = WORDS[i];
                                             saveSettings();
                                             showLook();
                                         }));
        return row;
    }

    // What only some need: it is not on the first page.
    static void addPages(brls::Box* panel)
    {
        panel->addView(desk::body("The tools this PC needs, and every step of a dump on its own."));
        auto* row = desk::hbox();
        row->addView(desk::button("Open Setup", desk::Kind::Secondary, [] { goTo(Screen::Setup); }));
        desk::add(row, desk::button("See every step", desk::Kind::Secondary, [] { goTo(Screen::Games); }), desk::gap::s);
        desk::add(panel, row, desk::gap::m);
    }

    static void addShaderPacks(brls::Box* panel)
    {
        const int cores = std::max(1, static_cast<int>(std::thread::hardware_concurrency()));
        panel->addView(desk::body("How this PC builds the shader file."));
        panel->addView(numberRow("Processor threads", false, std::to_string(std::max(1, cores - (cores <= 4 ? 1 : 2))), "", 1, cores,
                                 "1 to " + std::to_string(cores), &settings().threads));
        panel->addView(
            numberRow("Most memory", false, "Auto", "GiB", 1, 4096, "Whole GiB", &settings().memory));
        desk::add(panel,
                  desk::body("More threads and more memory finish sooner and leave less for your other programs. "
                             "Auto keeps a quarter of this PC's memory free."),
                  desk::gap::xs);
        addChoice(panel, BEST_OF_TWO, false);
        addChoice(panel, REBUILDS, false);
    }

    void addUpdates(brls::Box* updPanel)
    {
        updPanel->addView(
            desk::body("This is PKP2NX " O2N_UI_VERSION
                       ". The app can update itself: it asks before installing, and checks "
                       "that each download is signed by PKP2NX. It asks GitHub for a newer "
                       "version only when you press the button, or at each start if you "
                       "turn that on."));
        addChoice(updPanel, CHECK_AT_START, false);
        updPanel->addView(testBuildsRow());
        desk::add(updPanel, desk::body(TEST_BUILDS.about), desk::gap::xs);

        auto* btnRow = desk::hbox();
        btnRow->setMarginTop(desk::gap::m);
        auto* checkBtn = desk::button("Check for updates", desk::Kind::Secondary, []() {
            std::vector<std::string> args = {"updates", payload().repo, O2N_UI_VERSION};
            if (settings().testBuilds == "on")
                args.emplace_back("--testing");
            startTask("updates", args, {}, Program::Fetcher);
        });
        btnRow->addView(checkBtn);

        openPageBtn = desk::button("Open download page", desk::Kind::Secondary, []() {
            std::string url = task("updates").result["url"].str();
            if (url.rfind("https://github.com/", 0) == 0)
                openFolder(url);
        });
        openPageBtn->setMarginLeft(desk::gap::s);
        btnRow->addView(openPageBtn);

        updateNowBtn = desk::button("Update now", desk::Kind::Primary, []() {
            const auto& r = task("updates").result;
            offerAppUpdate(r["version"].str(), r["state"].str() == "test");
        });
        updateNowBtn->setMarginLeft(desk::gap::s);
        btnRow->addView(updateNowBtn);
        updPanel->addView(btnRow);

        updateStatus = new desk::StatusLine(2);
        updateStatus->setMarginTop(desk::gap::s);
        updPanel->addView(updateStatus);

        refreshUpdates();
    }

    void addLsfg(brls::Box* p)
    {
        p->addView(desk::body("Frame generation shows a computed picture between two real ones. It needs files "
                              "made from Lossless.dll, a part of the program Lossless Scaling, which you must "
                              "own. Checking changes nothing on your Switch, and nothing is sent to anyone else. "
                              "Turn the feature on in the PKP2NX app on the Switch: Extras, Experimental."));
#ifndef __linux__
        desk::add(p, desk::body("Making the files works on Linux only. Here you can check and copy finished ones."),
                  desk::gap::s);
#endif

#ifdef __linux__
        auto* dllBtn = desk::button("Choose Lossless.dll", desk::Kind::Secondary, []() {
            const auto check = [](const std::string& path) {
                if (!path.empty())
                    startTask("lsfg-preview", {"lsfg-preview", "dll", path});
            };
            pick(Pick::File, "Select your licensed Lossless.dll", "", check,
                 {"Lossless Scaling", "*.dll"});
        });
        dllBtn->setMarginTop(desk::gap::s);
        p->addView(dllBtn);
#endif

        auto* impBtn = desk::button("Choose finished files", desk::Kind::Secondary, []() {
            pick(Pick::Folder, "Choose the folder with manifest.bin", "",
                 [](const std::string& path) {
                     if (!path.empty())
                         startTask("lsfg-preview", {"lsfg-preview", "cache", path});
                 });
        });
        impBtn->setMarginTop(desk::gap::s);
        p->addView(impBtn);

        if (!pickersAvailable())
            p->addView(desk::body("Install zenity or kdialog to select files and folders."));

        lsfgShowBtn = desk::button("Show the files", desk::Kind::Secondary, []() {
            std::string dir = task("lsfg-preview").result["dir"].str();
            if (!dir.empty())
                openFolder(dir);
        });
        lsfgShowBtn->setMarginTop(desk::gap::s);
        p->addView(lsfgShowBtn);

        lsfgInstallBtn = desk::button("Copy the files to the Switch", desk::Kind::Secondary, []() {
            const Task& prev = task("lsfg-preview");
            if (!prev.ok || prev.running || cardBusy())
                return;
            std::string dir  = prev.result["dir"].str();
            std::string mode = connectionWay();
            std::string target;
            if (mode == "ftp")
            {
                std::string host = settings().host.empty() ? "the address in .env" : settings().host;
                target           = "the console at " + host + " (FTP)";
            }
            else if (mode == "usb")
            {
                target = "the console over USB";
            }
            else
            {
                target = "the SD card folder " + settings().via;
            }
            desk::confirm(
                "Copy the frame generation files?",
                "They go to " + target +
                    " (lsfg/cache/ in /switch/pkp2nx, or /switch/ounce2nx on older setups). The "
                    "files there now are kept until the new ones are checked. Close the game "
                    "first.",
                "Copy", [dir]() { startTask("lsfg-install", {"lsfg-install", dir}); }, desk::Care::Think);
        });
        lsfgInstallBtn->setMarginTop(desk::gap::s);
        p->addView(lsfgInstallBtn);

        lsfgSt = new desk::StatusLine();
        p->addView(lsfgSt);
        lsfgProb = new Problem();
        p->addView(lsfgProb);

    }

    void refreshLsfg()
    {
        const bool ready = consoleReason().empty(), busy = cardBusy();
        const Task& prevT = task("lsfg-preview");
        const Task& instT = task("lsfg-install");
        lsfgShowBtn->setEnabled(prevT.ran && prevT.ok && !prevT.running);
        lsfgInstallBtn->setEnabled(prevT.ran && prevT.ok && !prevT.running && !instT.running && !busy && ready);
        if (instT.running || !instT.trouble.text.empty() || (instT.ran && instT.ok))
            updateTaskNote(instT, lsfgSt, lsfgProb, "Copied to lsfg/cache/ in the PKP2NX folder.");
        else
            updateTaskNote(prevT, lsfgSt, lsfgProb, prevT.result["preview"].str());
    }

    // Off is taken at once, on only after a question.
    brls::Box* testBuildsRow()
    {
        const auto take = [this, here = life.watch()]() {
            choose(TEST_BUILDS, 1);
            if (here.expired())
                return;
            testSeg->setChosen(1);
            refreshUpdates();
        };
        const auto chosen = [this, take](int i) {
            if (i == 0)
            {
                choose(TEST_BUILDS, 0);
                refreshUpdates();
                return;
            }
            testSeg->setChosen(0);
            desk::confirm("Include test builds?",
                          "Test builds are early versions for testers. They can have bugs. The "
                          "check will also name a test build when it is newer than the full "
                          "release.",
                          "Include", take, desk::Care::Think);
        };
        auto* row = formRow(TEST_BUILDS.label);
        testSeg   = desk::add(row, new desk::Segmented({"Off", "On"}, chosenOf(TEST_BUILDS), chosen));
        return row;
    }

    desk::Life life;
    TaskListener listener;
    desk::Segmented* testSeg      = nullptr;
    desk::Button* openPageBtn     = nullptr;
    desk::Button* updateNowBtn    = nullptr;
    desk::StatusLine* updateStatus = nullptr;
    desk::Button* lsfgShowBtn     = nullptr;
    desk::Button* lsfgInstallBtn  = nullptr;
    desk::StatusLine* lsfgSt      = nullptr;
    Problem* lsfgProb             = nullptr;

    void refreshUpdates()
    {
        const Task& t     = task("updates");
        std::string state = t.result["state"].str();
        std::string ver   = t.result["version"].str();
        std::string url   = t.result["url"].str();

        if (state == "test" && settings().testBuilds != "on")
            state.clear(); // found before the choice was turned off
        bool canAct = !t.running && t.ok && (state == "release" || state == "test") && !url.empty();
        showIf(openPageBtn, canAct);
        showIf(updateNowBtn, canAct);

        if (t.running)
        {
            updateStatus->setProgress(-1.0f, "Asking GitHub…");
        }
        else if (t.ran && !t.ok)
        {
            const auto& [code, what, fix] = t.trouble;
            updateStatus->setText(what.empty() ? "The check failed." : fix.empty() ? what : what + " " + fix,
                                  desk::color::warn());
        }
        else if (state == "up_to_date")
        {
            updateStatus->setText("Up to date.", desk::color::ok());
        }
        else if (state == "release")
        {
            updateStatus->setText("Full release " + ver + " is available.", desk::color::ok());
        }
        else if (state == "test")
        {
            updateStatus->setText("Test build " + ver + " is available.", desk::color::ok());
        }
        else
        {
            updateStatus->clear();
        }
    }
};

} // namespace

brls::View* gui::makeSettingsTab() { return new SettingsTab(); }
