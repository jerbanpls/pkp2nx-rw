// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "connection.hpp"
#include "desk.hpp"
#include "engine.hpp"
#include "game_state.hpp"
#include "paths.hpp"
#include "pick.hpp"
#include "screens.hpp"
#include "tasks.hpp"
#include "widgets.hpp"

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

using namespace o2n;
using namespace o2n::gui;

namespace
{

constexpr int MOST_PORT = 65535;

int wayIndex(const std::string& way)
{
    const auto& ways = connectionWays();
    return static_cast<int>(std::find(ways.begin(), ways.end(), way) - ways.begin());
}

class ConsoleTab : public brls::Box
{
  public:
    ConsoleTab() : brls::Box(brls::Axis::COLUMN)
    {
        mode = connectionWay();

        const desk::Page page(this);
        desk::PageHead head(page.header, "Connection");
        head.addBack(goBack, "Back");

        buildConnection(page.column);

        listener = tasksChanged().listen([this](const std::string& key) {
            if (key.empty() || key == "doctor" || isCardTask(key))
                refresh();
        });
        refresh();
    }

  private:
    desk::Life life;
    TaskListener listener;
    // The way chosen on this page. "folder" with no folder yet is saved as FTP, so the setting
    // alone does not say it.
    std::string mode;
    std::string& rememberedFolder = lastCardFolder();

    desk::Segmented* modeSeg  = nullptr;
    desk::Stack* modeStack    = nullptr;
    desk::TextField* hostF    = nullptr;
    desk::TextField* portF    = nullptr;
    desk::Text* portErr       = nullptr;
    desk::TextField* userF    = nullptr;
    desk::TextField* passF    = nullptr;
    desk::PathField* folderPf  = nullptr;
    desk::Button* testBtn      = nullptr;
    desk::StatusLine* cardSt   = nullptr;
    Problem* cardProb          = nullptr;

    // FTP apps show the address as ftp://192.168.1.20:5000, and players type it like that.
    void takeAddressApart()
    {
        std::string& host = settings().host;
        // An address has no spaces; a phone's keyboard adds them, and writes "Ftp://".
        host.erase(std::remove_if(host.begin(), host.end(), [](unsigned char c) { return std::isspace(c); }), host.end());
        if (lower(host.substr(0, 6)) == "ftp://")
            host.erase(0, 6);
        while (!host.empty() && host.back() == '/')
            host.pop_back();
        const size_t colon = host.find(':');
        if (colon == std::string::npos || !isNumber(host.substr(colon + 1), 1, MOST_PORT))
            return;
        settings().port = host.substr(colon + 1);
        host.erase(colon);
        portErr->setText("");
    }

    // The pages for each way, in the order of connectionWays.
    brls::View* ftpPage()
    {
        auto* page = desk::vbox();
        auto* desc = desk::body("Start an FTP app on the console (for example ftpd) and enter "
                                "the address it shows.");
        desc->setFontSize(13.0f);
        desc->setMarginLeft(112.0f);
        desc->setMarginTop(desk::gap::s);
        page->addView(desc);

        auto makeFtpField = [this, page](const std::string& label, const std::string& ph,
                                         std::string* target, bool secret, float fixedW) {
            auto* r  = formRow(label);
            auto* tf = new desk::TextField(ph);
            tf->setText(*target);
            tf->setSecret(secret);
            if (fixedW > 0.0f)
            {
                tf->setGrow(0.0f);
                tf->setWidth(fixedW);
            }
            else
            {
                tf->setMaxWidth(440.0f);
            }
            tf->onCommit = [this, target](const std::string& val) {
                const bool isPort = target == &settings().port;
                if (isPort)
                    portErr->setText(val.empty() || isNumber(val, 1, MOST_PORT) ? "" : "Not changed: a port is a number from 1 to 65535");
                if (isPort && !val.empty() && !isNumber(val, 1, MOST_PORT))
                {
                    portF->setText(*target);
                    return;
                }
                *target = val;
                if (target == &settings().host)
                    takeAddressApart();
                saveSettings();
                refreshDoctor();
                refresh();
            };
            r->addView(tf);
            page->addView(r);
            return tf;
        };

        hostF = makeFtpField("Address", "The address the FTP app shows", &settings().host,
                             false, 0.0f);
        portF = makeFtpField("Port", "5000", &settings().port, false, 120.0f);
        portErr = new desk::Text("", desk::size::body, desk::color::bad());
        portErr->setMarginLeft(desk::gap::m);
        portErr->setShrink(0.0f);
        portF->getParent()->addView(portErr);
        userF = makeFtpField("User", "anonymous", &settings().user, false, 0.0f);
        passF = makeFtpField("Password", "None", &settings().pass, true, 0.0f);
        return page;
    }

    static brls::View* usbPage()
    {
        auto* page = desk::vbox();
#ifdef _WIN32
        const char* msg = "Start a USB file transfer app (MTP) on the console and plug the "
                          "cable in. Uses Windows Portable Devices.";
#else
        const char* msg = "Start a USB file transfer app (MTP) on the console and plug the "
                          "cable in. Needs gio (glib2 and gvfs-mtp).";
#endif
        auto* desc = desk::body(msg);
        desc->setFontSize(13.0f);
        desc->setMarginLeft(112.0f);
        desc->setMarginTop(desk::gap::s);
        page->addView(desc);
        return page;
    }

    brls::View* folderPage()
    {
        auto* page = desk::vbox();
        auto* desc = desk::body(
            "The SD card in a card reader, or any folder that stands in for it.");
        desc->setFontSize(13.0f);
        desc->setMarginLeft(112.0f);
        desc->setMarginTop(desk::gap::s);
        page->addView(desc);

        auto* r    = formRow("Card Folder");
        folderPf   = new desk::PathField(
            "The card's drive, or a folder",
            [this](desk::PathField::Take take) {
                pick(Pick::Folder, "The SD Card", rememberedFolder, take);
            },
            [this, here = life.watch()](const std::string& f) {
                // The page may be gone by the time a folder is picked.
                if (f.empty())
                    return;
                settings().via = f;
                saveSettings();
                refreshDoctor();
                if (here.expired())
                    return;
                rememberedFolder = f;
                refresh();
            });
        folderPf->setGrow(1.0f);
        r->addView(folderPf);
        page->addView(r);

        return page;
    }

    void buildConnection(brls::Box* col)
    {
        auto* p = desk::panel();

        std::vector<std::string> labels = {"Wi-Fi (FTP)"};
        if (connectionWays().size() > 2)
            labels.emplace_back("USB Cable");
        labels.emplace_back("SD Card Folder");

        auto* mr = formRow("Copy Over", true);
        modeSeg  = new desk::Segmented(labels, wayIndex(mode), [this](int idx) {
            const auto& ids = connectionWays();
            if (idx < 0 || static_cast<size_t>(idx) >= ids.size())
                return;
            const std::string& id = ids[idx];
            mode                  = id;
            if (id == "usb")
                settings().via = "usb";
            else if (id == "folder")
                settings().via = rememberedFolder;
            else
                settings().via = "";
            saveSettings();
            refreshDoctor();
            refresh();
        });
        mr->addView(modeSeg);
        p->addView(mr);

        std::vector<brls::View*> pages = {ftpPage()};
        if (connectionWays().size() > 2)
            pages.push_back(usbPage());
        pages.push_back(folderPage());
        modeStack = desk::add(p, new desk::Stack(pages));

        auto* actRow = desk::hbox();
        actRow->setMarginTop(desk::gap::m);
        actRow->setMarginLeft(112.0f);
        testBtn = desk::button("Test the Connection", desk::Kind::Primary, testConnection);
        actRow->addView(testBtn);
        p->addView(actRow);

        cardSt = new desk::StatusLine();
        cardSt->setMarginLeft(112.0f);
        cardSt->setMarginTop(desk::gap::s);
        p->addView(cardSt);

        cardProb = new Problem();
        cardProb->setMarginLeft(112.0f);
        cardProb->setMarginTop(desk::gap::s);
        p->addView(cardProb);

        col->addView(p);
    }

    void refresh()
    {
        std::string reason = connectionMissing(mode, rememberedFolder);
        bool ready         = reason.empty();
        bool busy          = cardBusy();

        modeSeg->setChosen(wayIndex(mode));
        modeStack->showPage(static_cast<size_t>(wayIndex(mode)));
        hostF->setPlaceholder(addressFromEnv() ? "From .env in the checkout"
                                               : "The address the FTP app shows");
        hostF->setText(settings().host);
        portF->setText(settings().port);
        userF->setText(settings().user);
        passF->setText(settings().pass);
        folderPf->field->setText(rememberedFolder);

        modeSeg->setEnabled(!busy);
        hostF->setEnabled(!busy);
        portF->setEnabled(!busy);
        userF->setEnabled(!busy);
        passF->setEnabled(!busy);
        folderPf->field->setEnabled(!busy);
        folderPf->browse->setEnabled(!busy);

        const Task& cardT = task("card");
        bool tested       = cardT.ran && consoleReach() != Reach::Unknown;
        testBtn->setEnabled(!busy && ready);
        if (cardT.running)
        {
            cardSt->setProgress(-1.0f, "Connecting\u2026");
        }
        else if (busy)
        {
            cardSt->setText("SD card busy.", desk::color::text2());
        }
        else if (!ready)
        {
            cardSt->setText(reason, desk::color::text2());
        }
        else if (tested && !cardT.ok)
        {
            cardSt->clear();
        }
        else if (tested && consoleReach() == Reach::Bad && !cardLocked())
        {
            // The test passed, but something after it did not get through.
            cardSt->setText(reachText() + ". Connect it again, then test.", desk::color::bad());
        }
        else if (tested && cardT.ok)
        {
            std::string msg = "Reached the SD card. ";
            const bool locked = cardT.result["locked"].truthy();
            if (locked)
            {
                msg = "The SD card is locked. Check its small switch, or your rights for this folder.";
            }
            else if (cardUsedSince(cardT.finished))
            {
                // What the test saw there is old.
            }
            else if (!cardT.result["ounce2nx"].truthy())
            {
                msg += "No PKP2NX files on it yet.";
            }
            else if (cardT.result["games"].size() == 0)
            {
                msg += "No games on it yet.";
            }
            else
            {
                msg += "Games on it: ";
                const auto& g = cardT.result["games"];
                for (size_t i = 0; i < g.size(); ++i)
                {
                    if (i > 0)
                        msg += ", ";
                    msg += g[i].str();
                }
                msg += ".";
            }
            cardSt->setText(msg, locked ? desk::color::bad() : desk::color::ok());
        }
        else
        {
            cardSt->clear();
        }
        if (!cardT.running)
            cardProb->set((tested && !cardT.ok && ready) ? &cardT : nullptr);
    }
};

} // namespace

brls::View* gui::makeConsoleTab() { return new ConsoleTab(); }
