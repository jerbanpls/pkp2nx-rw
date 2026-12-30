// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "connection.hpp"
#include "desk.hpp"
#include "engine.hpp"
#include "game_state.hpp"
#include "pick.hpp"
#include "screens.hpp"
#include "tasks.hpp"
#include "widgets.hpp"

#include <algorithm>
#include <iterator>
#include <string>
#include <unordered_map>
#include <vector>

using namespace o2n;
using namespace o2n::gui;

namespace
{

struct StatusLook
{
    const char* word;
    NVGcolor color;
    uint32_t glyph;
};

StatusLook statusLook(const std::string& status)
{
    if (status == "ok")
        return {"Ready", desk::color::ok(), desk::glyph::CHECK};
    if (status == "missing")
        return {"Missing", desk::color::bad(), desk::glyph::ERROR};
    if (status == "warn")
        return {"Low", desk::color::warn(), desk::glyph::WARN};
    return {"Not installed", desk::color::text3(), desk::glyph::TODO};
}

bool devView()
{
    return settings().view == "dev";
}

// What a player chooses here. The rest shows in their view only when it needs them.
bool forPlayers(const std::string& id)
{
    return id == "keys" || id == "work";
}

bool needsAttention(const std::string& id, const json::Value& check)
{
    const Task& python       = task("setup-python");
    const std::string status = check["status"].str();
    return status == "missing" || status == "warn" ||
           (id == "shader_python" && (python.running || (python.ran && !python.ok)));
}

// Whether the PKP2NX folder is somebody's own copy of the source. Only there are the tools for
// building PKP2NX itself of use; a folder the app has set up brings everything built.
bool ownSource()
{
    return !settings().repo.empty() && checkoutOrigin(settings().repo).empty();
}

// Whether PKP2NX can be built on this computer. Its programs for the console cannot be on Windows.
bool canBuildApp()
{
    static constexpr const char* kTools[] = {"devkitpro", "make", "cmake", "ninja"};
    return ownSource() && protocolMinor() >= 3 && hello()["platform"].str() != "windows" &&
           std::all_of(std::begin(kTools), std::end(kTools), [](const char* tool) {
               return doctorCheck(tool)["status"].str() == "ok";
           });
}

void triggerBuildApp()
{
    if (running("build-app") || anyRunning("nsp:"))
        return;
    startTask("build-app", {"build-app"}, [](const Task&) { refreshAll(); });
}

class SetupTab : public brls::Box
{
  public:
    SetupTab() : brls::Box(brls::Axis::COLUMN)
    {
        const desk::Page page(this);
        desk::PageHead head(page.header, "Setup");
        head.addBack(goBack, "Back");
        head.actions->addView(new desk::Segmented({"Normal", "Show All"}, devView() ? 1 : 0, [this](int i) {
            settings().view = i == 1 ? "dev" : "";
            saveSettings();
            refreshCheckout();
            refreshChecks();
        }));
        refreshBtn = desk::button("Refresh", desk::Kind::Secondary, []() { refreshDoctor(); });
        refreshBtn->setMarginLeft(desk::gap::m);
        head.actions->addView(refreshBtn);

        buildCheckoutSection(page.column);

        auto* compHeadRow = desk::hbox();
        compHeadRow->setHeight(desk::LINE_HEIGHT + 2.0f);
        compHeadRow->setMarginBottom(desk::gap::m);
        compHeadRow->addView(desk::heading("This Computer"));
        compSummary = desk::caption("");
        compSummary->setMarginLeft(desk::gap::m);
        compHeadRow->addView(compSummary);
        page.column->addView(compHeadRow);

        checksArea = desk::vbox();
        page.column->addView(checksArea);

        buildLoadingScreen(page.column);
        buildModSwitches(page.column);

        refreshCheckout();
        refreshChecks();
        refreshLoadingScreen();
        refreshModSwitches();

        listener = tasksChanged().listen([this](const std::string& key) { taskChanged(key); });
    }

  private:
    void taskChanged(const std::string& key)
    {
        const bool all = key.empty() || key == "doctor";
        if (all || key == "setup-python" || startsWith(key, "shaders:") || startsWith(key, "watch:"))
            refreshChecks();
        if (key == "build-app" || key.rfind("nsp:", 0) == 0)
            refreshBuildBox();
        if (all || key == "games" || key == "bundled")
            refreshCheckout();
        if (all || isCardTask(key))
        {
            refreshLoadingScreen();
            refreshModSwitches();
        }
    }

    desk::Life life;
    TaskListener listener;

    desk::Button* refreshBtn = nullptr;
    brls::Box* checkoutBox = nullptr;
    desk::PathField* repoPf = nullptr;
    desk::Text* repoNote       = nullptr;
    brls::Box* bundledBox      = nullptr;
    desk::StatusLine* bundSt   = nullptr;
    desk::Button* bundUseBtn   = nullptr;
    Problem* bundProb          = nullptr;

    desk::Text* compSummary = nullptr;
    brls::Box* checksArea   = nullptr;
    std::string checksKey;

    desk::Button* buildAppBtn    = nullptr;
    desk::Button* stopBuildBtn   = nullptr;
    desk::StatusLine* buildSt    = nullptr;
    Problem* buildProb           = nullptr;
    std::vector<desk::Button*> buildItBtns;

    std::vector<desk::Button*> loadingBtns;
    desk::StatusLine* loadingSt = nullptr;
    Problem* loadingProb        = nullptr;

    static constexpr float PICTURE_WIDTH = 180.0f;

    // What the console then shows; "off" is the game's own black screen, and
    // "ditto" the game's own loading screen, of which we have no picture.
    static brls::View* loadingPicture(const std::string& value)
    {
        const float height = PICTURE_WIDTH * 9.0f / 16.0f;
        if (value != "off" && value != "ditto")
        {
            auto* picture = new brls::Image();
            picture->setDimensions(PICTURE_WIDTH, height);
            picture->setCornerRadius(desk::CONTROL_RADIUS);
            picture->setImageFromRes("img/loading_" + value + ".png");
            return picture;
        }
        auto* black = desk::vbox();
        black->setDimensions(PICTURE_WIDTH, height);
        black->setCornerRadius(desk::CONTROL_RADIUS);
        black->setBackgroundColor(nvgRGB(0, 0, 0));
        black->setJustifyContent(brls::JustifyContent::CENTER);
        black->setAlignItems(brls::AlignItems::CENTER);
        black->addView(desk::caption(value == "off" ? "The game's own black screen"
                                                     : "The game's own loading screen"));
        return black;
    }

    // The same choice as in the console's settings app. It needs the card.
    void buildLoadingScreen(brls::Box* col)
    {
        auto* h = desk::heading("Loading Screen");
        h->setMarginTop(desk::gap::m);
        h->setMarginBottom(desk::gap::m);
        col->addView(h);

        auto* p = desk::panel();
        p->addView(desk::body("The picture Pokopia shows while it starts. The next start uses it. "
                              "With Ditto, your Switch first saves the game's own loading screen "
                              "when you load a world, and shows it from the start after that. "
                              "Until then it shows Light. Ditto is the default."));
        auto* r = desk::hbox();
        r->setMarginTop(desk::gap::m);
        r->setAlignItems(brls::AlignItems::FLEX_START);
        static const char* const names[][2] = {
            {"Light", "light"}, {"Dark", "dark"}, {"Ditto", "ditto"}, {"Off", "off"}};
        for (const auto& n : names)
        {
            const std::string value = n[1];
            auto* choice = desk::vbox();
            choice->setWidth(PICTURE_WIDTH);
            choice->setMarginRight(desk::gap::m);
            choice->addView(loadingPicture(value));
            auto* b = desk::button(n[0], desk::Kind::Secondary, [value]() {
                startTask("loading-screen", {"loading-screen", "pokopia", value});
            });
            b->setWidth(PICTURE_WIDTH);
            b->setMarginTop(desk::gap::s);
            loadingBtns.push_back(b);
            choice->addView(b);
            r->addView(choice);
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

    // The buttons and the status line of a choice that a task writes to the card.
    static void refreshCardChoice(const std::vector<desk::Button*>& buttons, const Task& t,
                                  desk::StatusLine* status, Problem* problem,
                                  const std::string& done)
    {
        const bool ready = consoleReason().empty();
        for (auto* b : buttons)
            b->setEnabled(!cardBusy() && ready);
        updateTaskNote(t, status, problem, done);
        if (!ready && !t.running)
            status->setText("Connect your Switch on the Connection page first.",
                            desk::color::text2());
    }

    void refreshLoadingScreen()
    {
        const Task& t = task("loading-screen");
        refreshCardChoice(loadingBtns, t, loadingSt, loadingProb,
                          "On the card: " + t.result["loading_screen"].str() + ".");
    }

    // A switch of the console's settings app that a task writes to the card.
    struct CardSwitch
    {
        std::vector<desk::Button*> buttons;
        desk::StatusLine* status = nullptr;
        Problem* problem         = nullptr;
    };
    CardSwitch vanilla, modTabs;

    // `task` is also the engine's word; each choice is a button's name and the engine's value.
    static void buildCardSwitch(brls::Box* col, CardSwitch& made, const std::string& title, const std::string& about,
                                const std::string& task, const std::vector<std::pair<std::string, std::string>>& choices)
    {
        auto* h = desk::heading(title);
        h->setMarginTop(desk::gap::xxl);
        h->setMarginBottom(desk::gap::m);
        col->addView(h);

        auto* p = desk::panel();
        p->addView(desk::body(about));
        auto* r = desk::hbox();
        r->setMarginTop(desk::gap::m);
        for (const auto& choice : choices)
        {
            auto* b = desk::button(choice.first, desk::Kind::Secondary,
                                   [task, value = choice.second]() { startTask(task, {task, "pokopia", value}); });
            b->setWidth(PICTURE_WIDTH);
            b->setMarginRight(desk::gap::m);
            made.buttons.push_back(b);
            r->addView(b);
        }
        p->addView(r);
        made.status = new desk::StatusLine();
        made.status->setMarginTop(desk::gap::s);
        p->addView(made.status);
        made.problem = new Problem();
        made.problem->setMarginTop(desk::gap::s);
        p->addView(made.problem);
        col->addView(p);
    }

    void buildModSwitches(brls::Box* col)
    {
        buildCardSwitch(col, vanilla, "Vanilla Mode",
                        "Play Pokopia as it came: no mods, no cheats, and none of our tabs or buttons in the game. "
                        "Graphics settings and frame generation stay in the apps. Your mods keep their settings for "
                        "when you turn this off. The next start of the game uses your choice. Close the game first.",
                        "vanilla", {{"Turn On", "on"}, {"Turn Off", "off"}});
        buildCardSwitch(col, modTabs, "Mods and Cheats Tabs",
                        "Pokopia's Settings screen has tabs for mods and cheats. Hide them if you "
                        "would rather not see them. Mods that are on stay on, and you can show the "
                        "tabs again here or in the PKP2NX app on your Switch. The next start of the "
                        "game uses your choice. Close the game first.",
                        "mod-tabs", {{"Show the Tabs", "shown"}, {"Hide the Tabs", "hidden"}});
    }

    void refreshModSwitches()
    {
        const Task& mode = task("vanilla");
        refreshCardChoice(vanilla.buttons, mode, vanilla.status, vanilla.problem,
                          mode.result["vanilla"].str() == "on" ? "Vanilla Mode is on." : "Vanilla Mode is off.");
        const Task& tabs = task("mod-tabs");
        refreshCardChoice(modTabs.buttons, tabs, modTabs.status, modTabs.problem,
                          tabs.result["mod_tabs"].str() == "hidden"
                              ? "The Mods, Cheats, and Testing tabs are hidden."
                              : "The Mods, Cheats, and Testing tabs are shown.");
    }

    void buildCheckoutSection(brls::Box* column)
    {
        auto* col = checkoutBox = desk::vbox();
        checkoutBox->setMarginBottom(desk::gap::xxl);
        column->addView(checkoutBox);

        auto* h = desk::heading("Checkout");
        h->setMarginBottom(desk::gap::m);
        col->addView(h);

        auto* p = desk::panel();
        repoPf     = new desk::PathField(
            "The folder of a PKP2NX checkout",
            [](desk::PathField::Take take) {
                pick(Pick::Folder, "The PKP2NX Folder", settings().repo, take);
            },
            [this, here = life.watch()](const std::string& path) {
                // The page may be gone by the time a folder is picked.
                if (path.empty())
                    return;
                const std::string why = useRepo(path);
                if (here.expired())
                    return;
                refreshCheckout();
                if (!why.empty())
                {
                    repoNote->setText(tidy(why));
                    repoNote->setTextColor(desk::color::bad());
                }
            });
        p->addView(repoPf);

        repoNote = desk::caption("");
        repoNote->setIsWrapping(true);
        repoNote->setMarginTop(desk::gap::s);
        repoNote->setTextColor(desk::color::text2());
        p->addView(repoNote);

        bundledBox = desk::vbox();
        bundledBox->setMarginTop(desk::gap::m);
        auto* br = desk::hbox();
        br->setHeight(desk::CONTROL_HEIGHT);
        bundSt = new desk::StatusLine();
        bundSt->setGrow(1.0f);
        br->addView(bundSt);
        bundUseBtn = desk::button("Use It", desk::Kind::Secondary, []() { useBundled(); });
        bundUseBtn->setMarginLeft(desk::gap::m);
        br->addView(bundUseBtn);
        bundledBox->addView(br);

        bundProb = new Problem();
        bundProb->setMarginTop(desk::gap::s);
        bundledBox->addView(bundProb);
        p->addView(bundledBox);

        col->addView(p);
    }

    void refreshCheckout()
    {
        refreshBtn->setEnabled(!running("doctor") && !settings().repo.empty());
        repoPf->field->setText(settings().repo);
        repoPf->browse->setKind(settings().repo.empty() ? desk::Kind::Primary
                                                       : desk::Kind::Secondary);

        if (settings().repo.empty())
        {
            repoNote->setText("Choose the folder of a PKP2NX checkout (a git clone).");
            repoNote->setTextColor(desk::color::text2());
        }
        else if (hello()["repo"].str().empty())
        {
            repoNote->setText("");
            repoNote->setTextColor(desk::color::text2());
        }
        else
        {
            std::string ver = hello()["version"].str();
            if (ver.empty())
                ver = "?";
            std::string line = "Runtime " + ver;
            const auto& src  = hello()["source"];
            if (!src.isNull())
            {
                std::string origin = src["origin"].str();
                std::string commit = src["commit"].str().substr(0, 12);
                if (origin == "app")
                {
                    if (src["commit"].str() == payload().commit)
                        line += ", this app's version (commit " + commit + ").";
                    else
                        line += ", from another version of the app (commit " + commit + ").";
                }
                else
                {
                    std::string owner = src["owner"].str();
                    std::string repo  = src["repo"].str();
                    std::string ref   = src["ref"].str();
                    line += ", downloaded from " + (owner.empty() ? "?" : owner) + "/" +
                            (repo.empty() ? "?" : repo) + " (" + (ref.empty() ? "?" : ref) +
                            ", commit " + commit + ").";
                }
            }
            else
            {
                std::string commit = hello()["commit"].str();
                if (!commit.empty())
                    line += ", commit " + commit + ".";
                else
                    line += ".";
            }
            repoNote->setText(line);
            repoNote->setTextColor(desk::color::text2());
        }

        const Task& bundT = task("bundled");
        bool showBund = !payload().commit.empty() &&
                        (bundT.running || (bundT.ran && !bundT.ok) || !usingBundled() ||
                         !bundledToolsReady());
        showIf(bundledBox, showBund);
        if (showBund)
        {
            if (bundT.running)
            {
                bundSt->setProgress(bundT.progress.share(),
                                    progressText(bundT.progress, "Setting up this app's version\u2026"));
            }
            else
            {
                bundSt->setText("This app's version: commit " + payload().commit.substr(0, 12) + ".",
                                desk::color::text2());
            }
            bundUseBtn->setEnabled(!bundT.running);
            if (!bundT.running)
                bundProb->set((bundT.ran && !bundT.ok) ? &bundT : nullptr);
        }

        const Task& doc = task("doctor");
        showIf(checkoutBox, devView() || showBund || settings().repo.empty() || (doc.ran && !doc.ok));
    }

    void refreshBuildBox()
    {
        bool can       = canBuildApp();
        bool building  = running("build-app");
        bool nspBusy   = anyRunning("nsp:");
        bool needBuild = (doctorCheck("runtime")["status"].str() != "ok" ||
                          doctorCheck("settings_app")["status"].str() != "ok");

        for (auto* b : buildItBtns)
            b->setEnabled(!building && !nspBusy);

        if (!buildAppBtn)
            return;

        buildAppBtn->setKind((can && needBuild) ? desk::Kind::Primary : desk::Kind::Secondary);
        buildAppBtn->setEnabled(can && !building && !nspBusy);
        showIf(buildAppBtn, !building);
        showIf(stopBuildBtn, building);

        const Task& t = task("build-app");
        if (building)
            buildSt->setProgress(t.progress.share(),
                                 t.progress.text.empty() ? "Starting\u2026" : t.progress.text);
        else if (nspBusy)
            buildSt->setText("Waits for the title build.", desk::color::text2());
        else if (!t.ran)
            buildSt->clear();
        else if (!t.ok && t.trouble.code == "stopped")
            buildSt->setText("Stopped.", desk::color::text2());
        else if (t.ok)
            buildSt->setText("Built.", desk::color::ok());
        else
            buildSt->clear();

        if (!building)
            buildProb->set((t.ran && !t.ok && t.trouble.code != "stopped") ? &t : nullptr);
    }

    void refreshChecks()
    {
        const Task& doc   = task("doctor");
        const Task& sp    = task("setup-python");
        const auto& list  = doc.result["checks"];

        // Update summary caption
        if (doc.running)
        {
            compSummary->setText("Checking\u2026");
            compSummary->setTextColor(desk::color::text3());
            compSummary->setVisibility(brls::Visibility::VISIBLE);
        }
        else if (!doc.ok)
        {
            compSummary->setText("");
            compSummary->setVisibility(brls::Visibility::GONE);
        }
        else
        {
            int missing = 0;
            for (size_t i = 0; i < list.size(); ++i)
            {
                if (list[i]["status"].str() == "missing")
                    ++missing;
            }
            if (missing == 0)
            {
                compSummary->setText("Everything needed is here");
                compSummary->setTextColor(desk::color::text3());
            }
            else if (missing == 1)
            {
                compSummary->setText("1 missing");
                compSummary->setTextColor(desk::color::warn());
            }
            else
            {
                compSummary->setText(std::to_string(missing) + " missing");
                compSummary->setTextColor(desk::color::warn());
            }
            compSummary->setVisibility(brls::Visibility::VISIBLE);
        }

        // Build cache key
        std::string key;
        if (doc.ran && !doc.ok)
            key += "!" + doc.trouble.code + doc.trouble.text;
        for (size_t i = 0; i < list.size(); ++i)
        {
            key += list[i]["id"].str() + "=" + list[i]["status"].str() +
                   list[i]["detail"].str() + ";";
        }
        if (sp.running)
            key += "sp+";
        else if (sp.ran && !sp.ok)
            key += "sp!";
        // The rows for building PKP2NX itself hang on what the engine can do, and where it runs.
        key += "|" + hello()["protocol"].str() + "|" + hello()["platform"].str();
        // Their rows have one more button once a folder is chosen.
        key += "|" + settings().output + "|" + settings().work;
        if (ownSource())
            key += "|source";
        if (devView())
            key += "|dev";
        if (buildingShaders()) // the work folder waits for that
            key += "|builds";

        if (key == checksKey)
        {
            refreshBuildBox();
            return;
        }
        checksKey = key;

        buildAppBtn  = nullptr;
        stopBuildBtn = nullptr;
        buildSt      = nullptr;
        buildProb    = nullptr;
        buildItBtns.clear();
        desk::clear(checksArea);

        if (doc.ran && !doc.ok)
        {
            if (doc.trouble.code == "no_repo")
            {
                auto* p = desk::panel();
                auto* b = desk::body("Choose a checkout first.");
                b->setTextColor(desk::color::text2());
                p->addView(b);
                checksArea->addView(p);
                return;
            }

            auto* p = desk::panel();
            p->addView(new desk::Text("The Check Could Not Run", desk::size::lead, desk::color::bad(),
                                  desk::Face::SemiBold));
            auto* pr = new Problem();
            pr->setMarginTop(desk::gap::s);
            pr->set(&doc);
            p->addView(pr);

            if (doc.trouble.code == "no_python")
            {
                auto* pf = new desk::PathField(
                    "The path of a Python 3.10 or newer",
                    [](desk::PathField::Take take) {
                        pick(Pick::File, "Python 3", "", take, {"Python", "python*"});
                    },
                    [](const std::string& f) {
                        if (f.empty())
                            return;
                        settings().python = f;
                        saveSettings();
                        refreshAll();
                    });
                pf->field->setText(settings().python);
                pf->browse->setKind(desk::Kind::Primary);
                pf->setMarginTop(desk::gap::m);
                p->addView(pf);
            }
            else if (doc.trouble.code == "untrusted")
            {
                auto* btn = desk::button("Confirm\u2026", desk::Kind::Primary,
                                         []() { askTrust(settings().repo, refreshAll); });
                btn->setMarginTop(desk::gap::m);
                btn->setAlignSelf(brls::AlignSelf::FLEX_START);
                p->addView(btn);
            }
            checksArea->addView(p);
            return;
        }

        if (list.size() == 0)
            return;

        std::unordered_map<std::string, const json::Value*> byId;
        for (size_t i = 0; i < list.size(); ++i)
        {
            std::string id = list[i]["id"].str();
            if (!id.empty() && id != "python")
                byId[id] = &list[i];
        }

        struct GroupDef
        {
            const char* title;
            const char* subtitle;
            std::vector<std::string> ids;
        };
        std::vector<GroupDef> defs = {
            {"Titles", "For the title that goes on the home screen.",
             {"keys", "runtime", "hacbrewpack", "switch_tools"}},
            {"Copies to the Console", "For Wi-Fi and USB.", {"settings_app", "console", "usb"}},
            {"Shader Packs", "For building a game's shaders ahead of time.",
             {"shader_tools", "dotnet", "shader_python", "memory"}},
            {"Movie Packs", "For movies the Switch cannot play as they are.", {"ffmpeg"}},
            {"Where Files Go", "Both need a drive with room.",
             {"output", "work"}},
            {"Build PKP2NX Itself",
             "Only for changing its source: a release has it built.",
             {"devkitpro", "make", "cmake", "ninja"}},
        };
        const std::vector<std::string> forBuilding = defs.back().ids;
        if (!ownSource())
            defs.pop_back();

        std::unordered_map<std::string, bool> claimed;
        for (const auto& g : defs)
            for (const auto& id : g.ids)
                claimed[id] = true;
        for (const auto& id : forBuilding)
            claimed[id] = true;

        GroupDef other{"Other", "", {}};
        for (size_t i = 0; i < list.size(); ++i)
        {
            std::string id = list[i]["id"].str();
            if (!id.empty() && id != "python" && !claimed[id])
                other.ids.push_back(id);
        }
        if (!other.ids.empty())
            defs.push_back(std::move(other));

        std::vector<GroupDef> shown;
        if (!devView())
        {
            GroupDef one{"", "", {}};
            for (const auto& g : defs)
                for (const auto& id : g.ids)
                    if (byId.count(id) && (forPlayers(id) || needsAttention(id, *byId[id])))
                        one.ids.push_back(id);
            defs = {std::move(one)};
        }
        for (const auto& g : defs)
        {
            bool any = false;
            for (const auto& id : g.ids)
                if (byId.count(id))
                    any = true;
            if (any)
                shown.push_back(g);
        }

        desk::Columns* cols = devView() ? new desk::Columns(1000.0f, 0.0f, 0.0f) : nullptr;
        size_t split = (shown.size() + 1) / 2;
        for (size_t gi = 0; gi < shown.size(); ++gi)
        {
            const auto& g  = shown[gi];
            brls::Box* col = !cols ? checksArea : (gi < split) ? cols->main : cols->side;

            auto* p = desk::panel();
            p->setMarginBottom(desk::gap::m);
            p->setPadding(desk::gap::l, desk::gap::xl, desk::gap::xs, desk::gap::xl);

            bool allOk = true;
            for (const auto& id : g.ids)
            {
                auto it = byId.find(id);
                if (it == byId.end())
                    continue;
                if (it->second->operator[]("status").str() != "ok" ||
                    needsAttention(id, *it->second))
                    allOk = false;
            }

            if (g.title[0] != '\0')
            {
                auto* hdr = desk::hbox();
                hdr->addView(desk::heading(g.title));
                hdr->addView(desk::spacer());
                if (allOk)
                    hdr->addView(new desk::Text("Ready", 13.0f, desk::color::ok()));
                p->addView(hdr);
            }

            if (g.subtitle[0] != '\0')
            {
                auto* sub = desk::caption(g.subtitle);
                sub->setMarginTop(2.0f);
                sub->setTextColor(desk::color::text2());
                p->addView(sub);
            }

            auto* rows = desk::vbox();
            rows->setMarginTop(desk::gap::s);
            bool firstRow = true;
            for (const auto& id : g.ids)
            {
                auto it = byId.find(id);
                if (it == byId.end())
                    continue;
                rows->addView(makeCheckRow(id, *it->second, firstRow));
                firstRow = false;
            }
            p->addView(rows);

            if (std::string(g.title) == "Build PKP2NX Itself" && protocolMinor() >= 3)
            {
                auto* box = desk::vbox();
                box->setMarginTop(desk::gap::s);
                box->setMarginBottom(desk::gap::l);

                auto* br = desk::hbox();
                br->setHeight(desk::CONTROL_HEIGHT);
                buildAppBtn =
                    desk::button("Build PKP2NX", desk::Kind::Secondary, []() { triggerBuildApp(); });
                br->addView(buildAppBtn);
                stopBuildBtn = desk::button("Stop", desk::Kind::Danger,
                                            []() { stopTask("build-app"); });
                br->addView(stopBuildBtn);
                box->addView(br);

                buildSt = new desk::StatusLine();
                buildSt->setMarginTop(desk::gap::s);
                box->addView(buildSt);

                buildProb = new Problem();
                buildProb->setMarginTop(desk::gap::s);
                box->addView(buildProb);

                p->addView(box);
            }

            col->addView(p);
        }

        if (cols)
            checksArea->addView(cols);
        refreshBuildBox();
    }

    brls::View* makeCheckRow(const std::string& id, const json::Value& chk, bool first)
    {
        const Task& sp   = task("setup-python");
        bool pyBusy      = (id == "shader_python" && sp.running);
        bool pyFailed    = (id == "shader_python" && !sp.running && sp.ran && !sp.ok);
        std::string stat = pyFailed ? "missing" : chk["status"].str();
        StatusLook look  = statusLook(stat);

        auto* r = desk::hbox();
        r->setAlignItems(brls::AlignItems::FLEX_START);
        r->setPadding(desk::gap::m, 0.0f, desk::gap::m, 0.0f);
        if (!first)
        {
            r->setLineColor(desk::color::line());
            r->setLineTop(1.0f);
        }

        auto* icon = new desk::Icon(pyBusy ? desk::glyph::BUSY : look.glyph, 18.0f,
                                    pyBusy ? desk::color::accent() : look.color);
        icon->setWidth(18.0f);
        icon->setHeight(18.0f);
        icon->setShrink(0.0f);
        icon->setMarginTop(1.0f);
        r->addView(icon);

        auto* col = desk::vbox();
        col->setGrow(1.0f);
        col->setShrink(1.0f);
        col->setMinWidth(0.0f);
        col->setMarginLeft(desk::gap::m);

        auto* top = desk::hbox();
        std::string title = chk["title"].str();
        top->addView(new desk::Text(title.empty() ? id : title, desk::size::body, desk::color::text(),
                                desk::Face::SemiBold));
        top->addView(desk::spacer());
        top->addView(new desk::Text(pyBusy ? "Setting up" : look.word, 13.0f,
                                pyBusy ? desk::color::accent() : look.color));
        col->addView(top);

        std::string detail = pyBusy ? "Making the extractor's Python and fetching its packages."
                                    : tidy(capital(chk["detail"].str()));
        if (!detail.empty())
        {
            auto* d = desk::body(detail);
            d->setFontSize(13.0f);
            d->setMarginTop(2.0f);
            col->addView(d);
        }

        if (stat != "ok")
        {
            std::string fix;
            if (id == "console")
                fix = "Enter it on the Connection page.";
            else if (pyFailed)
                fix = errorText(sp);
            else
                fix = tidy(sentence(chk["fix"].str()));
            if (!fix.empty())
            {
                auto* f = desk::body(fix);
                f->setFontSize(13.0f);
                f->setMarginTop(desk::gap::xs);
                f->setTextColor((stat == "missing" && !pyBusy) ? desk::color::text()
                                                               : desk::color::text2());
                col->addView(f);
            }
        }

        brls::View* action = nullptr;
        if (id == "output" || id == "work")
        {
            auto* ar    = desk::hbox();
            bool isOut  = (id == "output");
            auto* field = isOut ? &settings().output : &settings().work;
            const bool waits = !isOut && buildingShaders();
            const auto use   = [isOut](const std::string& path) {
                if (!isOut)
                    return setWorkFolder(path);
                settings().output = path;
                saveSettings();
                refreshAll();
            };
            const char* ptitle =
                isOut ? "Where Titles and Shader Packs Go" : "Where Shader Packs Are Built";
            auto* pickBtn = desk::button("Choose Folder\u2026", desk::Kind::Secondary,
                                         [field, ptitle, use]() {
                                             pick(Pick::Folder, ptitle, *field, [use](const std::string& p) {
                                                 if (!p.empty())
                                                     use(p);
                                             });
                                         });
            pickBtn->setEnabled(!waits);
            ar->addView(pickBtn);
            if (!field->empty())
            {
                auto* defBtn = desk::button("Use the Default", desk::Kind::Secondary, [use]() { use(""); });
                defBtn->setEnabled(!waits);
                defBtn->setMarginLeft(desk::gap::s);
                ar->addView(defBtn);
            }
            action = ar;
            if (waits)
            {
                auto* why = desk::body("You can change it when the shader pack is built.");
                why->setFontSize(13.0f);
                why->setMarginTop(desk::gap::xs);
                col->addView(why);
            }
        }
        else if ((id == "runtime" || id == "settings_app") && stat != "ok" && devView() && canBuildApp())
        {
            auto* b = desk::button("Build It", desk::Kind::Secondary, []() { triggerBuildApp(); });
            buildItBtns.push_back(b);
            action = b;
        }
        else if (id == "keys")
        {
            action = desk::button("Choose Keyset\u2026", desk::Kind::Secondary, []() {
                const auto use = [](const std::string& file) {
                    if (file.empty())
                        return;
                    settings().keys = file;
                    saveSettings();
                    refreshDoctor();
                };
                pick(Pick::File, "Your Console's Keyset (prod.keys)", settings().keys, use,
                     {"Keyset", "*.keys"});
            });
        }
        else if (id == "shader_python" && stat != "ok")
        {
            auto* b = desk::button("Set It Up", desk::Kind::Secondary, []() {
                startTask("setup-python", {"setup-python"}, [](const Task&) { refreshAll(); });
            });
            b->setEnabled(!pyBusy);
            action = b;
        }
        else if (id == "console" && stat != "ok")
        {
            action =
                desk::button("Set Up the Connection", desk::Kind::Secondary, []() { goTo(Screen::Console); });
        }

        if (action)
        {
            action->setAlignSelf(brls::AlignSelf::FLEX_START);
            action->setMarginTop(desk::gap::m);
            col->addView(action);
        }

        r->addView(col);
        return r;
    }
};

} // namespace

brls::View* gui::makeSetupTab() { return new SetupTab(); }
