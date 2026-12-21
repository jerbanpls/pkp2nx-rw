// The System tab: the last run, what is running (and ending it), and the
// HOME menu's icon cache. Also the About tab and the tab shown without games.
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include "games.hpp"
#ifdef PKP_SWITCH_UPDATE
#include "update_ui.hpp"
#endif
#include "kit.hpp"
#include "screens.hpp"

namespace o2n::ui
{
namespace
{
std::string code(uint32_t rc)
{
    char t[16];
    std::snprintf(t, sizeof(t), "0x%x", rc);
    return t;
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
        content->addView(section("Last run"));
        content->addView(lastRun());
        content->addView(section("Running now"));
        appCard = card();
        content->addView(appCard);
        buildApp();
        fillApp();
        content->addView(section("Recommended clocks"));
        content->addView(clocks());
        content->addView(section("HOME menu icons"));
        content->addView(icons());
        content->addView(section("Logs"));
        content->addView(logs());
    }

  private:
    brls::Box* appCard;

    // PKP2NX only raises a handheld Switch to the retail maximum; anything
    // above that comes from a clock tool. What is written here is what the
    // published performance data (docs/performance.md) was measured with.
    brls::Box* clocks()
    {
        auto c = card();
        c->addView(text("Handheld, as in our published numbers", 20));
        auto n = note("CPU: stock. GPU: governor on. Memory: overclocked, about 1866 MHz on a "
                      "Switch V1 and 2000 MHz on a Switch Lite (Horizon OC 2.6.2).",
                      17);
        n->setMarginTop(4);
        c->addView(n);
        auto m = note("Not compared with other clock settings, so this is a starting point, not "
                      "a proven best. Stock clocks work. PKP2NX does not set overclocks: use a "
                      "clock tool. Overclocking is at your own risk. If the game crashes or the "
                      "picture glitches, go back to stock.",
                      17);
        m->setMarginTop(8);
        c->addView(m);
        return c;
    }

    brls::Label* lastLine;
    brls::Label* lastLog;

    brls::View* lastRun()
    {
        auto c = card();
        lastLine = text("", 19);
        c->addView(lastLine);
        lastLog = note("", 16);
        lastLog->setMarginTop(4);
        c->addView(lastLog);
        showLastRun();
        return c;
    }

    // Read again after Delete logs.
    void showLastRun()
    {
        std::string s, dir, game;
        if (!o2n::ui::lastRun(s, dir, game) || s.empty()) {
            lastLine->setText("No game has run yet.");
            lastLog->setVisibility(brls::Visibility::GONE);
            return;
        }
        lastLine->setText(game.empty() ? s : game + ": " + s);
        lastLog->setText("Log: " + dir + "/last.log");
        lastLog->setVisibility(brls::Visibility::VISIBLE);
    }

    brls::View* logs()
    {
        auto c = card();
        c->addView(note("Each game keeps its logs in its folder", 17));
        auto buttons = row();
        buttons->setMarginTop(14);
#ifdef PKP_SWITCH_UPDATE
        if (swupd::logsConfigured())
            buttons->addView(button("Send logs to developer", ButtonKind::Primary, swupd::sendLogs));
#endif
        auto b = button("Delete logs", ButtonKind::Danger, [this] {
            confirm("Delete the logs of every game?", "Delete", [this] {
                int left = deleteLogs();
                showLastRun();
                if (left) {
                    alert("Couldn't delete every log",
                          std::to_string(left) + (left == 1 ? " file" : " files") +
                              " could not be deleted.");
                } else {
                    toast("Logs deleted");
                }
            }, true);
        });
        b->setWidth(240);
        buttons->addView(b);
        c->addView(buttons);
        return c;
    }

    // The card's views are made once and updated in place: a dialog gives
    // focus back to the button that opened it, so none may be deleted.
    brls::Label* appLine = nullptr;
    brls::Label* appSub = nullptr;
    brls::Button* appEnd = nullptr;
    brls::Button* appRefresh = nullptr;

    void buildApp()
    {
        appLine = text("", 20);
        appCard->addView(appLine);
        appSub = note("", 16);
        appSub->setMarginTop(4);
        appCard->addView(appSub);
        auto buttons = row();
        buttons->setMarginTop(16);
        appEnd = button("End game", ButtonKind::Danger, [this] { endGame(); });
        appEnd->setWidth(240);
        appEnd->setMarginRight(16);
        buttons->addView(appEnd);
        appRefresh = button("Refresh", ButtonKind::Plain, [this] {
            refreshApp();
            fillApp();
        });
        appRefresh->setWidth(240);
        buttons->addView(appRefresh);
        appCard->addView(buttons);
    }

    void fillApp()
    {
        const O2nUiApp& a = runningApp();
        int g = runningGame();
        if (!a.pid) {
            appLine->setText("Nothing");
            appSub->setText("No game or app is open.");
        } else if (a.self) {
            appLine->setText("This app");
            appSub->setText("It runs in place of a game (title ID " + hex16(a.tid) + ").");
        } else if (g >= 0) {
            appLine->setText(games()[g].displayName());
            appSub->setText("Changes to its settings apply after a restart.");
        } else {
            appLine->setText("Another game or app");
            appSub->setText("Title ID " + hex16(a.tid) + ". Not an Ounce2NX game.");
        }
        bool canEnd = g >= 0;
        if (!canEnd && brls::Application::getCurrentFocus() == appEnd) {
            brls::Application::giveFocus(appRefresh);
        }
        appEnd->setVisibility(canEnd ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
    }

    void endGame()
    {
        int g = runningGame();
        if (g < 0) {
            return;
        }
        confirm("End " + games()[g].displayName() + "?\n\nUnsaved progress is lost.", "End game",
                [this] {
                    uint32_t rc = o2n_ui_end_app(runningApp().pid);
                    refreshApp();
                    if (rc) {
                        alert("Couldn't end the game", "pm:shell answered " + code(rc) + ".");
                    } else {
                        toast("Game ended");
                    }
                    fillApp();
                },
                true);
    }

    brls::View* icons()
    {
        auto c = card();
        c->addView(note("Old icons or a stale wireless cache? Clearing affects every title. Restart afterwards. "
                        "For an installed wireless ID mismatch, check the PC build instead.",
                        17));
        auto buttons = row();
        buttons->setMarginTop(14);
        auto b = button("Check icons", ButtonKind::Plain, [] { checkIcons(); });
        b->setWidth(240);
        buttons->addView(b);
        c->addView(buttons);
        return c;
    }

    static void checkIcons()
    {
        std::string report;
        for (Game& g : games()) {
            if (!g.hasInfo) {
                continue;
            }
            O2nUiIcon ic;
            uint32_t rc = o2n_ui_icon_compare(g.info->title_id, &ic);
            report += g.displayName() + ": ";
            if (rc) {
                report += "can't check (ns " + code(rc) + ")";
            } else if (!ic.cache_bytes || !ic.storage_bytes) {
                report += "an icon is missing";
            } else {
                report += ic.same ? "up to date" : "OLD ICON";
            }
            report += "\n";
        }
        if (report.empty()) {
            report = "No installed games to check.\n";
        }
        confirm(report + "\nEmpty the icon cache? Icons reload after a restart",
                "Empty cache", [] {
                    uint32_t rc = o2n_ui_icon_cache_clear();
                    if (rc) {
                        alert("Couldn't empty the cache", "ns answered " + code(rc) + ".");
                    } else {
                        alert("Cache emptied", "Restart the console to see the new icons.");
                    }
                });
    }
};

class AboutTab : public Page
{
  public:
    AboutTab()
    {
        auto c = card();
        c->addView(text("PKP2NX " O2N_UI_VERSION, 28));
        auto n = note("Runs Switch 2 games on a Switch 1. Start games from the HOME menu; this "
                      "app only changes settings",
                      18);
        n->setMarginTop(4);
        c->addView(n);
        content->addView(c);
        content->addView(section("Files"));
        auto f = card();
        f->addView(note("Games: " + root() + "/games\nSettings: settings.ini in each game "
                        "folder\nLogs: logs in each game folder",
                        17));
        content->addView(f);
        content->addView(section("Community"));
        auto d = card();
        d->addView(note("Join the NX2NX1 Discord for help, test results, and porting talk: "
                        "discord.pkp2nx.com",
                        17));
        content->addView(d);
        content->addView(section("Open source"));
        auto l = card();
        l->addView(note("PKP2NX (GPL-3.0-or-later), based on Ounce2NX (MIT)\nborealis: Apache 2.0, with nanovg (zlib), yoga (MIT), "
                        "fmt (MIT), tinyxml2 (zlib), tweeny (MIT) and libpulsar (MIT)\n"
                        "Material icons: Apache 2.0\nlibnx: ISC\ndeko3d: zlib\nThe full "
                        "licence texts are in this app's romfs, in the folder licenses.",
                        17));
        content->addView(l);
    }
};

class NoGamesTab : public Page
{
  public:
    NoGamesTab()
    {
        auto c = card();
        c->addView(text("No games yet", 26));
        auto n = note("Upload a game with sdftp.py push-game, install its NSP, then reopen this "
                      "app. Games folder: " + root() + "/games",
                      18);
        n->setMarginTop(4);
        c->addView(n);
        content->addView(c);
    }
};
}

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

namespace
{
struct ShellTab
{
    std::string title;
    std::function<brls::View*()> make;
    brls::Box* pill = nullptr;
    brls::Label* label = nullptr;
    brls::Box* bar = nullptr;
};

class PkpShell : public brls::Box
{
  public:
    PkpShell() : brls::Box(brls::Axis::COLUMN)
    {
        setBackgroundColor(color::background());

        auto top = row();
        top->setHeight(68);
        top->setShrink(0);
        top->setBackgroundColor(nvgRGB(13, 17, 22));
        top->setPadding(0, 32, 0, 32);

        auto logo = new brls::Image();
        logo->setImageFromRes("img/o2n_icon.png");
        logo->setWidth(30);
        logo->setHeight(30);
        logo->setCornerRadius(7);
        top->addView(logo);

        auto brand = text("PKP2NX", 21, color::text());
        brand->setMarginLeft(12);
        brand->setSingleLine(true);
        top->addView(brand);

        auto sep = new brls::Box();
        sep->setWidth(1);
        sep->setHeight(24);
        sep->setMarginLeft(22);
        sep->setMarginRight(16);
        sep->setBackgroundColor(color::stroke());
        top->addView(sep);

        top->addView(keyBadge("L"));

        tabsRow = row();
        tabsRow->setMarginLeft(10);
        tabsRow->setMarginRight(10);
        tabsRow->setShrink(1);
        top->addView(tabsRow);

        top->addView(keyBadge("R"));

        auto fill = new brls::Box();
        fill->setGrow(1);
        top->addView(fill);

        // The community server, kept in view on every tab (text only: the console cannot open a link).
        auto dc = row();
        dc->setBackgroundColor(color::card());
        dc->setBorderColor(color::accent());
        dc->setBorderThickness(1);
        dc->setCornerRadius(14);
        dc->setPadding(5, 14, 5, 14);
        dc->setShrink(0);
        auto dcText = text("Join the Discord: discord.pkp2nx.com", 16, color::accent());
        dcText->setSingleLine(true);
        dc->addView(dcText);
        top->addView(dc);

        anchor = new brls::Box();
        anchor->setWidth(1);
        anchor->setHeight(1);
        anchor->setShrink(0);
        anchor->setFocusable(true);
        anchor->setHideHighlight(true);
        top->addView(anchor);
        addView(top);

        auto topLine = new brls::Box();
        topLine->setHeight(1);
        topLine->setShrink(0);
        topLine->setBackgroundColor(color::stroke());
        addView(topLine);

        body = column();
        body->setGrow(1);
        body->setShrink(1);
        addView(body);

        auto botLine = new brls::Box();
        botLine->setHeight(1);
        botLine->setShrink(0);
        botLine->setBackgroundColor(color::stroke());
        addView(botLine);

        auto footer = row();
        footer->setHeight(42);
        footer->setShrink(0);
        footer->setBackgroundColor(nvgRGB(13, 17, 22));
        footer->setPadding(0, 36, 0, 36);
        addHint(footer, "L / R", "Switch tab");
        addHint(footer, "A", "Select");
        addHint(footer, "B", "Back");
        addHint(footer, "+", "Exit");
        addView(footer);

        registerAction("", brls::BUTTON_LB, [this](brls::View*) {
            if (!tabs.empty()) {
                select((current - 1 + (int)tabs.size()) % (int)tabs.size());
            }
            return true;
        });
        registerAction("", brls::BUTTON_RB, [this](brls::View*) {
            if (!tabs.empty()) {
                select((current + 1) % (int)tabs.size());
            }
            return true;
        });
    }

    void rebuild(int focus)
    {
        tabs.clear();
        tabsRow->clearViews(true);

        if (games().empty()) {
            addEntry("Games", [] { return makeNoGamesTab(); });
        }
        for (size_t k = 0; k < games().size(); k++) {
            addEntry(games()[k].displayName(), [k] { return makeGameTab((int)k); });
        }
        // After every game, so a game's tab keeps its index (reloadTabs).
        for (size_t k = 0; k < games().size(); k++) {
            if (games()[k].folder == "pokopia") {
                std::string dir = games()[k].dir();
                addEntry(games().size() > 1 ? games()[k].displayName() + ": save editor"
                                            : "Save editor",
                         [dir] { return makeSaveEditorTab(dir); });
            }
        }
        addEntry("System", [] { return makeConsoleTab(); });
        addEntry("About", [] { return makeAboutTab(); });

        int target = focus < 0 ? 0 : focus >= (int)tabs.size() ? (int)tabs.size() - 1 : focus;
        current = -1;
        select(target);
    }

  private:
    brls::Box* tabsRow = nullptr;
    brls::Box* body = nullptr;
    brls::Box* anchor = nullptr; // invisible focus target that lives as long as the shell
    std::vector<ShellTab> tabs;
    int current = -1;

    static brls::Box* keyBadge(const std::string& cap)
    {
        auto b = row();
        b->setBackgroundColor(color::card());
        b->setBorderColor(color::stroke());
        b->setBorderThickness(1);
        b->setCornerRadius(6);
        b->setPadding(3, 9, 3, 9);
        b->setShrink(0);
        auto l = text(cap, 14, color::secondary());
        l->setSingleLine(true);
        b->addView(l);
        return b;
    }

    static void addHint(brls::Box* dst, const std::string& key, const std::string& label)
    {
        auto b = keyBadge(key);
        if (!dst->getChildren().empty()) {
            b->setMarginLeft(24);
        }
        dst->addView(b);
        auto t = text(label, 15, color::secondary());
        t->setMarginLeft(8);
        t->setSingleLine(true);
        dst->addView(t);
    }

    void addEntry(const std::string& title, std::function<brls::View*()> make)
    {
        int idx = (int)tabs.size();
        ShellTab st;
        st.title = title;
        st.make = std::move(make);

        auto p = column();
        p->setPadding(7, 16, 5, 16);
        p->setCornerRadius(8);
        p->setShrink(0);
        if (idx > 0) {
            p->setMarginLeft(6);
        }
        auto l = text(title, 18, color::secondary());
        l->setSingleLine(true);
        p->addView(l);

        auto bar = new brls::Box();
        bar->setHeight(2);
        bar->setMarginTop(4);
        bar->setCornerRadius(1);
        bar->setBackgroundColor(nvgRGBA(0, 0, 0, 0));
        p->addView(bar);

        p->registerClickAction([this, idx](brls::View*) {
            select(idx);
            return true;
        });
        // Touch: a tap on a pill opens its tab, as L and R do. The pill
        // takes no button focus, so up and down still scroll the page.
        p->addGestureRecognizer(new brls::TapGestureRecognizer(p, [this, idx] { select(idx); }));

        st.pill = p;
        st.label = l;
        st.bar = bar;
        tabsRow->addView(p);
        tabs.push_back(std::move(st));
    }

    void select(int idx)
    {
        if (idx < 0 || idx >= (int)tabs.size() || idx == current) {
            return;
        }
        current = idx;
        for (int i = 0; i < (int)tabs.size(); i++) {
            bool on = i == current;
            tabs[i].pill->setBackgroundColor(on ? color::raised() : nvgRGBA(0, 0, 0, 0));
            tabs[i].label->setTextColor(on ? color::text() : color::secondary());
            tabs[i].bar->setBackgroundColor(on ? color::accent() : nvgRGBA(0, 0, 0, 0));
        }
        // Focus must never point into the page about to be freed: borealis
        // calls onFocusLost on the old focus and the hint bar walks it, so
        // a dangling focus crashed in Hints::refillHints (V1, 2026-12-17).
        // Park it on the shell's anchor first, while the old page is alive.
        anchor->setFocusable(true);
        brls::Application::giveFocus(anchor);
        body->clearViews(true);
        brls::View* v = tabs[current].make();
        v->setGrow(1);
        body->addView(v);
        if (brls::View* f = v->getDefaultFocus()) {
            brls::Application::giveFocus(f);
            // Up from the page's first row must not land on the invisible anchor.
            anchor->setFocusable(false);
        }
    }
};

PkpShell* g_shell = nullptr;
}

void reloadTabs(int focus)
{
    loadGames();
    refreshApp();
    if (g_shell) {
        g_shell->rebuild(focus);
    }
}

brls::Activity* mainActivity()
{
    auto shell = new PkpShell();
    g_shell = shell;
    shell->rebuild(0);
    return new brls::Activity(shell);
}
}
