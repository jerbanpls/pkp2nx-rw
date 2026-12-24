// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "desk.hpp"
#include "engine.hpp"
#include "pick.hpp"
#include "screens.hpp"
#include "selfupdate.hpp"
#include "tasks.hpp"

#include <algorithm>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace o2n::gui
{
namespace
{

brls::Box* formRow(const std::string& label, bool first)
{
    auto* r = desk::hbox();
    if (!first)
        r->setMarginTop(desk::gap::m);
    auto* lbl = desk::text(label, desk::size::body, desk::color::text2());
    lbl->setWidth(112.0f);
    lbl->setShrink(0.0f);
    r->addView(lbl);
    return r;
}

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
        auto* u = desk::text(unit, desk::size::body, desk::color::text2());
        u->setMarginLeft(desk::gap::s);
        u->setShrink(0.0f);
        r->addView(u);
    }

    auto* err = desk::text("", desk::size::body, desk::color::bad());
    err->setMarginLeft(desk::gap::m);
    err->setShrink(0.0f);
    r->addView(err);

    tf->onCommit([tf, err, lo, hi, ruleText, field](const std::string& val) {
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
    });

    return r;
}

class SettingsTab : public brls::Box
{
  public:
    SettingsTab()
        : brls::Box(brls::Axis::COLUMN),
          alive(std::make_shared<bool>(true)),
          listener([this](const std::string& key) {
              if (key.empty() || key == "updates")
                  refreshUpdates();
          })
    {
        desk::Page pg = desk::page();
        pg.root->setGrow(1.0f);
        addView(pg.root);
        desk::pageHead(pg.header, "Settings");

        // Community
        auto* commHead = desk::heading("Community");
        commHead->setMarginBottom(desk::gap::m);
        pg.column->addView(commHead);
        auto* commPanel = desk::panel();
        commPanel->addView(
            desk::body("Join the NX2NX1 Discord, a study and research community for porting NX2 "
                       "games to NX1, mostly through Ounce2NX forks like PKP2NX. Ask for help, "
                       "share test results, and show off your fork. Bring your own copy of the "
                       "game: no game files, keys, or piracy."));
        auto* joinBtn = desk::button("Join the Discord", desk::Kind::Primary,
                                     []() { openFolder("https://discord.pkp2nx.com"); });
        joinBtn->setMarginTop(desk::gap::m);
        commPanel->addView(joinBtn);
        pg.column->addView(commPanel);

        // Shader packs
        auto* packHead = desk::heading("Shader packs");
        packHead->setMarginTop(desk::gap::xl);
        packHead->setMarginBottom(desk::gap::m);
        pg.column->addView(packHead);
        auto* packPanel = desk::panel();
        int hw          = std::max(1, static_cast<int>(std::thread::hardware_concurrency()));
        int defThreads  = std::max(1, hw - 2);
        packPanel->addView(numberRow("Threads", true, std::to_string(defThreads), "", 1, hw,
                                     "1 to " + std::to_string(hw), &settings().threads));
        packPanel->addView(
            numberRow("Memory", false, "Auto", "GiB", 1, 4096, "Whole GiB", &settings().memory));

        {
            auto* r   = formRow("Best of two", false);
            auto* seg = new desk::Segmented({"On", "Off"}, settings().bestOfTwo == "on" ? 0 : 1,
                                            [](int i) {
                                                settings().bestOfTwo = (i == 0) ? "on" : "";
                                                saveSettings();
                                            });
            r->addView(seg);
            packPanel->addView(r);
        }
        {
            auto* r = formRow("Rebuilds", false);
            auto* seg =
                new desk::Segmented({"Full pack", "Fix pack"}, settings().fixPack == "on" ? 1 : 0,
                                    [](int i) {
                                        settings().fixPack = (i == 1) ? "on" : "";
                                        saveSettings();
                                    });
            r->addView(seg);
            packPanel->addView(r);
        }
        pg.column->addView(packPanel);

        // Games
        auto* gamesHead = desk::heading("Games");
        gamesHead->setMarginTop(desk::gap::xl);
        gamesHead->setMarginBottom(desk::gap::m);
        pg.column->addView(gamesHead);
        auto* gamesPanel = desk::panel();
        {
            auto* r   = formRow("Experimental", true);
            auto* seg = new desk::Segmented({"Hidden", "Shown"},
                                            settings().experimental == "off" ? 0 : 1, [](int i) {
                                                settings().experimental = (i == 0) ? "off" : "on";
                                                saveSettings();
                                                gamesChanged();
                                            });
            r->addView(seg);
            gamesPanel->addView(r);
        }
        pg.column->addView(gamesPanel);

        // Updates
        if (!payloadRepo().empty())
        {
            auto* updHead = desk::heading("Updates");
            updHead->setMarginTop(desk::gap::xl);
            updHead->setMarginBottom(desk::gap::m);
            pg.column->addView(updHead);
            auto* updPanel = desk::panel();
            updPanel->addView(
                desk::body("This is PKP2NX " O2N_UI_VERSION
                           ". The app can update itself: it asks before installing, and checks "
                           "that each download is signed by PKP2NX. It asks GitHub for a newer "
                           "version only when you press the button, or at each start if you "
                           "switch that on."));

            {
                auto* r   = formRow("Check at start", false);
                auto* seg = new desk::Segmented({"Off", "On"},
                                                settings().autoUpdate == "on" ? 1 : 0, [](int i) {
                                                    settings().autoUpdate = (i == 0) ? "off" : "on";
                                                    saveSettings();
                                                });
                r->addView(seg);
                updPanel->addView(r);
            }
            {
                auto* r = formRow("Test builds", false);
                auto guard = alive;
                testSeg    = new desk::Segmented(
                    {"Off", "On"}, settings().testBuilds == "on" ? 1 : 0, [this, guard](int i) {
                        if (i == 0)
                        {
                            settings().testBuilds = "";
                            saveSettings();
                            refreshUpdates();
                            return;
                        }
                        testSeg->setChosen(0);
                        desk::confirm(
                            "Include test builds?",
                            "Test builds are early versions for testers. They can have bugs. The "
                            "check will also name a test build when it is newer than the full "
                            "release.",
                            "Include",
                            [this, guard]() {
                                settings().testBuilds = "on";
                                saveSettings();
                                if (!*guard)
                                    return;
                                testSeg->setChosen(1);
                                refreshUpdates();
                            },
                            false, false);
                    });
                r->addView(testSeg);
                updPanel->addView(r);
            }

            auto* btnRow = desk::hbox();
            btnRow->setMarginTop(desk::gap::m);
            auto* checkBtn = desk::button("Check for updates", desk::Kind::Secondary, []() {
                std::vector<std::string> args = {"updates", payloadRepo(), O2N_UI_VERSION};
                if (settings().testBuilds == "on")
                    args.emplace_back("--testing");
                startFetchTask("updates", args);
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
            pg.column->addView(updPanel);

            refreshUpdates();
        }
    }

    ~SettingsTab() override
    {
        *alive = false;
    }

  private:
    std::shared_ptr<bool> alive;
    TaskListener listener;
    desk::Segmented* testSeg      = nullptr;
    desk::Button* openPageBtn     = nullptr;
    desk::Button* updateNowBtn    = nullptr;
    desk::StatusLine* updateStatus = nullptr;

    void refreshUpdates()
    {
        if (!updateStatus)
            return;
        const Task& t     = task("updates");
        std::string state = t.result["state"].str();
        std::string ver   = t.result["version"].str();
        std::string url   = t.result["url"].str();

        if (state == "test" && settings().testBuilds != "on")
            state.clear(); // found before the choice was turned off
        bool canAct = !t.running && t.ok && (state == "release" || state == "test") && !url.empty();
        openPageBtn->setVisibility(canAct ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
        updateNowBtn->setVisibility(canAct ? brls::Visibility::VISIBLE : brls::Visibility::GONE);

        if (t.running)
        {
            updateStatus->setProgress(-1.0f, "Asking GitHub...");
        }
        else if (t.ran && !t.ok)
        {
            std::string msg = t.error.empty() ? "The check failed."
                                              : (t.error + (t.fix.empty() ? "" : " " + t.fix));
            updateStatus->setText(msg, desk::color::warn());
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

brls::View* makeSettingsTab()
{
    return new SettingsTab();
}

} // namespace o2n::gui
