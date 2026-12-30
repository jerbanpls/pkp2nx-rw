// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

// The first page: what to do next in one large tile, the ways to everything else beside it, and
// how far it all is below.

#include "cards.hpp"
#include "connection.hpp"
#include "desk.hpp"
#include "engine.hpp"
#include "game_state.hpp"
#include "pick.hpp"
#include "prepare.hpp"
#include "screens.hpp"
#include "tasks.hpp"
#include "widgets.hpp"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <string>
#include <utility>
#include <vector>

using namespace o2n;
using namespace o2n::gui;

namespace
{

struct Deed
{
    std::string label; // empty: there is none
    std::function<void()> act;
};

// What the large tile says now.
struct Now
{
    std::string head, say;
    Deed main, other;
    bool wrong = false; // the warm tile
    // Work that runs: how far, and in words.
    bool works  = false;
    float share = -1;
    std::string doing;
    // Beside it, in place of the small tiles: what to look at, each with a line under it.
    std::vector<std::pair<std::string, std::string>> checks;

    // What the tile is built from. The progress moves without building it anew.
    std::string shape() const
    {
        std::string all = head + "\n" + say + "\n" + main.label + "\n" + other.label;
        for (const auto& [ask, hint] : checks)
            all += "\n" + ask + hint;
        return all + (wrong ? "!" : "") + (works ? "%" : "");
    }
};

// ---- The game this page is about ----

// The first one of the list that can be read; "" while none is known.
std::string gameHere()
{
    for (const json::Value& game : task("games").result["games"].list())
        if (game["error"].isNull() && !game["folder"].str().empty())
            return game["folder"].str();
    return {};
}

void openGame(const std::string& folder)
{
    showGame(folder);
    goTo(Screen::Games);
}

// ---- What to do next ----

// It failed, and not because it was stopped here.
bool failed(const Task& t)
{
    return t.ran && !t.running && !t.ok && t.trouble.code != "stopped" && t.trouble.code != "job_stopped";
}

Now waiting(const std::string& head, const std::string& doing)
{
    Now now;
    now.head  = head;
    now.works = true;
    now.doing = doing;
    return now;
}

Now follow(const std::string& head, const std::string& say, const Task& t, Deed stop)
{
    Now now   = waiting(head, progressText(t.progress));
    now.say   = say;
    now.share = t.progress.share();
    now.main  = {};
    now.other = t.stopAsked ? Deed{} : std::move(stop);
    if (t.stopAsked)
        now.doing = "Stopping\u2026";
    return now;
}

// What went wrong, as far as the tile has room for it. The Activity page has all of it.
std::string briefly(const std::string& trouble)
{
    constexpr size_t LINES = 4, LETTERS = 280;
    if (trouble.size() <= LETTERS && std::count(trouble.begin(), trouble.end(), '\n') < std::ptrdiff_t(LINES))
        return trouble;
    size_t cut = std::min(trouble.find('\n'), LETTERS);
    while (cut < trouble.size() && cut > 0 && (static_cast<unsigned char>(trouble[cut]) & 0xC0) == 0x80)
        --cut; // never within a letter
    return trouble.substr(0, cut) + "\nThe Activity page, under \"Something Wrong?\", has all of it.";
}

Now wrong(const std::string& head, const std::string& say, Deed main, Deed other = {})
{
    Now now;
    now.head  = head;
    now.say   = briefly(say);
    now.main  = std::move(main);
    now.other = std::move(other);
    now.wrong = true;
    return now;
}

Now next(const std::string& head, const std::string& say, Deed main, Deed other = {})
{
    Now now   = wrong(head, say, std::move(main), std::move(other));
    now.wrong = false;
    return now;
}

Deed openSetup() { return {"Open Setup", [] { goTo(Screen::Setup); }}; }

Deed details(const std::string& folder)
{
    return {"See Every Step", [folder] { openGame(folder); }};
}

// Chooses another way to the console and shows its page, which says what that needs.
void takeWay(const std::string& way)
{
    lastCardFolder(); // kept, for the way back
    settings().via = way == "ftp" ? "" : way;
    saveSettings();
    refreshDoctor();
    goTo(Screen::Console);
}

Deed otherWay()
{
    const bool usb = connectionWays().size() > 2;
    if (connectionWay() == "ftp")
        return usb ? Deed{"Use a USB Cable", [] { takeWay("usb"); }} : Deed{};
    return {"Use Wi-Fi", [] { takeWay("ftp"); }};
}

// The three things to look at when the console does not answer.
std::vector<std::pair<std::string, std::string>> thingsToCheck()
{
    const std::string way = connectionWay();
    if (way == "usb")
        return {{"Is the cable plugged in?", "Use one that carries data, not only power."},
                {"Is the USB app open?", "Keep the file transfer app open while copying."},
                {"Is anything else using it?", "Close other windows that show the Switch."}};
    if (way == "folder")
        return {{"Is the card in the reader?", "This PC must show it as a drive."},
                {"Is it the right folder?", "It's set to " + desk::homeShort(settings().via) + "."},
                {"Can it be written to?", "Some cards and readers have a lock switch."}};
    const std::string& host = settings().host;
    return {{"Is it awake?", "It must be on the same Wi-Fi as this PC."},
            {"Is the FTP app open?", "Keep it open while copying."},
            {"Is the address right?",
             host.empty() ? "It's the one in the checkout's .env file." : "It's set to " + host + "."}};
}

Now notAnswering(const std::string& folder)
{
    // What failed is tried again: a copy, or only the connection.
    const Task& copy = task(latest(CopyKeys(folder).ofCopySteps()));
    const bool again = failed(copy);
    const auto retry = [folder, again]
    {
        if (again)
            startCopy(folder, "copy", false);
        else
            testConnection();
    };
    Now now = wrong(cardLocked()                  ? "Your SD Card Is Locked"
                    : connectionWay() == "folder" ? "Your SD Card Isn't There"
                                                  : "Your Switch Isn't Answering",
                    again ? "The copy is not complete. Check these three things, then try again: it goes on with "
                            "what is missing."
                          : "Check these three things, then try again.",
                    {"Try Again", retry}, otherWay());
    now.checks = thingsToCheck();
    return now;
}

Now copyNow(const GameState& g)
{
    const std::string folder = g.folder, name = g.name();
    const CopyKeys keys(folder);
    const std::string key = latest(keys.ofCopySteps());
    const Task& last      = task(key);
    const Task& saves     = task("saves");

    if (!consoleReason().empty())
        return next("Connect Your Switch",
                    name + " is ready to copy. Tell PKP2NX how to reach your Switch: over Wi-Fi, with a "
                           "USB cable, or with the SD card in this PC.",
                    {"Set Up the Connection", [] { goTo(Screen::Console); }}, details(folder));
    if (running("card"))
        return waiting("Looking for Your Switch", "Connecting\u2026");
    if (cardBusy())
        return waiting("Your Switch Is Busy", "Something else is being copied\u2026");
    if (consoleReach() == Reach::Bad)
        return notAnswering(folder);
    if (copyHeld(folder))
        return wrong("Your Saves Come First",
                     errorText(saves) + "\nSo the copy did not start. You can switch this off on the Saves page.",
                     {"Try Again", [folder] { startCopy(folder, "copy", false); }},
                     {"Open Saves", [] { goTo(Screen::Saves); }});
    // A connection that failed is told above, as long as it is the one that is chosen.
    const std::string& why = last.trouble.code;
    const bool connection  = why == "no_card" || why == "lost" || why == "card_locked";
    if (failed(last) && !connection)
        return wrong("The Copy Stopped", errorText(last),
                     {"Try Again", [folder] { startCopy(folder, "copy", false); }}, details(folder));

    if (g.copy.all)
    {
        const Task& game = task(keys.game);
        const bool install =
            last.ok && (last.result["reinstall"].truthy() || (key == keys.data && game.result["reinstall"].truthy()));
        if (install)
            return next("Finish on Your Switch", copiedText(g, key), {}, details(folder));
        return next(name + " Is on Your Switch",
                    "Everything is copied. If you have not installed it since, open PKP2NX in the homebrew menu "
                    "and press Install. Then start it from the HOME Menu." +
                        std::string(g.copy.waits ? " It keeps the shader pack it has for now, which works the same. The "
                                                   "smaller one goes with a later copy." : ""), {},
                    details(folder));
    }
    // None changed: they are what a copy that was cut short has not sent yet.
    const int parts       = g.copy.sendable + (g.copy.title ? 1 : 0);
    if (g.copy.any && !parts)
        return next("Something Is Missing on This PC",
                    "What is here is on your Switch already, but a part of " + name + " is no longer on this PC. "
                    "See Every Step shows which one to make again.",
                    details(folder));
    if (!g.copy.lacking.empty() && parts)
        return next("Put " + name + " on Your Switch",
                    "This is not the SD card you last copied to. No longer on this PC: " +
                        joined(g.copy.lacking, ", ") + ". Copy the rest now; PKP2NX then makes what is missing again.",
                    {g.copy.title ? "Copy and Install" : "Copy", [folder] { startCopy(folder, "copy", false); }},
                    details(folder));
    // The pack has to go but could not: the same Copy again would change nothing.
    const std::string held = parts == 1 && !g.copy.title && last.ok ? last.result["pack_waits"].str() : "";
    const std::string say = !held.empty() ? "The new shader pack still has to be copied. " + held
                            : !g.copy.any ? "Everything is ready."
                            : std::to_string(parts) + (parts == 1 ? " part" : " parts") +
                                  (g.copy.stale.empty() ? " still to copy. What your Switch has already is not sent again."
                                                        : " changed since the last copy.");
    return next("Put " + name + " on Your Switch", say,
                {g.copy.title ? "Copy and Install" : "Copy",
                 [folder, all = !g.copy.known] { startCopy(folder, "copy", all); }},
                otherWay());
}

// The chosen folder has the dump as one file, a NUP: it is unpacked first.
Now packedNow(const std::string& folder, const std::vector<json::Value>& nups, const Deed& choose)
{
    if (nups.size() > 1)
        return next("Which File Is Your Dump?",
                    "The folder has " + std::to_string(nups.size()) + " .nup files. Choose the one to unpack.",
                    {"Choose the File", [folder, start = nups[0]["path"].str()]
                     {
                         pick(Pick::File, "Your Dump's .nup File", start,
                              [folder](const std::string& nup)
                              {
                                  if (!nup.empty())
                                      extractNup(folder, nup, "");
                              },
                              {"NUP File", "*.nup"});
                     }},
                    {"Another Folder", choose.act});
    const std::string nup = nups[0]["path"].str();
    return next("Unpack Your Dump",
                lastName(nup) + " has your dump in it. PKP2NX unpacks it next to that file. That takes about " +
                    decimalBytes(nups[0]["bytes"].num()) + " more, and a few minutes.",
                {"Unpack", [folder, nup] { extractNup(folder, nup, ""); }}, {"Another Folder", choose.act});
}

Now dumpNow(const GameState& g)
{
    const std::string folder = g.folder;
    const Task& check        = task(setKey(folder, "exefs"));
    const Task& nup          = task("nup:" + folder);
    if (check.running)
        return waiting("Checking Your Dump", progressText(check.progress));
    if (nup.running)
        return follow("Unpacking Your Dump", "", nup, {"Stop", [folder] { stopTask("nup:" + folder); }});

    const Deed choose{"Choose the Folder", [folder, now = g.game["dump_root"].str()]
                      {
                          pick(Pick::Folder, "Your Dump's Folder", now, [folder](const std::string& path)
                               { picked(folder, dumpFolders() ? "dump-root" : "exefs", path); });
                      }};
    if (failed(nup) && nup.finished > check.finished)
        return wrong("Unpacking Stopped", errorText(nup),
                     {"Try Again", [folder, last = lastNup(folder)] { extractNup(folder, last.nup, last.parent); }},
                     {"Another Folder", choose.act});
    if (const auto& packed = check.result["packed"].list(); check.ok && !packed.empty())
        return packedNow(folder, packed, choose);
    if (failed(check))
        return wrong("This Dump Can't Be Used", errorText(check), choose, details(folder));
    return next("Add Your " + g.name() + " Dump",
                "PKP2NX works from your own copy of the game. Choose the folder with your NUP file, or with a dump "
                "that is unpacked already.", choose,
                details(folder));
}

// The build steps, one after the other.
Now prepareNow(const GameState& g, const std::string& step)
{
    const std::string folder = g.folder;
    const Task& last         = task(stepTask(folder, step));
    const Deed go{"Prepare " + g.name(), [folder] { prepare(folder); }};

    const std::string& stopped = g.all["job"]["error"].str();
    const bool jobFailed       = step == "shaders" && g.all["job"]["state"].str() == "failed";
    if (failed(last) || jobFailed)
        return wrong("Preparing Stopped", failed(last) ? errorText(last) : tidy(sentence(stopped)),
                     {"Try Again", go.act}, details(folder));
    if (step == "shaders" && g.all["job"]["state"].str() == "stopped")
        return next("Preparing Is Paused", "The shader pack goes on where it stopped.", {"Continue", go.act},
                    details(folder));
    // After an update only the title is made anew, from what is here.
    if (step == "nsp" && g.done("shaders"))
        return next("Make " + g.name() + "'s Title Again",
                    "PKP2NX or the icon changed since it was made. This takes about a minute.",
                    {"Make the Title", go.act}, details(folder));
    if (step == "movies")
        return next("Make " + g.name() + "'s Movie Pack",
                    "The rest is ready. PKP2NX makes the game's movies ready for your Switch.",
                    {"Make the Movie Pack", go.act}, details(folder));
    return next("Prepare " + g.name(),
                "PKP2NX makes the files your Switch needs from your dump. The first time can take hours; you can "
                "stop and go on later.",
                go, details(folder));
}

// The build step that runs for a game, or nothing.
std::string stepAtWork(const std::string& folder)
{
    for (const char* step : {"nsp", "shaders", "movies"})
        if (running(stepTask(folder, step)))
            return step;
    return {};
}

Now gameNow(const std::string& folder)
{
    const Task& state = stateTask(folder);
    if (!state.ran)
        return waiting("Welcome to PKP2NX", "Looking at your files\u2026");
    if (!state.ok)
        return wrong("Your Files Can't Be Read", errorText(state), {"Try Again", [folder] { refreshGame(folder); }},
                     openSetup());

    const GameState g(folder);
    const CopyKeys keys(folder);
    if (copyWaits(folder))
        return follow("Copying New Save Backups First", "The copy to your Switch starts right after.", task("saves"),
                      {"Stop", [] { stopTask("saves"); }});
    for (const std::string& key : {keys.changed, keys.game, keys.data, keys.title})
        if (running(key))
            return follow("Copying " + g.name() + " to Your Switch", connectionWay() == "folder" ? "Leave the SD card in." : "Leave the Switch on and connected.",
                          task(key),
                          {"Stop", [key] { stopTask(key); }});
    const std::string step = stepAtWork(folder);
    const Deed stop{"Stop", [folder] { stopPreparing(folder); }};
    if (!step.empty())
    {
        std::string say = "Now: " + (step == "movies" ? MOVIE_STEP : stepName(step, "")) +
                          (step == "shaders" ? ". This step goes on when you close the app." : ". Keep this app open.");
        if (const std::string why = buildGoesOn(folder); step == "shaders" && !why.empty())
            say += "\n" + why;
        return follow("Preparing " + g.name(), say, task(stepTask(folder, step)), stop);
    }
    if (preparing(folder))
    {
        Now now   = waiting("Preparing " + g.name(), "Looking at what comes next\u2026");
        now.other = stop;
        return now;
    }

    const std::string todo = nextStep(g);
    if (todo == "dump" || dumpChanging(folder))
        return dumpNow(g);
    if (todo == "copy")
        return copyNow(g);
    // All that is missing for the steps still to do, not only for the next one.
    std::vector<std::string> lacks;
    for (const json::Value& step : g.all["steps"].list())
        for (const json::Value& need : step["needs"].list())
            if (step["status"].str() != "done" && std::find(lacks.begin(), lacks.end(), need.str()) == lacks.end())
                lacks.push_back(need.str());
    if (!lacks.empty())
    {
        return next(lacks.size() == 1 ? "This PC Needs One More Thing" : "This PC Needs a Few More Things",
                    "Still missing: " + joinAnd(lacks) + ". Setup shows how to get " +
                        (lacks.size() == 1 ? "it." : "them."),
                    openSetup(), details(folder));
    }
    if (todo == "modules")
        return next("One File Set Comes from Your Switch", "The steps page shows how to get the game's modules.",
                    {"See the Steps", [folder] { openGame(folder); }});
    if (todo == "movies" && !moviesWait(g).empty())
        return next("This PC Needs One More Thing", moviesWait(g), openSetup(), details(folder));
    return prepareNow(g, todo);
}

Now whatNow()
{
    const Task &bundled = task("bundled"), &games = task("games"), &doctor = task("doctor");
    if (bundled.running)
        return waiting("Setting Up PKP2NX", progressText(bundled.progress));
    if (bundled.ran && !bundled.ok)
        return wrong("Setting Up Didn't Finish", errorText(bundled), {"Try Again", useBundled}, openSetup());
    if (enginePath(settings().repo).empty())
        return next("Set Up PKP2NX", "Choose the PKP2NX folder this app works with.", openSetup());
    if (doctor.ran && !doctor.ok)
        return wrong("PKP2NX Can't Start Its Tools", errorText(doctor), openSetup());
    if (games.ran && !games.ok)
        return wrong("Your Files Can't Be Read", errorText(games), {"Try Again", refreshGames}, openSetup());

    const std::string folder = gameHere();
    if (!folder.empty())
        return gameNow(folder);
    if (!games.ran || games.running)
        return waiting("Welcome to PKP2NX", "Looking at your files\u2026");
    return wrong("No Game Profile Found", "The PKP2NX folder in use has none that can be read.", openSetup(),
                 {"See the List", [] { goTo(Screen::Games); }});
}

// ---- The page ----

class HomeTab : public brls::Box
{
  public:
    HomeTab() : brls::Box(brls::Axis::COLUMN)
    {
        setAlignItems(brls::AlignItems::STRETCH);
        setPadding(desk::gap::s, desk::gap::xxl, desk::gap::l, desk::gap::xxl);
        tiles = desk::hbox();
        tiles->setAlignItems(brls::AlignItems::STRETCH);
        tiles->setGrow(1.0f);
        addView(tiles);
        steps = desk::hbox();
        steps->setHeight(58.0f);
        steps->setShrink(0.0f);
        steps->setMarginTop(desk::gap::m);
        addView(steps);

        listener = tasksChanged().listen([this](const std::string&) { refresh(); });
        refresh();
    }

  private:
    // What a step still needs is in the game's state: that is as old as the last look at the tools.
    static void readAnewIfOld(const std::string& folder)
    {
        const Task &state = stateTask(folder), &doctor = task("doctor");
        if (state.ran && !state.running && doctor.ran && !doctor.running && state.finished < doctor.finished)
            refreshGame(folder);
    }

    void refresh()
    {
        if (!gameHere().empty())
            readAnewIfOld(gameHere());
        const Now now = whatNow();
        if (now.shape() != built)
        {
            built = now.shape();
            build(now);
        }
        if (progress)
            progress->set(now.share, now.doing);
        const std::string folder = gameHere();
        const bool known         = !folder.empty() && stateTask(folder).ran && stateTask(folder).ok;
        showSteps(known ? folder : "", now.wrong && !now.checks.empty());
    }

    void build(const Now& now)
    {
        const bool keyboard = desk::focusVisible();
        progress            = nullptr;
        desk::clear(tiles);
        desk::Button* first = addMain(now);
        if (now.checks.empty())
            addWays();
        else
            addChecks(now);
        if (keyboard && first)
            brls::Application::giveFocus(first);
    }

    // Gives its first button, if it has one.
    desk::Button* addMain(const Now& now)
    {
        const ui::Surface& on = now.wrong ? ui::color.warm : ui::color.main;
        auto* tile            = desk::plate(on);
        tile->setPadding(28.0f, 28.0f, 28.0f, 28.0f);
        tile->setWidth(0.0f);
        tile->setGrow(now.checks.empty() ? 1.75f : 1.45f);
        tile->addView(new ui::ConsolePicture(320.0f, now.wrong ? ui::Scene::Question : ui::Scene::Hills));
        tile->addView(desk::spacer());

        auto* head = new desk::Text(now.head, 30.0f, on.ink, desk::Face::SemiBold);
        head->setLineHeight(1.2f);
        tile->addView(head);
        if (!now.say.empty())
            desk::add(tile, new desk::Text(now.say, 15.0f, on.soft), desk::gap::s);
        if (now.works)
            progress = desk::add(tile, new desk::TileProgress(on), desk::gap::l);

        desk::Button* first = nullptr;
        auto* row           = desk::hbox();
        row->setHeight(44.0f);
        if (!now.main.label.empty())
        {
            first = desk::button(now.main.label, desk::Kind::Primary, now.main.act);
            first->setHeight(44.0f);
            first->settle();
            row->addView(first);
        }
        if (!now.other.label.empty())
        {
            auto* other = desk::add(row, new desk::QuietButton(now.other.label, on, now.other.act), desk::gap::s);
            first       = first ? first : other;
        }
        if (row->getChildren().empty())
            delete row;
        else
            desk::add(tile, row, desk::gap::l);
        tiles->addView(tile);
        return first;
    }

    brls::Box* besideMain(float share)
    {
        auto* box = desk::vbox();
        box->setWidth(0.0f);
        box->setGrow(share);
        return desk::add(tiles, box, desk::TILE_GAP);
    }

    void addWays()
    {
        auto* beside    = besideMain(2.1f);
        const auto row   = [beside](std::initializer_list<desk::Tile*> inIt)
        {
            auto* line = desk::hbox();
            line->setAlignItems(brls::AlignItems::STRETCH);
            line->setHeight(0.0f);
            line->setGrow(1.0f);
            for (desk::Tile* tile : inIt)
                desk::add(line, tile, desk::TILE_GAP);
            desk::add(beside, line, desk::TILE_GAP);
        };
        const std::string ways = connectionWays().size() > 2 ? "Wi-Fi, USB cable or SD card" : "Wi-Fi or SD card";
        row({desk::smallTile(ui::Mark::Save, "Saves", "Copy backups to this PC and back", ui::color.sea,
                             [] { goTo(Screen::Saves); })});
        row({desk::smallTile(ui::Mark::Waves, "Connection", ways, ui::color.quiet, [] { goTo(Screen::Console); }),
             desk::smallTile(ui::Mark::Question, "Something Wrong?", "Get logs, open Rescue", ui::color.warm,
                             [] { goTo(Screen::Help); })});
    }

    void addChecks(const Now& now)
    {
        auto* beside = besideMain(1.0f);
        int number   = 1;
        for (const auto& [ask, hint] : now.checks)
        {
            auto* card = desk::plate(ui::color.quiet);
            card->setAxis(brls::Axis::ROW);
            card->setAlignItems(brls::AlignItems::CENTER);
            card->setHeight(0.0f);
            card->setGrow(1.0f);
            card->addView(new desk::StepCircle(number++, desk::StepCircle::State::Plain));
            auto* words = desk::vbox();
            words->setShrink(1.0f);
            words->addView(new desk::Text(ask, 17.0f, ui::color.quiet.ink, desk::Face::SemiBold));
            desk::add(words, new desk::Text(hint, desk::size::body, ui::color.quiet.soft), desk::gap::xs);
            desk::add(card, words, desk::gap::l);
            desk::add(beside, card, desk::TILE_GAP);
        }
    }

    // The four parts of the way, under the tiles. Each opens the page with all of it.
    void showSteps(const std::string& folder, bool noAnswer)
    {
        struct Part
        {
            const char* name;
            bool done;
            const char *ready, *open;
        };
        std::vector<Part> parts;
        if (!folder.empty())
        {
            const GameState g(folder);
            const StepsSoFar all(g);
            const bool found = g.done("dump"), ready = all.complete();
            parts = {{"Your Game Files", found, "Found", "Next"},
                     {"Game Prepared", ready, "Finished", "Next"},
                     {"Copy and Install", g.copy.all, "Copied", noAnswer ? "Waiting for the Switch" : "Next"},
                     {"Play", false, "", "From the HOME Menu"}};
        }
        std::string looks = folder;
        for (const Part& part : parts)
            looks += part.done ? std::string("+") : std::string("-") + part.open;
        if (looks == stepsBuilt)
            return;
        stepsBuilt = looks;
        desk::clear(steps);

        bool before = true; // all before this one are done
        for (size_t i = 0; i < parts.size(); ++i)
        {
            const Part& part = parts[i];
            const bool now   = before && !part.done;
            before           = before && part.done;
            const bool last  = i + 1 == parts.size();
            auto* step       = new desk::Row([folder] { openGame(folder); });
            step->setPadding(0.0f, desk::gap::m, 0.0f, desk::gap::m);
            step->setWidth(0.0f);
            step->setGrow(1.0f);
            step->setJustifyContent(brls::JustifyContent::FLEX_START);
            using State = desk::StepCircle::State;
            step->addView(new desk::StepCircle(static_cast<int>(i) + 1,
                                               part.done ? State::Done : now ? State::Now : State::Later));
            auto* words = desk::vbox();
            words->addView(new desk::Text(part.name, desk::size::body, desk::color::text(), desk::Face::SemiBold));
            desk::add(words, desk::caption(part.done ? part.ready : now || last ? part.open : "Later"), 2.0f);
            desk::add(step, words, desk::gap::m);
            steps->addView(step);
        }
    }

    TaskListener listener;
    brls::Box* tiles             = nullptr;
    brls::Box* steps             = nullptr;
    desk::TileProgress* progress = nullptr; // on the tile, while work runs
    std::string built, stepsBuilt;          // what is shown
};

} // namespace

brls::View* gui::makeHomeTab() { return new HomeTab(); }
