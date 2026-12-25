// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The screen with its tabs, and the tabs that are not about one game: System, About, and the one
// that stands in when there are no games.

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

// Defined by their full names: what does not match the header does not compile.
using namespace o2n::ui;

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
    b->setBackgroundColor(color.card);
    b->setBorderColor(color.stroke);
    b->setBorderThickness(1.0f);
    b->setCornerRadius(6.0f);
    b->setPadding(3.0f, 9.0f, 3.0f, 9.0f);
    b->setShrink(0.0f);
    auto* lbl = text(keyText, 14.0f, color.secondary);
    lbl->setSingleLine(true);
    b->addView(lbl);
    return b;
}

// ---- System ----

// What the HOME menu shows for a game, against the icon the game has now.
std::string iconVerdict(uint64_t title)
{
    const O2nUiIcon icon = o2n_ui_icon_compare(title);
    if (icon.rc)
        return "can't check (ns " + hexCode(icon.rc) + ")";
    if (!icon.menu.bytes || !icon.installed.bytes)
        return "an icon is missing";
    return icon.same ? "up to date" : "OLD ICON";
}

void emptyIconCache()
{
    if (uint32_t rc = o2n_ui_icon_cache_clear())
        alert("Couldn't empty the cache", "ns answered " + hexCode(rc) + ".");
    else
        alert("Cache emptied", "Restart the console to see the new icons.");
}

void checkIcons()
{
    std::string list;
    for (const Game& game : games())
        if (game.info)
            list += game.displayName() + ": " + iconVerdict(game.info->title_id) + "\n";
    if (list.empty())
        list = "No installed games to check.\n";
    confirm(list + "\nEmpty the icon cache? Icons reload after a restart", "Empty cache",
            emptyIconCache);
}

class SystemPage : public Page
{
  public:
    SystemPage()
    {
        end->setMarginRight(16.0f);
#ifdef PKP_SWITCH_UPDATE
        add({section("Updates"), swupd::controls()});
#endif
        add({section("Last run"), card({outcome, log})});
        add({section("Running now"), card({runs, aboutIt, spaced(16.0f, row({end, refresh}))})});
        addClocks();
        add({section("HOME menu icons"),
             card({note("Old icons or a stale wireless cache? Clearing affects every title. "
                        "Restart afterwards. For an installed wireless ID mismatch, check the PC "
                        "build instead.",
                        17.0f),
                   spaced(14.0f, row({button("Check icons", ButtonKind::Plain, checkIcons,
                                             BUTTON)}))})});
        add({section("Logs"), card({note("Each game keeps its logs in its folder", 17.0f),
                                    spaced(14.0f, logButtons())})});
        showLastRun();
        showRunning();
    }

  private:
    static constexpr float BUTTON = 240.0f; // all but the longest label fit

    // How the last run of any game ended, and where its log is.
    brls::Label* const outcome = text("", 19.0f);
    brls::Label* const log     = spaced(4.0f, note(""));
    // What runs on the console, as it was last asked.
    brls::Label* const runs    = text("");
    brls::Label* const aboutIt = spaced(4.0f, note(""));
    brls::Button* const end =
        button("End game", ButtonKind::Danger, [this] { askToEnd(); }, BUTTON);
    brls::Button* const refresh = button("Refresh", ButtonKind::Plain,
                                         [this] {
                                             refreshApp();
                                             showRunning();
                                         },
                                         BUTTON);

    void showLastRun()
    {
        std::string summary, dir, game;
        const bool any = lastRun(summary, dir, game) && !summary.empty();
        if (any && !game.empty())
            summary = game + ": " + summary;
        outcome->setText(any ? summary : "No game has run yet.");
        log->setText("Log: " + dir + "/last.log");
        log->setVisibility(any ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
    }

    void showRunning()
    {
        const O2nUiApp& app    = runningApp();
        const Game* const game = runningGame();
        const auto say         = [this](const std::string& what, const std::string& more) {
            runs->setText(what);
            aboutIt->setText(more);
        };
        if (app.pid == 0)
            say("Nothing", "No game or app is open.");
        else if (app.self)
            say("This app", "It runs in place of a game (title ID " + hex16(app.tid) + ").");
        else if (game)
            say(game->displayName(), "Changes to its settings apply after a restart.");
        else
            say("Another game or app",
                "Title ID " + hex16(app.tid) + ". Not an Ounce2NX game.");

        // The focus must not stay on a button that goes.
        if (!game && brls::Application::getCurrentFocus() == end)
            brls::Application::giveFocus(refresh);
        end->setVisibility(game ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
    }

    void askToEnd()
    {
        const Game* const game = runningGame();
        if (!game)
            return;
        confirm("End " + game->displayName() + "?\n\nUnsaved progress is lost.", "End game",
                [this] {
                    const uint32_t refused = o2n_ui_end_app(&runningApp());
                    refreshApp(); // whatever the answer was
                    if (refused)
                        alert("Couldn't end the game",
                              "pm:shell answered " + hexCode(refused) + ".");
                    else
                        toast("Game ended");
                    showRunning();
                });
    }

    void addClocks()
    {
        add({section("Recommended clocks"),
             card({text("Handheld, as in our published numbers"),
                   spaced(4.0f, note("CPU: stock. GPU: governor on. Memory: overclocked, about "
                                     "1866 MHz on a Switch V1 and 2000 MHz on a Switch Lite "
                                     "(Horizon OC 2.6.2).",
                                     17.0f)),
                   spaced(8.0f, note("Not compared with other clock settings, so this is a "
                                     "starting point, not a proven best. Stock clocks work. "
                                     "PKP2NX does not set overclocks: use a clock tool. "
                                     "Overclocking is at your own risk. If the game crashes or "
                                     "the picture glitches, go back to stock.",
                                     17.0f))})});
    }

    brls::Box* logButtons()
    {
        brls::Box* const buttons = row();
#ifdef PKP_SWITCH_UPDATE
        if (swupd::logsConfigured())
            buttons->addView(button("Send logs to developer", ButtonKind::Primary,
                                    [] { swupd::sendLogs(); }));
#endif
        buttons->addView(button("Delete logs", ButtonKind::Danger, [this] {
            confirm("Delete the logs of every game?", "Delete", [this] { removeLogs(); });
        }, BUTTON));
        return buttons;
    }

    void removeLogs()
    {
        const int left = deleteLogs();
        showLastRun();
        if (left > 0)
            alert("Couldn't delete every log",
                  std::to_string(left) + (left == 1 ? " file" : " files") +
                      " could not be deleted.");
        else
            toast("Logs deleted");
    }
};

// ---- Tabs that never change ----

Page* aboutPage()
{
    auto* page = new Page();
    page->add({card({
        text("PKP2NX " O2N_UI_VERSION, 28.0f),
        spaced(4.0f, note("Runs Switch 2 games on a Switch 1. Start games from the HOME menu; "
                          "this app only changes settings",
                          18.0f)),
    })});
    page->add({section("Files"),
               card({note("Games: " + onCard("games") +
                              "\nSettings: settings.ini in each game folder\nLogs: logs in each "
                              "game folder",
                          17.0f)})});
    page->add({section("Community"),
               card({note("Join the NX2NX1 Discord for help, test results, and porting talk: "
                          "discord.pkp2nx.com",
                          17.0f)})});
    page->add({section("Open source"),
               card({note("PKP2NX (GPL-3.0-or-later), based on Ounce2NX (MIT)\n"
                          "borealis: Apache 2.0, with nanovg (zlib), yoga (MIT), fmt (MIT), "
                          "tinyxml2 (zlib), tweeny (MIT) and libpulsar (MIT)\n"
                          "Material icons: Apache 2.0\n"
                          "libnx: ISC\n"
                          "deko3d: zlib\n"
                          "The full licence texts are in this app's romfs, in the folder licenses.",
                          17.0f)})});
    return page;
}

Page* noGamesPage()
{
    auto* page = new Page();
    page->add({card({
        text("No games yet", 26.0f),
        spaced(4.0f, note("Upload a game with sdftp.py push-game, install its NSP, then reopen "
                          "this app. Games folder: " +
                              onCard("games"),
                          18.0f)),
    })});
    return page;
}

// ---- The screen around them ----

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
        setBackgroundColor(color.background);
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

        auto* brand = text("PKP2NX", 21.0f, color.text);
        brand->setMarginLeft(12.0f);
        brand->setSingleLine(true);
        top->addView(brand);

        auto* sep = new brls::Box();
        sep->setWidth(1.0f);
        sep->setHeight(24.0f);
        sep->setMarginLeft(22.0f);
        sep->setMarginRight(16.0f);
        sep->setBackgroundColor(color.stroke);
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
        discord->setBackgroundColor(color.card);
        discord->setBorderColor(color.accent);
        discord->setBorderThickness(1.0f);
        discord->setCornerRadius(14.0f);
        discord->setPadding(5.0f, 14.0f, 5.0f, 14.0f);
        discord->setShrink(0.0f);
        auto* discLbl = text("Join the Discord: discord.pkp2nx.com", 16.0f, color.accent);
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
        line1->setBackgroundColor(color.stroke);
        addView(line1);

        body = column();
        body->setGrow(1.0f);
        body->setShrink(1.0f);
        addView(body);

        auto* line2 = new brls::Box();
        line2->setHeight(1.0f);
        line2->setShrink(0.0f);
        line2->setBackgroundColor(color.stroke);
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
            auto* hl = text(hints[i].second, 15.0f, color.secondary);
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

        const std::vector<Game>& list = games();
        for (const Game& game : list)
        {
            const int here = static_cast<int>(tabs.size());
            tabs.push_back({game.displayName(), [game, here] { return makeGameTab(game, here); }});
        }
        for (const Game& game : list)
        {
            if (game.folder != "pokopia")
                continue;
            const std::string title =
                list.size() == 1 ? "Save editor" : game.displayName() + ": save editor";
            tabs.push_back({title, [dir = game.dir] { return makeSaveEditorTab(dir); }});
        }
        if (list.empty())
            tabs.push_back({"Games", noGamesPage});
        tabs.push_back({"System", [] { return new SystemPage(); }});
        tabs.push_back({"About", aboutPage});

        for (int i = 0; i < static_cast<int>(tabs.size()); ++i)
        {
            auto* p = column();
            p->setPadding(7.0f, 16.0f, 5.0f, 16.0f);
            p->setCornerRadius(8.0f);
            p->setShrink(0.0f);
            if (i > 0)
                p->setMarginLeft(6.0f);

            auto* lbl = text(tabs[i].title, 18.0f, color.secondary);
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
                pills[i].box->setBackgroundColor(color.raised);
                pills[i].text->setTextColor(color.text);
                pills[i].bar->setBackgroundColor(color.accent);
            }
            else
            {
                pills[i].box->setBackgroundColor(nvgRGBA(0, 0, 0, 0));
                pills[i].text->setTextColor(color.secondary);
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

brls::Activity* o2n::ui::mainActivity()
{
    g_shell = new Shell();
    g_shell->rebuild(0);
    return new brls::Activity(g_shell);
}

void o2n::ui::reloadTabs(int focus)
{
    loadGames();
    refreshApp();
    if (g_shell)
        g_shell->rebuild(focus);
}
