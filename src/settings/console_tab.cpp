// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The screen around the pages, and the pages that are not about one game: Something wrong?, This
// app, and the one that stands in when there are no games.

#include "games.hpp"
#include "kit.hpp"
#include "screens.hpp"

#ifdef PKP_SWITCH_UPDATE
#include "update_ui.hpp"
#endif

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <functional>
#include <string>
#include <utility>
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

// A button of the console as a round sign.
brls::Box* makeKeyBadge(const std::string& key)
{
    brls::Label* const sign = headline(key, 15.0f, color.background);
    brls::Box* const badge  = row({sign});
    badge->setJustifyContent(brls::JustifyContent::CENTER);
    badge->setBackgroundColor(color.text);
    badge->setHeight(30.0f);
    badge->setMinWidth(30.0f);
    badge->setCornerRadius(15.0f);
    badge->setShrink(0.0f);
    if (key.size() > 1)
        badge->setPadding(0.0f, 12.0f, 0.0f, 12.0f);
    return badge;
}

// ---- Something wrong? ----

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
        alert("Icon cache emptied", "Restart the Switch now. The HOME menu then loads the icons again.");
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
    // `game` may be null.
    SystemPage(const Game* game, const std::function<void(Place)>& open)
    {
        end->setMarginRight(16.0f);
        add({section("Last run"), card({outcome, log})});
        add({section("Running now"), card({runs, aboutIt, spaced(16.0f, row({end, refresh}))})});
        if (brls::View* const title = game ? titleCard(*game, open) : nullptr)
            add({section("On the HOME Menu"), title});
        if (game)
            add({section("Reset, bug reports, remove"),
                 card({note("Set everything back, turn on more logging, see the game's details, or "
                            "remove the game", 17.0f),
                       spaced(14.0f, row({button("Open", ButtonKind::Plain,
                                                 [open] { open(Place::Repair); }, BUTTON)}))})});
#ifdef PKP_SWITCH_UPDATE
        if (const std::string mods = swupd::modsNote(); !mods.empty())
            add({section("Mods"), card({note(mods, 17.0f)})});
#endif
        addClocks();
        add({section("HOME menu icons"),
             card({note("Old icons or a stale wireless cache? Clearing affects every title. "
                        "Restart afterward. For an installed wireless ID mismatch, check the PC "
                        "build instead.",
                        17.0f),
                   spaced(14.0f, row({button("Check icons", ButtonKind::Plain, checkIcons,
                                             BUTTON)}))})});
        add({section("Logs"), card({note("Each game keeps its logs in its folder", 17.0f),
                                    spaced(14.0f, logButtons())})});
        showLastRun();
        refreshApp();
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
        button("End game", ButtonKind::Danger,
               [this] { askToEndGame("", [this] { showRunning(); }); }, BUTTON);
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
        // What boot.c leaves behind before the game takes over. Closing it from the HOME Menu, as
        // most players do, ends that way too.
        const std::string left = "Game entered but the runtime did not write a final report";
        if (!summary.compare(0, left.size(), left))
        {
            // What follows its last words stays: notes of the run (o2n_summary_note), the build.
            const std::string last = "See last.log.";
            const size_t at        = summary.find(last);
            const size_t rest      = at == std::string::npos ? summary.find('\n') : at + last.size();
            summary = "The game ran and was closed. If it froze or closed by itself, the log tells more." +
                      (rest == std::string::npos ? "" : summary.substr(rest));
        }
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
                "Title ID " + hex16(app.tid) + ". Not a PKP2NX game.");

        // The focus must not stay on a button that goes.
        if (!game && brls::Application::getCurrentFocus() == end)
            brls::Application::giveFocus(refresh);
        end->setVisibility(game ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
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
            alert("Some logs are still there",
                  "Files that could not be deleted: " + std::to_string(left) +
                      ".\n\nClose the game if it is running, then try again.");
        else
            toast("Logs deleted");
    }
};

// ---- This app ----

// Its own settings, apart from those of the games: only the look so far.
std::string lookFile() { return onCard("app.ini"); }

Page* aboutPage(const std::function<void()>& looksNew)
{
    auto* page = new Page();
    auto* look = new brls::SelectorCell();
    look->init("App colors", {"Same as system", "Light", "Dark"}, static_cast<int>(savedLook()),
               [looksNew](int chosen) {
                   if (chosen < 0 || chosen > 2 || chosen == static_cast<int>(savedLook()))
                       return;
                   const char* const words[] = {"system", "light", "dark"};
                   std::ofstream out(lookFile(), std::ios::trunc);
                   out << "look = " << words[chosen] << "\n";
                   out.close();
                   if (!out)
                       return alert("Couldn't save", "Could not write " + lookFile() + ".");
                   looksNew();
               });
    page->add({new Setting(look)});
#ifdef PKP_SWITCH_UPDATE
    page->add({section("Updates"), swupd::controls()});
#endif
    page->add({section("About"), card({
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
               card({note("PKP2NX: GPL-3.0-or-later. It began on Ounce2NX (MIT) by traumzip and "
                          "everyone who sent code there. Thank you\n"
                          "borealis: Apache 2.0, with nanovg (zlib), yoga (MIT), fmt (MIT), "
                          "tinyxml2 (zlib), tweeny (MIT) and libpulsar (MIT)\n"
                          "Material icons: Apache 2.0\n"
                          "libnx: ISC\n"
                          "deko3d: zlib\n"
                          "The full license texts are in this app's romfs, in the folder licenses.",
                          17.0f)})});
    return page;
}

Page* noGamesPage(const std::function<void(Place)>& open)
{
    auto* page = new Page();
    page->add({card({
                   text("No games yet", 26.0f),
                   spaced(4.0f, note("Upload a game with sdftp.py push-game, install its NSP, then "
                                     "reopen this app. Games folder: " +
                                         onCard("games"),
                                     18.0f)),
               }),
               spaced(20.0f, row({button("Something wrong?", ButtonKind::Plain,
                                         [open] { open(Place::Help); }, 260.0f),
                                  button("This app", ButtonKind::Plain,
                                         [open] { open(Place::App); }, 260.0f)}))});
    return page;
}

// ---- The screen around them ----

const char* titleOf(Place place)
{
    switch (place)
    {
        case Place::Picture:    return "How should the game run?";
        case Place::AllPicture: return "Picture";
        case Place::Extras:     return "Extras";
        case Place::Saves:      return "Saves";
        case Place::Help:       return "Something wrong?";
        case Place::Repair:     return "Reset, bug reports, remove";
        case Place::App:        return "This app";
        case Place::Home:       break;
    }
    return "PKP2NX";
}

// A header, one page, and what the buttons do. B goes back to the page before.
class Shell : public brls::Box
{
  public:
    Shell() : brls::Box(brls::Axis::COLUMN)
    {
        setAlignItems(brls::AlignItems::STRETCH);

        // Holds the focus while the page is changed. It is not seen.
        anchor = new brls::Box();
        anchor->setWidth(1.0f);
        anchor->setHeight(0.0f);
        anchor->setFocusable(true);
        anchor->setHideHighlight(true);
        addView(anchor);
        inside = column();
        inside->setGrow(1.0f);
        inside->setHeight(0.0f);
        addView(inside);

        registerAction("", brls::BUTTON_B, [this](brls::View*) { return goBack(); }, true);
        for (const int step : {-1, 1})
            registerAction(
                "", step < 0 ? brls::BUTTON_LB : brls::BUTTON_RB,
                [this, step](brls::View*) { return nextGame(step); }, true);
    }

    // The first page, of this game or else the last one.
    void start(int number)
    {
        const int last = static_cast<int>(games().size()) - 1;
        game           = std::clamp(number, 0, std::max(0, last));
        way.clear();
        now = Place::Home;
        show(Place::Home);
        if (current() && backupAsked(*current()))
            open(Place::Saves);
    }

  private:
    brls::Box* anchor = nullptr;
    brls::Box* inside = nullptr;
    int game          = 0;
    std::vector<Place> way; // the pages that led here
    Place now = Place::Home, before = Place::Home;

    const Game* current() const
    {
        return games().empty() ? nullptr : &games()[static_cast<size_t>(game)];
    }

    void open(Place place)
    {
        if (place != now)
            way.push_back(now);
        // The page asks from inside a button of its own.
        brls::sync([this, place] { show(place); });
    }

    bool goBack()
    {
        if (way.empty())
            return true;
        const Place back = way.back();
        way.pop_back();
        show(back);
        return true;
    }

    bool nextGame(int step)
    {
        const int count = static_cast<int>(games().size());
        if (now != Place::Home || count < 2)
            return false;
        start((game + step + count) % count);
        return true;
    }

    brls::View* pageOf(Place place)
    {
        const Game* const of = current();
        const auto opener    = [this](Place to) { open(to); };
        if (place == Place::Help)
            return new SystemPage(of, opener);
        if (place == Place::App)
            return aboutPage([this] {
                brls::sync([this] {
                    applyStyle(savedLook());
                    show(Place::App);
                });
            });
        if (!of)
            return noGamesPage(opener);
        switch (place)
        {
            case Place::Picture:    return makePictureChoice(*of, opener);
            case Place::AllPicture: return makeGamePage(*of, GamePart::Picture, game);
            case Place::Extras:     return makeGamePage(*of, GamePart::Extras, game);
            case Place::Repair:     return makeGamePage(*of, GamePart::Repair, game);
            case Place::Saves:      return makeSavesPage(*of, opener);
            default:                return makeHome(*of, opener, before);
        }
    }

    brls::Box* header()
    {
        const bool home      = now == Place::Home;
        const Game* const of = current();
        auto* icon           = new brls::Image();
        icon->setImageFromRes("img/o2n_icon.png");
        icon->setWidth(38.0f);
        icon->setHeight(38.0f);
        icon->setCornerRadius(9.0f);
        brls::Label* const title = headline(home && of ? of->displayName() : titleOf(now), 34.0f);
        title->setMarginLeft(16.0f);
        title->setGrow(1.0f);
        brls::Box* const top = row({icon, title});
        top->setHeight(76.0f);
        top->setShrink(0.0f);
        top->setPadding(18.0f, 44.0f, 0.0f, 44.0f);
        if (home || now == Place::Saves)
        {
            brls::Label* const aside =
                text(home ? "PKP2NX " O2N_UI_VERSION : "Your current save is backed up before a restore",
                     18.0f, color.secondary);
            aside->setSingleLine(true);
            aside->setShrink(0.0f);
            top->addView(aside);
        }
        return top;
    }

    brls::Box* footer()
    {
        std::vector<std::pair<const char*, const char*>> hints{{"A", "Choose"}, {"+", "Exit"}};
        if (now == Place::Saves)
            hints = {{"A", "Choose"}, {"B", "Back"}};
        else if (now != Place::Home)
            hints.insert(hints.begin() + 1, {"B", "Back"});
        else if (games().size() > 1)
            hints.insert(hints.begin(), {"L / R", "Other game"});
        brls::Box* const line = row();
        line->setHeight(54.0f);
        line->setShrink(0.0f);
        line->setPadding(0.0f, 44.0f, 10.0f, 44.0f);
        line->setJustifyContent(brls::JustifyContent::FLEX_END);
        for (const auto& [key, does] : hints)
        {
            brls::Box* const badge = makeKeyBadge(key);
            badge->setMarginLeft(28.0f);
            brls::Label* const words = text(does, 19.0f);
            words->setSingleLine(true);
            words->setMarginLeft(10.0f);
            line->addView(badge);
            line->addView(words);
        }
        return line;
    }

    void show(Place place)
    {
        before = std::exchange(now, place);
        setBackgroundColor(color.background);
        anchor->setFocusable(true);
        brls::Application::giveFocus(anchor);
        inside->clearViews();

        brls::View* const page = pageOf(place);
        page->setGrow(1.0f);
        page->setHeight(0.0f);
        inside->addView(header());
        inside->addView(page);
        inside->addView(footer());
        if (brls::View* const first = page->getDefaultFocus())
        {
            brls::Application::giveFocus(first);
            anchor->setFocusable(false);
        }
    }
};

// The one on the screen, for reloadTabs. borealis owns it.
Shell* g_shell = nullptr;

} // namespace

Look o2n::ui::savedLook()
{
    const std::string words = readText(lookFile());
    for (const Look look : {Look::Light, Look::Dark})
        if (words.find(look == Look::Light ? "look = light" : "look = dark") != std::string::npos)
            return look;
    return Look::System;
}

void o2n::ui::askToEndGame(const std::string& why, std::function<void()> then)
{
    const Game* const game = runningGame();
    if (!game)
        return;
    confirm((why.empty() ? "" : why + "\n\n") + "End " + game->displayName() +
                "?\n\nUnsaved progress is lost.",
            "End game", [then = std::move(then)] {
                const uint32_t refused = o2n_ui_end_app(&runningApp());
                refreshApp(); // whatever the answer was
                if (refused)
                    alert("Couldn't end the game", "pm:shell answered " + hexCode(refused) + ".");
                else
                    toast("Game ended");
                then();
            });
}

brls::Activity* o2n::ui::mainActivity()
{
    g_shell = new Shell();
    g_shell->start(0);
    return new brls::Activity(g_shell);
}

void o2n::ui::reloadTabs(int focus)
{
    loadGames();
    refreshApp();
    if (g_shell)
        g_shell->start(focus);
}
