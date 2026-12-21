// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "games.hpp"
#include "kit.hpp"
#include "screens.hpp"

#ifdef PKP_SWITCH_UPDATE
#include "update_ui.hpp"
#endif

#include <algorithm>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace o2n::ui
{
namespace
{

std::string hexCode(uint32_t rc)
{
    char buf[24];
    std::snprintf(buf, sizeof(buf), "0x%x", rc);
    return buf;
}

brls::Box* makeKeyBadge(const std::string& keyText)
{
    auto* b = row();
    b->setBackgroundColor(color::card());
    b->setBorderColor(color::stroke());
    b->setBorderThickness(1.0f);
    b->setCornerRadius(6.0f);
    b->setPadding(3.0f, 9.0f, 3.0f, 9.0f);
    b->setShrink(0.0f);
    auto* lbl = text(keyText, 14.0f, color::secondary());
    lbl->setSingleLine(true);
    b->addView(lbl);
    return b;
}

class ConsoleTab : public Page
{
  public:
    ConsoleTab()
    {
#ifdef PKP_SWITCH_UPDATE
        content->addView(section("Updates"));
        content->addView(swupd::controls());
#endif
        buildLastRun();
        buildRunningNow();
        buildClocks();
        buildIcons();
        buildLogs();
    }

  private:
    brls::Label* lastLine = nullptr;
    brls::Label* lastNote = nullptr;

    brls::Label* runTitle   = nullptr;
    brls::Label* runNote    = nullptr;
    brls::Button* endBtn    = nullptr;
    brls::Button* refreshBt = nullptr;

    void buildLastRun()
    {
        content->addView(section("Last run"));
        auto* c  = card();
        lastLine = text("", 19.0f);
        lastNote = note("", 16.0f);
        lastNote->setMarginTop(4.0f);
        c->addView(lastLine);
        c->addView(lastNote);
        content->addView(c);
        fillLastRun();
    }

    void fillLastRun()
    {
        std::string summary, dir, game;
        if (!lastRun(summary, dir, game) || summary.empty())
        {
            lastLine->setText("No game has run yet.");
            lastNote->setVisibility(brls::Visibility::GONE);
            return;
        }
        lastLine->setText(game.empty() ? summary : game + ": " + summary);
        lastNote->setText("Log: " + dir + "/last.log");
        lastNote->setVisibility(brls::Visibility::VISIBLE);
    }

    void buildRunningNow()
    {
        content->addView(section("Running now"));
        auto* c  = card();
        runTitle = text("", 20.0f);
        runNote  = note("", 16.0f);
        runNote->setMarginTop(4.0f);
        c->addView(runTitle);
        c->addView(runNote);

        auto* r = row();
        r->setMarginTop(16.0f);
        endBtn = button("End game", ButtonKind::Danger, [this]() { onEndGame(); });
        endBtn->setWidth(240.0f);
        endBtn->setMarginRight(16.0f);
        r->addView(endBtn);

        refreshBt = button("Refresh", ButtonKind::Plain, [this]() {
            refreshApp();
            fillRunningNow();
        });
        refreshBt->setWidth(240.0f);
        r->addView(refreshBt);

        c->addView(r);
        content->addView(c);
        fillRunningNow();
    }

    void fillRunningNow()
    {
        const O2nUiApp& app = runningApp();
        int rg              = runningGame();

        if (app.pid == 0)
        {
            runTitle->setText("Nothing");
            runNote->setText("No game or app is open.");
        }
        else if (app.self)
        {
            runTitle->setText("This app");
            runNote->setText("It runs in place of a game (title ID " + hex16(app.tid) + ").");
        }
        else if (rg >= 0)
        {
            runTitle->setText(games()[rg].displayName());
            runNote->setText("Changes to its settings apply after a restart.");
        }
        else
        {
            runTitle->setText("Another game or app");
            runNote->setText("Title ID " + hex16(app.tid) + ". Not an Ounce2NX game.");
        }

        if (rg >= 0)
        {
            endBtn->setVisibility(brls::Visibility::VISIBLE);
        }
        else
        {
            if (brls::Application::getCurrentFocus() == endBtn)
                brls::Application::giveFocus(refreshBt);
            endBtn->setVisibility(brls::Visibility::GONE);
        }
    }

    void onEndGame()
    {
        int rg = runningGame();
        if (rg < 0)
            return;
        std::string name = games()[rg].displayName();
        confirm("End " + name + "?\n\nUnsaved progress is lost.", "End game",
                [this]() {
                    uint32_t rc = o2n_ui_end_app(runningApp().pid);
                    refreshApp();
                    if (rc != 0)
                        alert("Couldn't end the game", "pm:shell answered " + hexCode(rc) + ".");
                    else
                        toast("Game ended");
                    fillRunningNow();
                },
                true);
    }

    void buildClocks()
    {
        content->addView(section("Recommended clocks"));
        auto* c = card();
        c->addView(text("Handheld, as in our published numbers", 20.0f));
        auto* n1 = note("CPU: stock. GPU: governor on. Memory: overclocked, about 1866 MHz on a "
                        "Switch V1 and 2000 MHz on a Switch Lite (Horizon OC 2.6.2).",
                        17.0f);
        n1->setMarginTop(4.0f);
        c->addView(n1);
        auto* n2 = note("Not compared with other clock settings, so this is a starting point, "
                        "not a proven best. Stock clocks work. PKP2NX does not set overclocks: "
                        "use a clock tool. Overclocking is at your own risk. If the game crashes "
                        "or the picture glitches, go back to stock.",
                        17.0f);
        n2->setMarginTop(8.0f);
        c->addView(n2);
        content->addView(c);
    }

    void buildIcons()
    {
        content->addView(section("HOME menu icons"));
        auto* c = card();
        c->addView(note("Old icons or a stale wireless cache? Clearing affects every title. "
                        "Restart afterwards. For an installed wireless ID mismatch, check the PC "
                        "build instead.",
                        17.0f));
        auto* r = row();
        r->setMarginTop(14.0f);
        auto* btn = button("Check icons", ButtonKind::Plain, []() { onCheckIcons(); });
        btn->setWidth(240.0f);
        r->addView(btn);
        c->addView(r);
        content->addView(c);
    }

    static void onCheckIcons()
    {
        std::string report;
        for (const Game& g : games())
        {
            if (!g.hasInfo || !g.info)
                continue;
            O2nUiIcon icon{};
            uint32_t rc = o2n_ui_icon_compare(g.info->title_id, &icon);
            report += g.displayName() + ": ";
            if (rc != 0)
                report += "can't check (ns " + hexCode(rc) + ")";
            else if (icon.cache_bytes == 0 || icon.storage_bytes == 0)
                report += "an icon is missing";
            else if (icon.same)
                report += "up to date";
            else
                report += "OLD ICON";
            report += "\n";
        }
        if (report.empty())
            report = "No installed games to check.\n";

        confirm(report + "\nEmpty the icon cache? Icons reload after a restart", "Empty cache",
                []() {
                    uint32_t rc = o2n_ui_icon_cache_clear();
                    if (rc != 0)
                        alert("Couldn't empty the cache", "ns answered " + hexCode(rc) + ".");
                    else
                        alert("Cache emptied", "Restart the console to see the new icons.");
                },
                false);
    }

    void buildLogs()
    {
        content->addView(section("Logs"));
        auto* c = card();
        c->addView(note("Each game keeps its logs in its folder", 17.0f));
        auto* r = row();
        r->setMarginTop(14.0f);
#ifdef PKP_SWITCH_UPDATE
        if (swupd::logsConfigured())
        {
            auto* sendBtn =
                button("Send logs to developer", ButtonKind::Primary, []() { swupd::sendLogs(); });
            r->addView(sendBtn);
        }
#endif
        auto* delBtn = button("Delete logs", ButtonKind::Danger, [this]() {
            confirm("Delete the logs of every game?", "Delete",
                    [this]() {
                        int n = deleteLogs();
                        fillLastRun();
                        if (n > 0)
                        {
                            alert("Couldn't delete every log",
                                  std::to_string(n) +
                                      (n == 1 ? " file could not be deleted."
                                              : " files could not be deleted."));
                        }
                        else
                        {
                            toast("Logs deleted");
                        }
                    },
                    true);
        });
        delBtn->setWidth(240.0f);
        r->addView(delBtn);
        c->addView(r);
        content->addView(c);
    }
};

class AboutTab : public Page
{
  public:
    AboutTab()
    {
        auto* hero = card();
        hero->addView(text("PKP2NX " O2N_UI_VERSION, 28.0f));
        auto* sub = note("Runs Switch 2 games on a Switch 1. Start games from the HOME menu; this "
                         "app only changes settings",
                         18.0f);
        sub->setMarginTop(4.0f);
        hero->addView(sub);
        content->addView(hero);

        content->addView(section("Files"));
        auto* files = card();
        files->addView(note("Games: " + root() +
                                "/games\nSettings: settings.ini in each game folder\nLogs: logs "
                                "in each game folder",
                            17.0f));
        content->addView(files);

        content->addView(section("Community"));
        auto* comm = card();
        comm->addView(note("Join the NX2NX1 Discord for help, test results, and porting talk: "
                           "discord.pkp2nx.com",
                           17.0f));
        content->addView(comm);

        content->addView(section("Open source"));
        auto* oss = card();
        oss->addView(note("PKP2NX (GPL-3.0-or-later), based on Ounce2NX (MIT)\n"
                          "borealis: Apache 2.0, with nanovg (zlib), yoga (MIT), fmt (MIT), "
                          "tinyxml2 (zlib), tweeny (MIT) and libpulsar (MIT)\n"
                          "Material icons: Apache 2.0\n"
                          "libnx: ISC\n"
                          "deko3d: zlib\n"
                          "The full licence texts are in this app's romfs, in the folder licenses.",
                          17.0f));
        content->addView(oss);
    }
};

class NoGamesTab : public Page
{
  public:
    NoGamesTab()
    {
        auto* c = card();
        c->addView(text("No games yet", 26.0f));
        auto* n = note("Upload a game with sdftp.py push-game, install its NSP, then reopen this "
                       "app. Games folder: " +
                           root() + "/games",
                       18.0f);
        n->setMarginTop(4.0f);
        c->addView(n);
        content->addView(c);
    }
};

struct TabEntry
{
    std::string title;
    std::function<brls::View*()> make;
};

struct PillRefs
{
    brls::Box* box    = nullptr;
    brls::Label* text = nullptr;
    brls::Box* bar    = nullptr;
};

class Shell : public brls::Box
{
  public:
    Shell() : brls::Box(brls::Axis::COLUMN)
    {
        setBackgroundColor(color::background());
        setAlignItems(brls::AlignItems::STRETCH);

        auto* top = row();
        top->setHeight(68.0f);
        top->setShrink(0.0f);
        top->setBackgroundColor(nvgRGB(13, 17, 22));
        top->setPadding(0.0f, 32.0f, 0.0f, 32.0f);

        auto* icon = new brls::Image();
        icon->setImageFromRes("img/o2n_icon.png");
        icon->setWidth(30.0f);
        icon->setHeight(30.0f);
        icon->setCornerRadius(7.0f);
        top->addView(icon);

        auto* brand = text("PKP2NX", 21.0f, color::text());
        brand->setMarginLeft(12.0f);
        brand->setSingleLine(true);
        top->addView(brand);

        auto* sep = new brls::Box();
        sep->setWidth(1.0f);
        sep->setHeight(24.0f);
        sep->setMarginLeft(22.0f);
        sep->setMarginRight(16.0f);
        sep->setBackgroundColor(color::stroke());
        top->addView(sep);

        top->addView(makeKeyBadge("L"));

        tabsRow = row();
        tabsRow->setMarginLeft(10.0f);
        tabsRow->setMarginRight(10.0f);
        tabsRow->setShrink(1.0f);
        top->addView(tabsRow);

        top->addView(makeKeyBadge("R"));

        auto* spacer = new brls::Box();
        spacer->setGrow(1.0f);
        top->addView(spacer);

        auto* discord = row();
        discord->setBackgroundColor(color::card());
        discord->setBorderColor(color::accent());
        discord->setBorderThickness(1.0f);
        discord->setCornerRadius(14.0f);
        discord->setPadding(5.0f, 14.0f, 5.0f, 14.0f);
        discord->setShrink(0.0f);
        auto* discLbl = text("Join the Discord: discord.pkp2nx.com", 16.0f, color::accent());
        discLbl->setSingleLine(true);
        discord->addView(discLbl);
        top->addView(discord);

        anchor = new brls::Box();
        anchor->setWidth(1.0f);
        anchor->setHeight(1.0f);
        anchor->setShrink(0.0f);
        anchor->setFocusable(true);
        anchor->setHideHighlight(true);
        top->addView(anchor);

        addView(top);

        auto* line1 = new brls::Box();
        line1->setHeight(1.0f);
        line1->setShrink(0.0f);
        line1->setBackgroundColor(color::stroke());
        addView(line1);

        body = column();
        body->setGrow(1.0f);
        body->setShrink(1.0f);
        addView(body);

        auto* line2 = new brls::Box();
        line2->setHeight(1.0f);
        line2->setShrink(0.0f);
        line2->setBackgroundColor(color::stroke());
        addView(line2);

        auto* footer = row();
        footer->setHeight(42.0f);
        footer->setShrink(0.0f);
        footer->setBackgroundColor(nvgRGB(13, 17, 22));
        footer->setPadding(0.0f, 36.0f, 0.0f, 36.0f);

        const std::pair<const char*, const char*> hints[] = {
            {"L / R", "Switch tab"},
            {"A", "Select"},
            {"B", "Back"},
            {"+", "Exit"},
        };
        for (size_t i = 0; i < 4; ++i)
        {
            auto* badge = makeKeyBadge(hints[i].first);
            if (i > 0)
                badge->setMarginLeft(24.0f);
            footer->addView(badge);
            auto* hl = text(hints[i].second, 15.0f, color::secondary());
            hl->setMarginLeft(8.0f);
            hl->setSingleLine(true);
            footer->addView(hl);
        }
        addView(footer);

        registerAction(
            "", brls::BUTTON_LB,
            [this](brls::View*) {
                stepTab(-1);
                return true;
            },
            true);
        registerAction(
            "", brls::BUTTON_RB,
            [this](brls::View*) {
                stepTab(1);
                return true;
            },
            true);
    }

    void rebuild(int focus)
    {
        tabs.clear();
        pills.clear();
        tabsRow->clearViews();

        const auto& list = games();
        if (list.empty())
        {
            tabs.push_back({"Games", []() { return makeNoGamesTab(); }});
        }
        else
        {
            for (int k = 0; k < static_cast<int>(list.size()); ++k)
                tabs.push_back({list[k].displayName(), [k]() { return makeGameTab(k); }});

            for (size_t k = 0; k < list.size(); ++k)
            {
                if (list[k].folder == "pokopia")
                {
                    std::string dir   = list[k].dir();
                    std::string title = (list.size() == 1)
                                            ? "Save editor"
                                            : list[k].displayName() + ": save editor";
                    tabs.push_back({title, [dir]() { return makeSaveEditorTab(dir); }});
                }
            }
        }
        tabs.push_back({"System", []() { return makeConsoleTab(); }});
        tabs.push_back({"About", []() { return makeAboutTab(); }});

        for (int i = 0; i < static_cast<int>(tabs.size()); ++i)
        {
            auto* p = column();
            p->setPadding(7.0f, 16.0f, 5.0f, 16.0f);
            p->setCornerRadius(8.0f);
            p->setShrink(0.0f);
            if (i > 0)
                p->setMarginLeft(6.0f);

            auto* lbl = text(tabs[i].title, 18.0f, color::secondary());
            lbl->setSingleLine(true);
            p->addView(lbl);

            auto* bar = new brls::Box();
            bar->setHeight(2.0f);
            bar->setMarginTop(4.0f);
            bar->setCornerRadius(1.0f);
            p->addView(bar);

            p->setFocusable(false);
            p->registerClickAction([this, i](brls::View*) {
                openTab(i);
                return true;
            });
            p->addGestureRecognizer(new brls::TapGestureRecognizer([this, i](brls::TapGestureStatus st, brls::Sound*) {
                if (st.state == brls::GestureState::END)
                    openTab(i);
            }));

            tabsRow->addView(p);
            pills.push_back({p, lbl, bar});
        }

        currentTab = -1;
        int clamped = std::clamp(focus, 0, static_cast<int>(tabs.size()) - 1);
        openTab(clamped);
    }

  private:
    brls::Box* tabsRow = nullptr;
    brls::Box* body    = nullptr;
    brls::Box* anchor  = nullptr;
    std::vector<TabEntry> tabs;
    std::vector<PillRefs> pills;
    int currentTab = -1;

    void stepTab(int delta)
    {
        if (tabs.empty())
            return;
        int n    = static_cast<int>(tabs.size());
        int next = ((currentTab < 0 ? 0 : currentTab) + delta + n) % n;
        openTab(next);
    }

    void stylePills()
    {
        for (int i = 0; i < static_cast<int>(pills.size()); ++i)
        {
            bool sel = (i == currentTab);
            if (sel)
            {
                pills[i].box->setBackgroundColor(color::raised());
                pills[i].text->setTextColor(color::text());
                pills[i].bar->setBackgroundColor(color::accent());
            }
            else
            {
                pills[i].box->setBackgroundColor(nvgRGBA(0, 0, 0, 0));
                pills[i].text->setTextColor(color::secondary());
                pills[i].bar->setBackgroundColor(nvgRGBA(0, 0, 0, 0));
            }
        }
    }

    void openTab(int index)
    {
        if (index < 0 || index >= static_cast<int>(tabs.size()) || index == currentTab)
            return;
        currentTab = index;
        stylePills();

        anchor->setFocusable(true);
        brls::Application::giveFocus(anchor);
        body->clearViews();

        brls::View* page = tabs[index].make();
        page->setGrow(1.0f);
        body->addView(page);

        if (brls::View* def = page->getDefaultFocus())
        {
            brls::Application::giveFocus(def);
            anchor->setFocusable(false);
        }
    }
};

Shell* g_shell = nullptr;

} // namespace

brls::View* makeConsoleTab()
{
    return new ConsoleTab();
}

brls::View* makeAboutTab()
{
    return new AboutTab();
}

brls::View* makeNoGamesTab()
{
    return new NoGamesTab();
}

brls::Activity* mainActivity()
{
    g_shell = new Shell();
    g_shell->rebuild(0);
    return new brls::Activity(g_shell);
}

void reloadTabs(int focus)
{
    loadGames();
    refreshApp();
    if (g_shell)
        g_shell->rebuild(focus);
}

} // namespace o2n::ui
