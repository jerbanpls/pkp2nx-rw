// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "desk.hpp"
#include "engine.hpp"
#include "pick.hpp"
#include "screens.hpp"
#include "tasks.hpp"
#include "widgets.hpp"

#include <memory>
#include <string>
#include <vector>

namespace o2n::gui
{
namespace
{

std::string g_testedFingerprint;

std::string connFingerprint()
{
    const auto& s = settings();
    return s.via + "\n" + s.host + "\n" + s.port + "\n" + s.user;
}

std::string activeModeId()
{
    const std::string& v = settings().via;
    if (v.empty() || v == "ftp")
        return "ftp";
    if (v == "usb" || v == "mtp")
        return "usb";
    return "folder";
}

bool hasUsbTransport()
{
#if defined(_WIN32) || defined(__linux__)
    return true;
#else
    return false;
#endif
}

std::vector<std::string> transportIds()
{
    std::vector<std::string> ids = {"ftp"};
    if (hasUsbTransport())
        ids.emplace_back("usb");
    ids.emplace_back("folder");
    return ids;
}

int modeIndex(const std::string& id)
{
    auto ids = transportIds();
    for (size_t i = 0; i < ids.size(); ++i)
    {
        if (ids[i] == id)
            return static_cast<int>(i);
    }
    return 0;
}

bool hasEnvFallback()
{
    if (!settings().host.empty())
        return false;
    const auto& checks = task("doctor").result["checks"];
    for (size_t i = 0; i < checks.size(); ++i)
    {
        if (checks[i]["id"].str() == "console")
            return checks[i]["detail"].str().find(".env") != std::string::npos;
    }
    return false;
}

std::string readinessReason(const std::string& mode, const std::string& folderPath)
{
    if (settings().repo.empty())
        return "Choose a checkout under Setup first.";
    if (mode == "ftp" && settings().host.empty() && !hasEnvFallback())
        return "Enter the address the console's FTP app shows.";
    if (mode == "folder" && folderPath.empty())
        return "Choose the folder first.";
    return {};
}

brls::Box* formRow(const std::string& label, bool first = false)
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

void updateTaskNote(const Task& t, desk::StatusLine* status, Problem* prob,
                    const std::string& okText)
{
    if (!t.running)
    {
        if (t.ran && !t.ok && t.code != "stopped")
            prob->set(&t);
        else
            prob->set(nullptr);
    }

    if (t.running)
        status->setProgress(progressFraction(t), progressText(t));
    else if (t.ran && !t.ok && t.code == "stopped")
        status->setText("Stopped.", desk::color::text2());
    else if (t.ran && t.ok)
        status->setText(okText, desk::color::ok());
    else
        status->clear();
}

class ConsoleTab : public brls::Box
{
  public:
    ConsoleTab()
        : brls::Box(brls::Axis::COLUMN),
          alive(std::make_shared<bool>(true)),
          listener([this](const std::string& key) {
              if (key.empty() || key == "doctor" || key == "build-app" || isCardTask(key) ||
                  key == "lsfg-preview")
                  refresh();
          })
    {
        mode = activeModeId();
        if (mode == "folder")
            rememberedFolder = settings().via;

        desk::Page pg = desk::page();
        pg.root->setGrow(1.0f);
        addView(pg.root);
        desk::pageHead(pg.header, "Console");

        auto* cols = new desk::Columns(1100.0f);
        pg.column->addView(cols);

        buildConnection(cols->main);
        buildLogs(cols->side);
        buildLsfg(cols->side);
        buildSettingsApp(cols->side);
        buildLoadingScreen(cols->side);

        refresh();
    }

    ~ConsoleTab() override
    {
        *alive = false;
    }

  private:
    std::shared_ptr<bool> alive;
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
    desk::PathField folderPf{};
    desk::StatusLine* folderSt = nullptr;
    desk::Button* testBtn      = nullptr;
    desk::StatusLine* cardSt   = nullptr;
    Problem* cardProb          = nullptr;

    desk::Button* fetchLogsBtn = nullptr;
    desk::Button* showLogsBtn  = nullptr;
    desk::Button* sendLogsBtn  = nullptr;
    desk::StatusLine* sendSt   = nullptr;
    Problem* sendProb          = nullptr;
    desk::StatusLine* pullSt   = nullptr;
    Problem* pullProb          = nullptr;

    desk::Button* lsfgShowBtn    = nullptr;
    desk::Button* lsfgInstallBtn = nullptr;
    desk::StatusLine* lsfgSt     = nullptr;
    Problem* lsfgProb            = nullptr;

    desk::Button* pushSettingsBtn = nullptr;
    desk::Button* openSetupBtn    = nullptr;
    desk::StatusLine* settingsSt  = nullptr;
    Problem* settingsProb         = nullptr;
    std::vector<desk::Button*> loadingBtns;
    desk::StatusLine* loadingSt   = nullptr;
    Problem* loadingProb          = nullptr;

    void buildConnection(brls::Box* col)
    {
        auto* h = desk::heading("Connection");
        h->setMarginBottom(desk::gap::m);
        col->addView(h);

        auto* p = desk::panel();

        std::vector<std::string> labels = {"Wi-Fi (FTP)"};
        if (hasUsbTransport())
            labels.emplace_back("USB cable");
        labels.emplace_back("SD card folder");

        auto* mr = formRow("Copy over", true);
        modeSeg  = new desk::Segmented(labels, modeIndex(mode), [this](int idx) {
            auto ids = transportIds();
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

        modeStack = new desk::Stack();
        p->addView(modeStack);

        // FTP page (tallest first)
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
                tf->onCommit([this, target](const std::string& val) {
                    *target = val;
                    saveSettings();
                    refreshDoctor();
                    refresh();
                });
                r->addView(tf);
                page->addView(r);
                return tf;
            };

            hostF = makeFtpField("Address", "The address the FTP app shows", &settings().host,
                                 false, 0.0f);
            portF = makeFtpField("Port", "5000", &settings().port, false, 120.0f);
            userF = makeFtpField("User", "anonymous", &settings().user, false, 0.0f);
            passF = makeFtpField("Password", "None", &settings().pass, true, 0.0f);
            modeStack->addPage(page);
        }

        // USB page
        if (hasUsbTransport())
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
            modeStack->addPage(page);
        }

        // Folder page
        {
            auto* page = desk::vbox();
            auto* desc = desk::body(
                "The SD card in a card reader, or any folder that stands in for it.");
            desc->setFontSize(13.0f);
            desc->setMarginLeft(112.0f);
            desc->setMarginTop(desk::gap::s);
            page->addView(desc);

            auto guard = alive;
            auto* r    = formRow("Card folder");
            folderPf   = desk::pathField(
                "The SD card, or a folder that stands in for it",
                [this](std::function<void(const std::string&)> cb) {
                    pickFolder("The SD card", rememberedFolder, cb);
                },
                [this, guard](const std::string& f) {
                    // The page may be gone by the time a folder is picked.
                    if (f.empty())
                        return;
                    settings().via = f;
                    saveSettings();
                    refreshDoctor();
                    if (!*guard)
                        return;
                    rememberedFolder = f;
                    refresh();
                });
            folderPf.box->setGrow(1.0f);
            r->addView(folderPf.box);
            page->addView(r);

            folderSt = new desk::StatusLine();
            folderSt->setMarginLeft(112.0f);
            folderSt->setMarginTop(desk::gap::s);
            page->addView(folderSt);
            modeStack->addPage(page);
        }

        auto* actRow = desk::hbox();
        actRow->setMarginTop(desk::gap::m);
        actRow->setMarginLeft(112.0f);
        testBtn = desk::button("Test the connection", desk::Kind::Primary, []() {
            g_testedFingerprint = connFingerprint();
            startTask("card", {"card"}, [](const Task& t) {
                const auto& dropped = t.result["dropped"];
                for (const auto& [k, _] : dropped.o)
                    refreshGame(k);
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

    void buildLogs(brls::Box* col)
    {
        auto* h = desk::heading("Logs");
        h->setMarginBottom(desk::gap::m);
        col->addView(h);

        auto* p = desk::panel();
        p->addView(desk::body("Runtime logs and crash reports (with addresses and serials)."));

        auto* r = desk::hbox();
        r->setMarginTop(desk::gap::m);
        fetchLogsBtn = desk::button("Fetch logs", desk::Kind::Secondary,
                                    []() { startTask("pull-logs", {"pull-logs"}); });
        r->addView(fetchLogsBtn);

        showLogsBtn = desk::button("Show in folder", desk::Kind::Secondary, []() {
            std::string dir = task("pull-logs").result["dir"].str();
            if (!dir.empty())
                openFolder(dir);
        });
        showLogsBtn->setMarginLeft(desk::gap::s);
        r->addView(showLogsBtn);
        p->addView(r);

        sendLogsBtn = desk::button("Send logs", desk::Kind::Secondary, []() {
            std::string dir = task("pull-logs").result["dir"].str();
            desk::confirm(
                "Send logs?",
                "Send the fetched text logs and reports to your configured home server? They can "
                "include addresses and serial numbers.",
                "Send", [dir]() { startTask("send-logs", {"send-logs", dir}); }, false, false);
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

        col->addView(p);
    }

    void buildLsfg(brls::Box* col)
    {
        auto* h = desk::heading("Set up experimental LSFG");
        h->setMarginTop(desk::gap::xxl);
        h->setMarginBottom(desk::gap::m);
        col->addView(h);

        auto* p = desk::panel();
        p->addView(desk::body("720p performance, 2x, FP32, HDR off. Preview only. Nothing is "
                              "uploaded, installed or enabled. Generation requires Linux and your "
                              "licensed DLL."));

        auto* dllBtn = desk::button("Choose Lossless.dll", desk::Kind::Secondary, []() {
            pickFile("Select your licensed Lossless.dll", "", {"Lossless Scaling", "*.dll"},
                     [](const std::string& path) {
                         if (!path.empty())
                             startTask("lsfg-preview", {"lsfg-preview", "dll", path});
                     });
        });
        dllBtn->setMarginTop(desk::gap::s);
        p->addView(dllBtn);

        auto* impBtn = desk::button("Import prepared cache", desk::Kind::Secondary, []() {
            pickFolder("Choose the folder containing manifest.bin", "",
                       [](const std::string& path) {
                           if (!path.empty())
                               startTask("lsfg-preview", {"lsfg-preview", "cache", path});
                       });
        });
        impBtn->setMarginTop(desk::gap::s);
        p->addView(impBtn);

        if (!pickersAvailable())
            p->addView(desk::body("Install zenity or kdialog to select files and folders."));

        lsfgShowBtn = desk::button("Show validated cache", desk::Kind::Secondary, []() {
            std::string dir = task("lsfg-preview").result["dir"].str();
            if (!dir.empty())
                openFolder(dir);
        });
        lsfgShowBtn->setMarginTop(desk::gap::s);
        p->addView(lsfgShowBtn);

        lsfgInstallBtn = desk::button("Install validated cache", desk::Kind::Secondary, []() {
            const Task& prev = task("lsfg-preview");
            if (!prev.ok || prev.running || cardBusy())
                return;
            std::string dir  = prev.result["dir"].str();
            std::string mode = activeModeId();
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
                "Install the LSFG cache?",
                "Copy the validated cache to " + target +
                    " (lsfg/cache/ in /switch/pkp2nx, or /switch/ounce2nx on older setups)? The "
                    "current cache there is kept until the new one is checked. Close the game "
                    "first.",
                "Install", [dir]() { startTask("lsfg-install", {"lsfg-install", dir}); }, false,
                false);
        });
        lsfgInstallBtn->setMarginTop(desk::gap::s);
        p->addView(lsfgInstallBtn);

        lsfgSt = new desk::StatusLine();
        p->addView(lsfgSt);
        lsfgProb = new Problem();
        p->addView(lsfgProb);

        col->addView(p);
    }

    void buildSettingsApp(brls::Box* col)
    {
        auto* h = desk::heading("Settings and Rescue");
        h->setMarginTop(desk::gap::xxl);
        h->setMarginBottom(desk::gap::m);
        col->addView(h);

        auto* p = desk::panel();
        p->addView(desk::body(
            "Both launch from the homebrew menu. Recovery requires signed evidence from your PC."));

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

        col->addView(p);
    }

    /* The same choice as in the console's settings app. It needs the card. */
    void buildLoadingScreen(brls::Box* col)
    {
        auto* h = desk::heading("Loading screen");
        h->setMarginTop(desk::gap::xxl);
        h->setMarginBottom(desk::gap::m);
        col->addView(h);

        auto* p = desk::panel();
        p->addView(desk::body("The picture Pokopia shows while it starts. The next start uses it."));
        auto* r = desk::hbox();
        r->setMarginTop(desk::gap::m);
        static const char* const names[][2] = {{"Light", "light"}, {"Dark", "dark"}, {"Off", "off"}};
        for (const auto& n : names)
        {
            const std::string value = n[1];
            auto* b = desk::button(n[0], desk::Kind::Secondary, [value]() {
                startTask("loading-screen", {"loading-screen", "pokopia", value});
            });
            if (!loadingBtns.empty())
                b->setMarginLeft(desk::gap::s);
            loadingBtns.push_back(b);
            r->addView(b);
        }
        p->addView(r);
        loadingSt = new desk::StatusLine();
        loadingSt->setMarginTop(desk::gap::s);
        p->addView(loadingSt);
        loadingProb = new Problem();
        loadingProb->setMarginTop(desk::gap::s);
        p->addView(loadingProb);
        col->addView(p);
    }

    bool settingsAppBuilt() const
    {
        if (settings().repo.empty())
            return false;
        const auto& checks = task("doctor").result["checks"];
        for (size_t i = 0; i < checks.size(); ++i)
        {
            if (checks[i]["id"].str() == "settings_app")
                return checks[i]["status"].str() != "missing";
        }
        return true;
    }

    void refresh()
    {
        std::string reason = readinessReason(mode, rememberedFolder);
        bool ready         = reason.empty();
        bool busy          = cardBusy();

        modeSeg->setChosen(modeIndex(mode));
        modeStack->showPage(static_cast<size_t>(modeIndex(mode)));
        hostF->setPlaceholder(hasEnvFallback() ? "From .env in the checkout"
                                               : "The address the FTP app shows");
        hostF->setText(settings().host);
        portF->setText(settings().port);
        userF->setText(settings().user);
        passF->setText(settings().pass);
        folderPf.field->setText(rememberedFolder);
        if (rememberedFolder.empty())
            folderSt->setText("Choose it: until then copies go over FTP.", desk::color::warn());
        else
            folderSt->clear();

        modeSeg->setEnabled(!busy);
        hostF->setEnabled(!busy);
        portF->setEnabled(!busy);
        userF->setEnabled(!busy);
        passF->setEnabled(!busy);
        folderPf.field->setEnabled(!busy);
        desk::enable(folderPf.browse, !busy);

        const Task& cardT = task("card");
        bool tested       = cardT.ran && (g_testedFingerprint == connFingerprint());
        desk::enable(testBtn, !busy && ready);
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
                msg += "Nothing of PKP2NX on it yet.";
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

        // Logs
        const Task& pullT = task("pull-logs");
        const Task& sendT = task("send-logs");
        desk::enable(fetchLogsBtn, !busy && ready);
        showLogsBtn->setVisibility((pullT.ran && pullT.ok) ? brls::Visibility::VISIBLE
                                                           : brls::Visibility::INVISIBLE);
        bool sendReady = pullT.ran && pullT.ok && pullT.result["send_ready"].truthy();
        sendLogsBtn->setVisibility(sendReady ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
        desk::enable(sendLogsBtn, sendReady && !busy && !sendT.running);

        updateTaskNote(sendT, sendSt, sendProb, "Report ID: " + sendT.result["id"].str());
        size_t fileCount = pullT.result["files"].size();
        std::string pullOk = std::to_string(fileCount) + (fileCount == 1 ? " file in " : " files in ") +
                             desk::homeShort(pullT.result["dir"].str()) + ".";
        updateTaskNote(pullT, pullSt, pullProb, pullOk);

        // LSFG
        const Task& prevT = task("lsfg-preview");
        const Task& instT = task("lsfg-install");
        desk::enable(lsfgShowBtn, prevT.ran && prevT.ok && !prevT.running);
        desk::enable(lsfgInstallBtn,
                     prevT.ran && prevT.ok && !prevT.running && !instT.running && !busy && ready);
        if (instT.running || !instT.error.empty() || (instT.ran && instT.ok))
            updateTaskNote(instT, lsfgSt, lsfgProb, "Installed to lsfg/cache/ in the PKP2NX folder.");
        else
            updateTaskNote(prevT, lsfgSt, lsfgProb, prevT.result["preview"].str());

        // Settings and Rescue
        bool built         = settingsAppBuilt();
        bool buildingApp   = running("build-app");
        const Task& pushST = task("push-settings");
        desk::enable(pushSettingsBtn, !busy && built && !buildingApp && ready);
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

        for (auto* b : loadingBtns)
            desk::enable(b, !busy && ready);
        const Task& loadingT = task("loading-screen");
        updateTaskNote(loadingT, loadingSt, loadingProb,
                       "On the card: " + loadingT.result["loading_screen"].str() + ".");
    }
};

} // namespace

brls::View* makeConsoleTab()
{
    return new ConsoleTab();
}

} // namespace o2n::gui
