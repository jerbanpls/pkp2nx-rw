// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

// The page for when something is wrong: the console's logs, the Rescue app, and where to ask.

#include "connection.hpp"
#include "desk.hpp"
#include "engine.hpp"
#include "pick.hpp"
#include "screens.hpp"
#include "tasks.hpp"
#include "widgets.hpp"

#include <string>

using namespace o2n;
using namespace o2n::gui;

namespace
{

class HelpTab : public brls::Box
{
  public:
    HelpTab() : brls::Box(brls::Axis::COLUMN)
    {
        const desk::Page page(this);
        desk::PageHead head(page.header, "Something Wrong?");
        head.addBack(goBack, "Back");

        auto* columns = desk::add(page.column, new desk::Columns(900.0f, 0.0f));
        buildLogs(columns->main);
        buildSettingsApp(columns->side);
        buildActivity(columns->side);
        buildCommunity(columns->side);

        listener = tasksChanged().listen([this](const std::string& key) {
            if (key.empty() || key == "doctor" || key == "build-app" || isCardTask(key))
                refresh();
        });
        refresh();
    }

  private:
    // A part of the page under its heading; gives the panel for what is in it.
    static brls::Box* section(brls::Box* column, const std::string& title)
    {
        auto* head = desk::add(column, desk::heading(title), desk::gap::xl);
        head->setMarginBottom(desk::gap::m);
        return desk::add(column, desk::panel());
    }

    void buildLogs(brls::Box* col)
    {
        auto* p = section(col, "Logs from Your Switch");
        p->addView(desk::body("The game's logs and crash reports, copied to this PC. They can have "
                              "addresses and serial numbers in them, so look before you share."));

        auto* r = desk::hbox();
        r->setMarginTop(desk::gap::m);
        fetchLogsBtn = desk::button("Fetch Logs", desk::Kind::Secondary,
                                    []() { startTask("pull-logs", {"pull-logs"}); });
        r->addView(fetchLogsBtn);

        showLogsBtn = desk::button("Show in Folder", desk::Kind::Secondary, []() {
            std::string dir = task("pull-logs").result["dir"].str();
            if (!dir.empty())
                openFolder(dir);
        });
        showLogsBtn->setMarginLeft(desk::gap::s);
        r->addView(showLogsBtn);
        p->addView(r);

        sendLogsBtn = desk::button("Send Logs", desk::Kind::Secondary, []() {
            std::string dir = task("pull-logs").result["dir"].str();
            desk::confirm(
                "Send logs?",
                "Send the fetched text logs and reports to your configured home server? They can "
                "include addresses and serial numbers.",
                "Send", [dir]() { startTask("send-logs", {"send-logs", dir}); }, desk::Care::Think);
        });
        sendLogsBtn->setMarginTop(desk::gap::s);
        p->addView(sendLogsBtn);

        sendSt = new desk::StatusLine();
        p->addView(sendSt);
        sendProb = new Problem();
        p->addView(sendProb);

        pullSt = new desk::StatusLine();
        pullSt->setMarginTop(desk::gap::s);
        p->addView(pullSt);
        pullProb = new Problem();
        pullProb->setMarginTop(desk::gap::s);
        p->addView(pullProb);

    }
    void buildSettingsApp(brls::Box* col)
    {
        auto* p = section(col, "Settings and Rescue");
        p->addView(desk::body(
            "Two apps for the homebrew menu of your Switch. Rescue helps when the game "
            "does not start. Every copy brings Settings along; this copies both now."));

        auto* r = desk::hbox();
        r->setMarginTop(desk::gap::m);
        pushSettingsBtn = desk::button("Copy Settings and Rescue", desk::Kind::Secondary,
                                       []() { startTask("push-settings", {"push-settings"}); });
        r->addView(pushSettingsBtn);

        openSetupBtn = desk::button("Open Setup", desk::Kind::Secondary,
                                    []() { goTo(Screen::Setup); });
        openSetupBtn->setMarginLeft(desk::gap::s);
        r->addView(openSetupBtn);
        p->addView(r);

        settingsSt = new desk::StatusLine();
        settingsSt->setMarginTop(desk::gap::s);
        p->addView(settingsSt);
        settingsProb = new Problem();
        settingsProb->setMarginTop(desk::gap::s);
        p->addView(settingsProb);

    }

    bool settingsAppBuilt() const
    {
        return !settings().repo.empty() &&
               doctorCheck("settings_app")["status"].str() != "missing";
    }
    static void buildActivity(brls::Box* col)
    {
        auto* p = section(col, "What This App Did");
        p->addView(desk::body("Every command this app ran, and what it answered. Useful when you ask for help."));
        desk::add(p, desk::button("Open Activity", desk::Kind::Secondary, [] { goTo(Screen::Activity); }),
                  desk::gap::m);
    }

    static void buildCommunity(brls::Box* col)
    {
        auto* p = section(col, "Ask for Help");
        p->addView(desk::body("The NX2NX1 Discord is a study and research community for porting NX2 games to NX1. "
                              "Bring your own copy of the game: no game files, keys, or piracy."));
        desk::add(p, desk::button("Join the Discord", desk::Kind::Secondary,
                                  [] { openFolder("https://discord.pkp2nx.com"); }),
                  desk::gap::m);
    }

    void refresh()
    {
        const bool ready = consoleReason().empty(), busy = cardBusy();
        // Logs
        const Task& pullT = task("pull-logs");
        const Task& sendT = task("send-logs");
        fetchLogsBtn->setEnabled(!busy && ready);
        showLogsBtn->setVisibility((pullT.ran && pullT.ok) ? brls::Visibility::VISIBLE
                                                           : brls::Visibility::INVISIBLE);
        bool sendReady = pullT.ran && pullT.ok && pullT.result["send_ready"].truthy();
        showIf(sendLogsBtn, sendReady);
        sendLogsBtn->setEnabled(sendReady && !busy && !sendT.running);

        updateTaskNote(sendT, sendSt, sendProb, "Report ID: " + sendT.result["id"].str());
        size_t fileCount = pullT.result["files"].size();
        std::string pullOk = std::to_string(fileCount) + (fileCount == 1 ? " file in " : " files in ") +
                             desk::homeShort(pullT.result["dir"].str()) + ".";
        updateTaskNote(pullT, pullSt, pullProb, pullOk);
        // Settings and Rescue
        bool built         = settingsAppBuilt();
        bool buildingApp   = running("build-app");
        const Task& pushST = task("push-settings");
        pushSettingsBtn->setEnabled(!busy && built && !buildingApp && ready);
        openSetupBtn->setVisibility(!built ? brls::Visibility::VISIBLE
                                           : brls::Visibility::INVISIBLE);
        updateTaskNote(pushST, settingsSt, settingsProb, "Copied.");
        if (!built || buildingApp)
        {
            if (settings().repo.empty())
                settingsSt->setText("Choose a checkout under Setup first.", desk::color::text2());
            else if (buildingApp)
                settingsSt->setText("Being built under Setup.", desk::color::text2());
            else
                settingsSt->setText("Not built yet.", desk::color::text2());
        }
    }

    TaskListener listener;
    desk::Button* fetchLogsBtn    = nullptr;
    desk::Button* showLogsBtn     = nullptr;
    desk::Button* sendLogsBtn     = nullptr;
    desk::StatusLine* pullSt      = nullptr;
    desk::StatusLine* sendSt      = nullptr;
    Problem* pullProb             = nullptr;
    Problem* sendProb             = nullptr;
    desk::Button* pushSettingsBtn = nullptr;
    desk::Button* openSetupBtn    = nullptr;
    desk::StatusLine* settingsSt  = nullptr;
    Problem* settingsProb         = nullptr;
};

} // namespace

brls::View* gui::makeHelpTab() { return new HelpTab(); }
