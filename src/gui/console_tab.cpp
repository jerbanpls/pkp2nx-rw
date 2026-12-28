// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "connection.hpp"
#include "desk.hpp"
#include "engine.hpp"
#include "pick.hpp"
#include "screens.hpp"
#include "tasks.hpp"
#include "widgets.hpp"

#include <algorithm>
#include <string>
#include <vector>

using namespace o2n;
using namespace o2n::gui;

namespace
{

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
        if (mode == "folder")
            rememberedFolder = settings().via;

        const desk::Page page(this);
        desk::PageHead head(page.header, "Connection");
        head.addBack(goBack, "Back");

        buildConnection(page.column);
        buildLinkPlay(page.column);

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
    std::string rememberedFolder;

    desk::Segmented* modeSeg  = nullptr;
    desk::Stack* modeStack    = nullptr;
    desk::TextField* hostF    = nullptr;
    desk::TextField* portF    = nullptr;
    desk::TextField* userF    = nullptr;
    desk::TextField* passF    = nullptr;
    desk::PathField* folderPf  = nullptr;
    desk::Button* testBtn      = nullptr;
    desk::StatusLine* cardSt   = nullptr;
    Problem* cardProb          = nullptr;
    desk::Button* linkBtn      = nullptr;
    desk::StatusLine* linkSt   = nullptr;
    Problem* linkProb          = nullptr;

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
                *target = val;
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
        testBtn = desk::button("Test the Connection", desk::Kind::Primary, []() {
            startTask("card", {"card"}, [](const Task& t) {
                const auto& dropped = t.result["dropped"];
                for (const auto& part : dropped.members())
                    refreshGame(part.first);
            });
        });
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

    // PKP2NX does not carry ldn_mitm: its author's page, and the way to the card for that file.
    void buildLinkPlay(brls::Box* col)
    {
        auto* h = desk::add(col, desk::heading("Link Play Support"), desk::gap::xxl);
        h->setMarginBottom(desk::gap::m);
        auto* p = desk::panel();
        p->addView(desk::body("Link Play over your home network needs ldn_mitm, a program by spacemeowx2. Only for Link Play: "
                              "you don't need it to play alone."));
        desk::add(p, desk::body("1. Get it from the author. On the page, sign in with a free GitHub account, open the "
                                "newest entry, and download the file named sdcard under Artifacts."),
                  desk::gap::s);
        desk::add(p, desk::body("2. Choose that file here. Another version, or a version by someone else, works the same way."),
                  desk::gap::s);
        desk::add(p, desk::body("3. On your Switch, open PKP2NX, then Extras, then Link Play Support."), desk::gap::s);

        auto* row = desk::hbox();
        row->addView(desk::button("Get It from the Author", desk::Kind::Secondary, [] {
            openFolder("https://github.com/spacemeowx2/ldn_mitm/actions/workflows/nightly.yml?query=is%3Asuccess");
        }));
        linkBtn = desk::add(row, desk::button("Use My Own File", desk::Kind::Secondary, [] {
            pick(Pick::File, "ldn_mitm", "", [](const std::string& file) {
                if (!file.empty())
                    startTask("link-play", {"link-play", file});
            }, {"ldn_mitm", "*.zip *.nsp"});
        }), desk::gap::s);
        desk::add(p, row, desk::gap::m);
        linkSt   = desk::add(p, new desk::StatusLine(), desk::gap::s);
        linkProb = desk::add(p, new Problem(), desk::gap::s);
        col->addView(p);
    }

    void refreshLinkPlay(bool ready)
    {
        const bool offered = protocolMinor() >= 16;
        linkBtn->setEnabled(offered && ready && !cardBusy());
        const Task& t = task("link-play");
        updateTaskNote(t, linkSt, linkProb, "Copied. Now open PKP2NX on your Switch, then Extras, then Link Play Support.");
        if (!t.running && (!offered || !ready))
            linkSt->setText(!ready ? "Set up the connection first." : protocolMinor() > 0
                                ? "The PKP2NX version in use can't do this yet. Update it under Setup." : "",
                            desk::color::text2());
    }

    void refresh()
    {
        std::string reason = connectionMissing(mode, rememberedFolder);
        bool ready         = reason.empty();
        bool busy          = cardBusy();
        refreshLinkPlay(ready);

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
        else if (tested && cardT.ok)
        {
            std::string msg = "Reached the SD card. ";
            if (!cardT.result["ounce2nx"].truthy())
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
            cardSt->setText(msg, desk::color::ok());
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
