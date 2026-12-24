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
#include <unordered_map>
#include <vector>

namespace o2n::gui
{
namespace
{

void afterTools()
{
    refreshDoctor();
    refreshGames();
}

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

std::string checkStatusById(const std::string& id)
{
    const auto& checks = task("doctor").result["checks"];
    for (size_t i = 0; i < checks.size(); ++i)
    {
        if (checks[i]["id"].str() == id)
            return checks[i]["status"].str();
    }
    return {};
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

bool canBuildApp()
{
    if (protocolMinor() < 3)
        return false;
    if (hello()["platform"].str() == "windows")
        return false;
    return checkStatusById("devkitpro") == "ok" && checkStatusById("make") == "ok" &&
           checkStatusById("cmake") == "ok" && checkStatusById("ninja") == "ok";
}

void triggerBuildApp()
{
    if (running("build-app") || anyRunning("nsp:"))
        return;
    startTask("build-app", {"build-app"}, [](const Task&) { afterTools(); });
}

class SetupTab : public brls::Box
{
  public:
    SetupTab()
        : brls::Box(brls::Axis::COLUMN),
          alive(std::make_shared<bool>(true)),
          listener([this](const std::string& key) {
              if (key.empty() || key == "doctor" || key == "setup-python")
                  refreshChecks();
              if (key == "build-app" || key.rfind("nsp:", 0) == 0)
                  refreshBuildBox();
              if (key.empty() || key == "doctor" || key == "games" || key == "bundled")
                  refreshCheckout();
              if (key.empty() || key == "doctor" || isCardTask(key))
                  refreshLoadingScreen();
          })
    {
        desk::Page pg = desk::page();
        pg.root->setGrow(1.0f);
        addView(pg.root);
        auto head = desk::pageHead(pg.header, "Setup");
        head.actions->addView(new desk::Segmented({"Normal", "Dev"}, devView() ? 1 : 0, [this](int i) {
            settings().view = (i == 1) ? "dev" : "";
            saveSettings();
            refreshCheckout();
            refreshChecks();
        }));
        refreshBtn = desk::button("Refresh", desk::Kind::Secondary, []() { refreshDoctor(); });
        refreshBtn->setMarginLeft(desk::gap::m);
        head.actions->addView(refreshBtn);

        buildCheckoutSection(pg.column);

        auto* compHeadRow = desk::hbox();
        compHeadRow->setHeight(desk::LINE_HEIGHT + 2.0f);
        compHeadRow->setMarginBottom(desk::gap::m);
        compHeadRow->addView(desk::heading("This computer"));
        compSummary = desk::caption("");
        compSummary->setMarginLeft(desk::gap::m);
        compHeadRow->addView(compSummary);
        pg.column->addView(compHeadRow);

        checksArea = desk::vbox();
        pg.column->addView(checksArea);

        buildLoadingScreen(pg.column);

        refreshCheckout();
        refreshChecks();
        refreshLoadingScreen();
    }

    ~SetupTab() override
    {
        *alive = false;
    }

  private:
    std::shared_ptr<bool> alive;
    TaskListener listener;

    desk::Button* refreshBtn = nullptr;
    brls::Box* checkoutBox = nullptr;
    desk::PathField repoPf{};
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
        auto* h = desk::heading("Loading screen");
        h->setMarginTop(desk::gap::m);
        h->setMarginBottom(desk::gap::m);
        col->addView(h);

        auto* p = desk::panel();
        p->addView(desk::body("The picture Pokopia shows while it starts. The next start uses it. "
                              "With Ditto your Switch first saves the game's own loading screen "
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

    void refreshLoadingScreen()
    {
        const std::string reason = consoleReason();
        const bool ready         = reason.empty();
        for (auto* b : loadingBtns)
            desk::enable(b, !cardBusy() && ready);
        const Task& t = task("loading-screen");
        updateTaskNote(t, loadingSt, loadingProb,
                       "On the card: " + t.result["loading_screen"].str() + ".");
        if (!ready && !t.running)
            loadingSt->setText("Connect your Switch on the Console page first.",
                               desk::color::text2());
    }

    void buildCheckoutSection(brls::Box* column)
    {
        auto* col = checkoutBox = desk::vbox();
        checkoutBox->setMarginBottom(desk::gap::xxl);
        column->addView(checkoutBox);

        auto* h = desk::heading("Checkout");
        h->setMarginBottom(desk::gap::m);
        col->addView(h);

        auto* p    = desk::panel();
        auto guard = alive;
        repoPf     = desk::pathField(
            "The folder of a PKP2NX clone",
            [](std::function<void(const std::string&)> cb) {
                pickFolder("The PKP2NX folder", settings().repo, cb);
            },
            [this, guard](const std::string& path) {
                // The page may be gone by the time a folder is picked.
                if (path.empty())
                    return;
                std::string why;
                bool ok = useRepo(path, why);
                if (!*guard)
                    return;
                refreshCheckout();
                if (!ok)
                {
                    repoNote->setText(tidy(why));
                    repoNote->setTextColor(desk::color::bad());
                }
            });
        p->addView(repoPf.box);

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
        bundUseBtn = desk::button("Use it", desk::Kind::Secondary, []() { useBundled(); });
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
        desk::enable(refreshBtn, !running("doctor") && !settings().repo.empty());
        repoPf.field->setText(settings().repo);
        repoPf.browse->setKind(settings().repo.empty() ? desk::Kind::Primary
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
                    if (src["commit"].str() == payloadCommit())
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
        bool showBund = !payloadCommit().empty() &&
                        (bundT.running || (bundT.ran && !bundT.ok) || !usingBundled() ||
                         !bundledToolsReady());
        bundledBox->setVisibility(showBund ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
        if (showBund)
        {
            if (bundT.running)
            {
                std::string txt = (bundT.text.empty() && bundT.total <= 0.0)
                                      ? "Setting up this app's version\u2026"
                                      : progressText(bundT);
                bundSt->setProgress(progressFraction(bundT), txt);
            }
            else
            {
                bundSt->setText("This app's version: commit " + payloadCommit().substr(0, 12) + ".",
                                desk::color::text2());
            }
            desk::enable(bundUseBtn, !bundT.running);
            if (!bundT.running)
                bundProb->set((bundT.ran && !bundT.ok) ? &bundT : nullptr);
        }

        const Task& doc = task("doctor");
        checkoutBox->setVisibility(devView() || showBund || settings().repo.empty() ||
                                           (doc.ran && !doc.ok)
                                       ? brls::Visibility::VISIBLE
                                       : brls::Visibility::GONE);
    }

    void refreshBuildBox()
    {
        bool can       = canBuildApp();
        bool building  = running("build-app");
        bool nspBusy   = anyRunning("nsp:");
        bool needBuild = (checkStatusById("runtime") != "ok" ||
                          checkStatusById("settings_app") != "ok");

        for (auto* b : buildItBtns)
            desk::enable(b, !building && !nspBusy);

        if (!buildAppBtn)
            return;

        buildAppBtn->setKind((can && needBuild) ? desk::Kind::Primary : desk::Kind::Secondary);
        desk::enable(buildAppBtn, can && !building && !nspBusy);
        buildAppBtn->setVisibility(building ? brls::Visibility::GONE : brls::Visibility::VISIBLE);
        stopBuildBtn->setVisibility(building ? brls::Visibility::VISIBLE : brls::Visibility::GONE);

        const Task& t = task("build-app");
        if (building)
            buildSt->setProgress(progressFraction(t), t.text.empty() ? "Starting\u2026" : t.text);
        else if (nspBusy)
            buildSt->setText("Waits for the title build.", desk::color::text2());
        else if (!t.ran)
            buildSt->clear();
        else if (!t.ok && t.code == "stopped")
            buildSt->setText("Stopped.", desk::color::text2());
        else if (t.ok)
            buildSt->setText("Built.", desk::color::ok());
        else
            buildSt->clear();

        if (!building)
            buildProb->set((t.ran && !t.ok && t.code != "stopped") ? &t : nullptr);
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
            key += "!" + doc.code + doc.error;
        for (size_t i = 0; i < list.size(); ++i)
        {
            key += list[i]["id"].str() + "=" + list[i]["status"].str() +
                   list[i]["detail"].str() + ";";
        }
        if (sp.running)
            key += "sp+";
        else if (sp.ran && !sp.ok)
            key += "sp!";
        key += "|p" + std::to_string(protocolMinor());
        if (devView())
            key += "|dev";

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
            if (doc.code == "no_repo")
            {
                auto* p = desk::panel();
                auto* b = desk::body("Choose a checkout first.");
                b->setTextColor(desk::color::text2());
                p->addView(b);
                checksArea->addView(p);
                return;
            }

            auto* p = desk::panel();
            p->addView(desk::text("The check could not run", desk::size::lead, desk::color::bad(),
                                  desk::Face::SemiBold));
            auto* pr = new Problem();
            pr->setMarginTop(desk::gap::s);
            pr->set(&doc);
            p->addView(pr);

            if (doc.code == "no_python")
            {
                auto pf = desk::pathField(
                    "Python 3.10 or newer",
                    [](std::function<void(const std::string&)> cb) {
                        pickFile("Python 3", "", {"Python", "python*"}, cb);
                    },
                    [](const std::string& f) {
                        if (f.empty())
                            return;
                        settings().python = f;
                        saveSettings();
                        afterTools();
                    });
                pf.field->setText(settings().python);
                pf.browse->setKind(desk::Kind::Primary);
                pf.box->setMarginTop(desk::gap::m);
                p->addView(pf.box);
            }
            else if (doc.code == "untrusted")
            {
                auto* btn = desk::button("Confirm\u2026", desk::Kind::Primary,
                                         []() { askTrust(settings().repo, []() { afterTools(); }); });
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
            {"Build a game's title", "What makes the NSP you install on the console.",
             {"keys", "runtime", "hacbrewpack", "switch_tools"}},
            {"Copy to the console", "", {"console", "settings_app", "usb"}},
            {"Build shader packs", "The game's shaders, translated for the Switch 1 GPU.",
             {"shader_tools", "dotnet", "shader_python", "memory"}},
            {"Re-encode movies", "", {"ffmpeg"}},
            {"Where files go", "Titles and shader packs, and the room to build packs in.",
             {"output", "work"}},
            {"Build PKP2NX itself",
             "The runtime and the settings app from source, instead of the prebuilt tools.",
             {"devkitpro", "make", "cmake", "ninja"}},
        };

        std::unordered_map<std::string, bool> claimed;
        for (const auto& g : defs)
            for (const auto& id : g.ids)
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
                    hdr->addView(desk::text("Ready", 13.0f, desk::color::ok()));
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

            if (std::string(g.title) == "Build PKP2NX itself" && protocolMinor() >= 3)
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
        top->addView(desk::text(title.empty() ? id : title, desk::size::body, desk::color::text(),
                                desk::Face::SemiBold));
        top->addView(desk::spacer());
        top->addView(desk::text(pyBusy ? "Setting up" : look.word, 13.0f,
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
                fix = "Enter it under Console.";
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
            const char* ptitle =
                isOut ? "Where titles and shader packs go" : "Where shader packs are built";
            auto* pickBtn = desk::button("Choose folder\u2026", desk::Kind::Secondary,
                                         [field, ptitle]() {
                                             pickFolder(ptitle, *field, [field](const std::string& p) {
                                                 if (!p.empty())
                                                 {
                                                     *field = p;
                                                     saveSettings();
                                                     afterTools();
                                                 }
                                             });
                                         });
            ar->addView(pickBtn);
            if (!field->empty())
            {
                auto* defBtn = desk::button("Use the default", desk::Kind::Secondary, [field]() {
                    field->clear();
                    saveSettings();
                    afterTools();
                });
                defBtn->setMarginLeft(desk::gap::s);
                ar->addView(defBtn);
            }
            action = ar;
        }
        else if ((id == "runtime" || id == "settings_app") && stat != "ok" && devView() && canBuildApp())
        {
            auto* b = desk::button("Build it", desk::Kind::Secondary, []() { triggerBuildApp(); });
            buildItBtns.push_back(b);
            action = b;
        }
        else if (id == "keys")
        {
            action = desk::button("Choose keyset\u2026", desk::Kind::Secondary, []() {
                pickFile("Your console's keyset (prod.keys)", settings().keys,
                         {"Keyset", "*.keys"}, [](const std::string& p) {
                             if (!p.empty())
                             {
                                 settings().keys = p;
                                 saveSettings();
                                 refreshDoctor();
                             }
                         });
            });
        }
        else if (id == "shader_python" && stat != "ok")
        {
            auto* b = desk::button("Set it up", desk::Kind::Secondary, []() {
                startTask("setup-python", {"setup-python"}, [](const Task&) { afterTools(); });
            });
            desk::enable(b, !pyBusy);
            action = b;
        }
        else if (id == "console" && stat != "ok")
        {
            action =
                desk::button("Open Console", desk::Kind::Secondary, []() { goTo(Screen::Console); });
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

brls::View* makeSetupTab()
{
    return new SetupTab();
}

} // namespace o2n::gui
