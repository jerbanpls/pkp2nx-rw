// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

// The Games page: the list of the checkout's game profiles, and a page for
// each game with the steps that take its dump to a title on the console.
//
//   Choices     values of local.ini on their way to the engine
//   GameState   what the engine last said about a game
//   GameStep    one step: layout, progress, buttons; a class for each kind
//   GameList, GamePage, GamesTab   the two pages and the tab that holds one
//
// Views belong to borealis. Callbacks that can come late (a file dialog, a
// task) hold the game's folder and never a view or a step.

#include <algorithm>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <thread>
#include <utility>
#include <vector>

#include "desk.hpp"
#include "engine.hpp"
#include "icon.hpp"
#include "pick.hpp"
#include "screens.hpp"
#include "widgets.hpp"

namespace o2n::gui
{
namespace
{
using namespace o2n::desk;

using Strings = std::vector<std::string>;
using brls::Visibility;

// Wider than this, a step's icon and buttons would be far from its text.
constexpr float PAGE_WIDTH = 880;

// How long a button that took another's place ignores clicks.
constexpr double SETTLE_SECONDS = 0.4;

// --- small helpers --------------------------------------------------------

bool startsWith(const std::string& s, const std::string& head)
{
    return s.compare(0, head.size(), head) == 0;
}

std::string joined(const Strings& items, const std::string& sep)
{
    std::string out;
    for (const auto& item : items) {
        if (!out.empty()) {
            out += sep;
        }
        out += item;
    }
    return out;
}

bool visible(brls::View* v)
{
    return v->getVisibility() == Visibility::VISIBLE;
}

void showIf(brls::View* v, bool on)
{
    v->setVisibility(on ? Visibility::VISIBLE : Visibility::GONE);
}

// A path in two: the folder it is in ("" for a bare name) and its last name.
// Slashes at its end do not count.
std::pair<std::string, std::string> splitPath(std::string path)
{
    while (path.size() > 1 && (path.back() == '/' || path.back() == '\\')) {
        path.pop_back();
    }
    const size_t slash = path.find_last_of("/\\");
    if (slash == std::string::npos) {
        return { "", path };
    }
    return { path.substr(0, slash ? slash : 1), path.substr(slash + 1) };
}

std::string dirName(const std::string& path)
{
    return splitPath(path).first;
}

// How long ago a time of the engine's (seconds since 1970) was.
std::string whenText(double at)
{
    if (at <= 0) {
        return "";
    }
    const std::time_t then = (std::time_t)at;
    const double age       = std::difftime(std::time(nullptr), then);
    if (age < 90) {
        return "just now";
    }
    if (age < 60 * 60) {
        return std::to_string((int)(age / 60)) + " min ago";
    }
    if (age < 24 * 60 * 60) {
        const int hours = (int)(age / (60 * 60));
        return std::to_string(hours) + (hours == 1 ? " hour ago" : " hours ago");
    }
    char day[32];
    std::strftime(day, sizeof(day), "%Y-%m-%d", std::localtime(&then));
    return std::string("on ") + day;
}

// --- a game's tasks -------------------------------------------------------

// Task keys are "what:folder" or "what:folder:part".
std::string folderOf(const std::string& key)
{
    const size_t from = key.find(':');
    if (from == std::string::npos) {
        return "";
    }
    const size_t to = key.find(':', from + 1);
    return key.substr(from + 1, to == std::string::npos ? to : to - from - 1);
}

const Task& stateTask(const std::string& folder)
{
    return task("state:" + folder);
}

std::string setKey(const std::string& folder, const std::string& what)
{
    return "set:" + folder + ":" + what;
}

std::string modulesKey(const std::string& folder)
{
    return "pull:" + folder + ":modules";
}

// The copies: what changed; all of it, the game and then its data; or the title
// alone, which its own step shows.
struct CopyKeys
{
    std::string changed, game, data, title;
    explicit CopyKeys(const std::string& folder)
        : changed("push:" + folder + ":changed")
        , game("push:" + folder + ":game")
        , data("push:" + folder + ":romfs")
        , title("push:" + folder + ":nsp")
    {
    }
    Strings ofCopySteps() const { return { changed, game, data }; }
    bool anyRunning() const
    {
        return running(changed) || running(game) || running(data) || running(title);
    }
};

// For a task that changed something of the game: read its state again.
std::function<void(const Task&)> readAgain(const std::string& folder)
{
    return [folder](const Task&) { refreshGame(folder); };
}

void copyChanged(const std::string& folder)
{
    startTask(CopyKeys(folder).changed, { "push", folder, "changed" }, readAgain(folder));
}

void copyAll(const std::string& folder)
{
    startTask(CopyKeys(folder).game, { "push", folder, "game" }, [folder](const Task& t) {
        if (!t.ok) {
            refreshGame(folder);
            return;
        }
        startTask(CopyKeys(folder).data, { "push", folder, "romfs" }, readAgain(folder));
    });
}

void fetchModules(const std::string& folder)
{
    startTask(modulesKey(folder), { "pull", folder, "modules" }, readAgain(folder));
}

// Does anything run that reads the dump chosen now?
bool dumpInUse(const std::string& folder)
{
    return CopyKeys(folder).anyRunning() || running(modulesKey(folder)) ||
           running("shaders:" + folder) || running("watch:" + folder) ||
           running("movies:" + folder);
}

// The key of the task to show out of several: one that runs, else the one
// that ended last, else the first.
std::string latest(const Strings& keys)
{
    std::string best         = keys.front();
    unsigned long long ended = 0;
    for (const auto& key : keys) {
        const Task& t = task(key);
        if (t.running) {
            return key;
        }
        if (t.ran && t.finished > ended) {
            ended = t.finished;
            best  = key;
        }
    }
    return best;
}

// --- choices kept in the game's local.ini ---------------------------------

// Each save reads and writes the whole file, so a game's saves run one after
// the other.
struct Choices
{
    std::vector<std::pair<std::string, std::string>> waiting; // key, value
    std::string saving; // the task of the last save started
    // The last value given for a key: pages show it at once, not only when it
    // is saved and read back.
    std::map<std::string, std::string> given;

    std::string* find(const std::string& key)
    {
        for (auto& w : waiting) {
            if (w.first == key) {
                return &w.second;
            }
        }
        return nullptr;
    }
};

std::map<std::string, Choices> g_choices; // by folder

void saveNext(const std::string& folder)
{
    Choices& c = g_choices[folder];
    if (c.waiting.empty() || running(c.saving)) {
        return;
    }
    const auto [key, value] = c.waiting.front();
    c.waiting.erase(c.waiting.begin());
    auto then = [folder](const Task&) {
        refreshGame(folder);
        saveNext(folder);
    };
    if (key == "dump-root") {
        // The engine looks for the exefs of the profile's version in the dump
        // folder and writes that to local.ini: the dump step's task.
        c.saving = setKey(folder, "exefs");
        startTask(c.saving, { "dump-root", folder, value }, then);
    } else {
        c.saving = setKey(folder, key);
        startTask(c.saving, { "set-local", folder, key + "=" + value }, then);
    }
}

// Saves a choice; an empty value removes it. It replaces one of the same key
// that still waits.
void setLocal(const std::string& folder, const std::string& key, const std::string& value)
{
    Choices& c = g_choices[folder];
    if (std::string* old = c.find(key)) {
        *old = value;
    } else {
        c.waiting.emplace_back(key, value);
    }
    c.given[key] = value;
    saveNext(folder);
}

// The value to show for a choice: the one given last until the state read
// after its save is there, then the saved one (also when the save failed,
// which its step says).
std::string shownChoice(const std::string& folder, const std::string& key, const std::string& saved)
{
    Choices& c    = g_choices[folder];
    const auto it = c.given.find(key);
    if (it == c.given.end()) {
        return saved;
    }
    const Task& save   = task(setKey(folder, key));
    const Task& state  = stateTask(folder);
    const bool pending = c.find(key) || save.running;
    const bool unread  = save.ok && (state.running || state.finished < save.finished);
    if (pending || unread) {
        return it->second;
    }
    c.given.erase(it);
    return saved;
}

// What a file dialog or a path field gave. Nothing (cancelled, or emptied) is
// no removal: the state is read again and the page shows the old choice.
void picked(const std::string& folder, const std::string& key, const std::string& path)
{
    if (path.empty()) {
        refreshGame(folder);
    } else {
        setLocal(folder, key, path);
    }
}

// Since protocol 1.8 the engine takes a dump's folder (base/,
// updates/<version>/) or anything in it; before, only an exefs folder.
bool dumpFolders()
{
    return protocolMinor() >= 8;
}

// The icons the app made are kept here.
std::string iconDir()
{
    return dataDir() + "/icons";
}

// A picture for the icon: made into one the title builder takes, unless it is
// one already (icon.cpp). That can take a while, so a thread does it.
void pickedIcon(const std::string& folder, const std::string& picture)
{
    if (picture.empty()) {
        refreshGame(folder);
        return;
    }
    const std::string key        = setKey(folder, "icon");
    const unsigned long long run = beginLocalTask(key, "Converting the picture…");
    if (!run) {
        return;
    }
    // It stays, if it is one made before.
    const std::string inUse = stateTask(folder).result["game"]["local"]["icon"].str();
    std::thread([=, dir = iconDir(), ffmpeg = ffmpegProgram()] {
        std::string why;
        const std::string made = icon::fileFor(picture, dir, folder, inUse, ffmpeg, why);
        brls::sync([=] {
            if (made.empty()) {
                endLocalTask(key, run, { "bad_icon", why, "" });
            } else if (endLocalTask(key, run, {})) {
                setLocal(folder, "icon", made);
            }
        });
    }).detach();
}

// --- extracting a NUP -----------------------------------------------------

// The last extraction of each game, to go on with or to send elsewhere.
struct NupRun
{
    std::string nup, parent;
};
std::map<std::string, NupRun> g_nups; // by folder

// Unpacks the profile's update into a dump folder named like the NUP, beside
// it or in `parent`. That folder becomes the game's dump.
void extractNup(const std::string& folder, const std::string& nup, const std::string& parent)
{
    g_nups[folder] = { nup, parent };
    Strings args   = { "nup", folder, nup };
    if (!parent.empty()) {
        args.push_back(parent);
    }
    startTask("nup:" + folder, args, readAgain(folder));
}

// --- what the engine says about a game ------------------------------------

// A version as people know it: by the game's own name for it if the profile
// has one (protocol 1.13), and by the number the console shows.
std::string versionLabel(const json::Value& game, long long number)
{
    const std::string digits = std::to_string(number);
    const std::string name   = game["version_names"][digits].str();
    if (name.empty()) {
        return number ? "Update " + digits : "Base game";
    }
    return "Version " + name + " (" + (number ? "update " + digits : "base game") + ")";
}

// The parts of a copy, compared with what the engine noted at the last one
// (protocol 1.2).
struct CopyState
{
    bool known   = false; // the engine keeps notes
    bool any     = false; // something was copied from here
    bool all     = false; // the card has every part as it is here
    bool starts  = false; // the card has what a first start needs
    int sendable = 0;     // parts a copy would send now, without the title
    Strings stale;        // parts to copy again, by name

    explicit CopyState(const json::Value& state)
    {
        const json::Value& parts = state["copy"]["parts"];
        known  = state.has("copy");
        all    = known && parts.size() > 0;
        starts = known;
        for (size_t i = 0; i < parts.size(); i++) {
            add(parts[i]);
        }
    }

  private:
    void add(const json::Value& part)
    {
        const std::string id = part["id"].str(), status = part["status"].str();
        const bool changed = status == "changed", removed = status == "removed";
        if (status == "copied") {
            any = true;
            return;
        }
        all = false;
        any = any || changed;
        if (id == "code" || id == "title" || id == "ini" || id == "romfs") {
            starts = false;
        }
        if (changed || removed) {
            stale.push_back(part["title"].str());
        }
        if (id != "title" && (changed || removed || status == "never")) {
            sendable++;
        }
    }
};

struct GameState
{
    std::string folder;
    const json::Value& all;
    const json::Value& game;
    const json::Value& local;
    CopyState copy;

    explicit GameState(const std::string& folder)
        : folder(folder)
        , all(stateTask(folder).result)
        , game(all["game"])
        , local(game["local"])
        , copy(all)
    {
    }

    std::string name() const { return game["name"].str(folder); }
    std::string nsp() const { return name() + ".nsp"; }

    const json::Value* step(const std::string& id) const
    {
        const json::Value& steps = all["steps"];
        for (size_t i = 0; i < steps.size(); i++) {
            if (steps[i]["id"].str() == id) {
                return &steps[i];
            }
        }
        return nullptr;
    }

    bool done(const std::string& id) const
    {
        const json::Value* s = step(id);
        return s && (*s)["status"].str() == "done";
    }

    // Some games have code modules that only a run on the console gives.
    bool modulesMissing() const { return step("modules") && !done("modules"); }

    // Protocol 1.13: the pack has every movie that needs it, or none does.
    bool moviesDone() const
    {
        const std::string status = all["movies"]["status"].str();
        return status == "complete" || status == "not_needed";
    }

    // The Console page has something to set up first.
    bool needsConsole() const { return all["copy"]["needs"].size() > 0; }

    // The version of the profile; "" if it is not known, or not yet, as the
    // dump chosen decides between several.
    std::string version() const
    {
        const bool open = game["several_versions"].truthy() && local["exefs"].str().empty();
        return open || game["version"].isNull()
                   ? ""
                   : versionLabel(game, (long long)game["version"].num());
    }
};

// Why the game's movies cannot be checked or re-encoded now, "" if they can.
std::string moviesWait(const GameState& g)
{
    if (!g.done("dump")) {
        return "Needs the dump.";
    }
    if (g.modulesMissing()) {
        return "Needs the game's modules.";
    }
    const std::string ffmpeg = doctorCheck("ffmpeg")["status"].str();
    return ffmpeg.empty() || ffmpeg == "ok" ? "" : "Needs ffmpeg with VP9 (Setup).";
}

// The movie checks started by themselves, so that each runs once. Refresh
// forgets them.
std::set<std::string> g_movieChecks;

// Lets the engine compare the movie pack with the dump if the state does not
// know how they stand. It waits for the doctor's answer: without ffmpeg a
// check would fail, and not run again.
void checkMovies(const GameState& g)
{
    const json::Value& movies = g.all["movies"];
    const std::string key     = "movies-check:" + g.folder;
    if (protocolMinor() < 13 || movies["status"].str() != "unknown" || !task("doctor").ran ||
        !moviesWait(g).empty() || running(key) || running("movies:" + g.folder)) {
        return;
    }
    // "check" stands for all a result depends on (pack, dump, RomFS, tool).
    const std::string what = joined({ g.folder, g.local["exefs"].str(),
                                      g.local["movie_pack"].str(), movies["check"].str() },
                                    "\n");
    if (g_movieChecks.insert(what).second) {
        startTask(key, { "movies-check", g.folder }, readAgain(g.folder));
    }
}

const char* const MOVIE_STEP = "Movie pack";
const char* const CLOCK_STEP = "Handheld clocks";

// The app's name for a step of the engine's.
std::string stepName(const std::string& id, const std::string& engineTitle)
{
    static const std::map<std::string, std::string> names = {
        { "dump", "Game dump" },
        { "nsp", "Title (NSP)" },
        { "modules", "Game modules" },
        { "shaders", "Shader pack" },
        { "copy", "Copy to the console" },
    };
    const auto it = names.find(id);
    return it == names.end() ? engineTitle : it->second;
}

// --- Remove… --------------------------------------------------------------

// The dialog on a game's page (protocol 1.12): parts on the console, and files
// the app made on this computer. The dump and the profile are not offered.
struct Removal
{
    struct Part
    {
        bool onCard;
        std::string id, title;
        Check* check;
    };
    std::vector<Part> parts;
    Check* everything = nullptr;
    // Read from the checks as the dialog closes: they are gone after it.
    bool uninstall = false;
    Strings cardIds, cardTitles, pcIds, pcTitles;

    void collect()
    {
        for (Strings* list : { &cardIds, &cardTitles, &pcIds, &pcTitles }) {
            list->clear();
        }
        const auto ticked = [](const Check* c) { return c->isEnabled() && c->isChecked(); };
        for (const Part& p : parts) {
            if (ticked(p.check)) {
                (p.onCard ? cardIds : pcIds).push_back(p.id);
                (p.onCard ? cardTitles : pcTitles).push_back(p.title);
            }
        }
        uninstall = ticked(everything);
        if (uninstall) {
            cardIds    = { "all" };
            cardTitles = { "every file of the game" };
        }
    }

    void start(const std::string& folder) const
    {
        removeHere(folder);
        removeFromCard(folder);
    }

  private:
    void removeHere(const std::string& folder) const
    {
        if (pcIds.empty())
            return;
        const auto over = [folder](const Task& t) {
            refreshGame(folder);
            if (t.ok)
                return;
            alert("Couldn't remove everything", errorText(t));
        };
        startTask("remove-local:" + folder, { "remove-local", folder, joined(pcIds, ",") }, over);
    }

    void removeFromCard(const std::string& folder) const
    {
        if (cardIds.empty())
            return;
        const auto over = [folder, whole = uninstall](const Task& t) {
            refreshGame(folder);
            if (whole && t.ok)
                alert("Uninstalled", "Delete the title in System Settings > Data Management.");
        };
        startTask("remove:" + folder, { "remove", folder, joined(cardIds, ",") }, over);
    }
};

// The dialog's button leads to one more question, with all that was ticked.
void askBeforeRemoving(const std::shared_ptr<Removal>& removal, const std::string& folder,
                       const std::string& name)
{
    Strings lines;
    if (!removal->cardIds.empty())
        lines.push_back("On the console: " + joined(removal->cardTitles, ", "));
    if (!removal->pcIds.empty())
        lines.push_back("On this computer: " + joined(removal->pcTitles, ", "));
    if (lines.empty()) {
        alert("Nothing removed", "Tick what should go first.");
        return;
    }
    const bool whole           = removal->uninstall;
    const std::string question = (whole ? "Uninstall " : "Remove from ") + name + "?";
    confirm(question, joined(lines, "\n"), whole ? "Uninstall" : "Remove",
            [removal, folder] { removal->start(folder); }, true);
}

// One side of the Remove dialog, under its heading.
brls::Box* removalColumn(const std::string& title, float width)
{
    auto heading = text(title, size::body, color::text2(), Face::SemiBold);
    heading->setMarginBottom(gap::xs);
    auto side = vbox();
    side->setWidth(width);
    side->addView(heading);
    return side;
}

void removalRemark(brls::Box* side, const std::string& say)
{
    auto note = caption(say);
    note->setMarginTop(gap::s);
    side->addView(note);
}

// A box to tick for one part the engine names, remembered for Removal::collect.
Check* removalPart(Removal& removal, brls::Box* side, const json::Value& part, bool onCard,
                   bool free)
{
    const std::string title = part["title"].str();
    auto box                = new Check(title, false);
    box->setEnabled(free);
    side->addView(box);
    removal.parts.push_back({ onCard, part["id"].str(), title, box });
    return box;
}

// The box for all of the game, which includes the console's parts.
void addEverything(const std::shared_ptr<Removal>& removal, brls::Box* side, bool free)
{
    auto box = new Check("Uninstall game", false, [removal](bool ticked) {
        for (auto& part : removal->parts) {
            if (part.onCard)
                part.check->setEnabled(!ticked);
        }
    });
    removal->everything = box;
    box->setEnabled(free);
    box->setMarginTop(gap::s);
    side->addView(box);
}

void openRemove(const std::string& folder)
{
    constexpr float kWidth = 250;
    const GameState g(folder);
    const std::string name  = g.name();
    const json::Value& card = g.all["remove"]["card"];
    const json::Value& here = g.all["remove"]["local"];
    const bool cardFree     = !g.needsConsole() && !cardBusy();
    // The files here stay while something makes or copies them.
    const bool hereFree = !running("nsp:" + folder) && !running("movies:" + folder) &&
                          !anyRunning("push:" + folder + ":") &&
                          g.all["job"]["state"].str() != "running";
    auto removal = std::make_shared<Removal>();

    auto console = removalColumn("On the console", kWidth);
    for (size_t i = 0; i < card.size(); i++)
        removalPart(*removal, console, card[i], true, cardFree);
    addEverything(removal, console, cardFree);
    if (!cardFree)
        removalRemark(console, g.needsConsole() ? "Needs the console connection." : "SD card busy.");

    auto computer = removalColumn("On this computer", kWidth);
    computer->setMarginLeft(gap::xl);
    for (size_t i = 0; i < here.size(); i++) {
        const json::Value& files = here[i]["paths"];
        Strings paths;
        for (size_t k = 0; k < files.size(); k++)
            paths.push_back(homeShort(files[k].str()));
        removalPart(*removal, computer, here[i], false, hereFree)->tip = joined(paths, "\n");
    }
    if (here.size() == 0)
        removalRemark(computer, "Nothing made by the app.");
    else if (!hereFree)
        removalRemark(computer, "Waits for the game's build or copy.");

    auto both = hbox();
    both->setAlignItems(brls::AlignItems::FLEX_START);
    for (brls::Box* side : { console, computer })
        both->addView(side);
    Dialog parts{ "Remove from " + name, "", "Remove",
                  [removal, folder, name] { askBeforeRemoving(removal, folder, name); } };
    parts.look    = Kind::Danger;
    parts.content = both;
    parts.width   = 2 * kWidth + 3 * gap::xl;
    parts.read    = [removal] { removal->collect(); };
    parts.open();
}


// --- drawn parts ----------------------------------------------------------

void fillCircle(NVGcontext* vg, float cx, float cy, float r, NVGcolor c)
{
    nvgBeginPath(vg);
    nvgCircle(vg, cx, cy, r);
    nvgFillColor(vg, c);
    nvgFill(vg);
}

// A drawn part that keeps one size in its row.
void keepSquare(brls::View* view, float side)
{
    view->setShrink(0);
    view->setWidth(side);
    view->setHeight(side);
}

// The small light before a game's status in the list.
class Dot : public brls::View
{
  public:
    Dot() { keepSquare(this, 8); }
    void setColor(NVGcolor c) { light = c; }
    void draw(NVGcontext* vg, float left, float top, float across, float down, brls::Style,
              brls::FrameContext*) override
    {
        const float radius = across / 2;
        fillCircle(vg, left + radius, top + down / 2, radius, a(light));
    }

  private:
    NVGcolor light{};
};


enum class Mark
{
    Done,
    Now,
    Later,
    Busy,
    Problem,
};

// The circle before a step's name. It has the step's number, or a dot for a
// step that is not counted (number 0).
class StepMarker : public brls::View
{
  public:
    explicit StepMarker(int number)
        : number(number)
    {
        keepSquare(this, 24);
    }
    void set(Mark m) { mark = m; }
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style,
              brls::FrameContext*) override
    {
        const Disc at{ x + width / 2, y + height / 2, width / 2 };
        if (mark == Mark::Busy)
            busy(vg, at);
        else if (mark == Mark::Now)
            current(vg, at);
        else if (mark == Mark::Later)
            waiting(vg, at);
        else if (mark == Mark::Done)
            sign(vg, at, glyph::TICK, color::ok());
        else
            sign(vg, at, glyph::BANG, color::bad());
    }

  private:
    // Where the circle is and how large.
    struct Disc
    {
        float cx, cy, r;
    };

    void current(NVGcontext* vg, const Disc& at)
    {
        fillCircle(vg, at.cx, at.cy, at.r, a(color::text()));
        count(vg, at, color::window());
    }
    void waiting(NVGcontext* vg, const Disc& at)
    {
        ring(vg, at, at.r - 0.75f, 1.5f);
        count(vg, at, color::text3());
    }
    void busy(NVGcontext* vg, const Disc& at)
    {
        const float inner = at.r - 1;
        ring(vg, at, inner, 2);
        // A piece of the ring goes round once in 1.2 s.
        const double turn = std::fmod(brls::getCPUTimeUsec() / 1e6, 1.2) / 1.2;
        const float from  = (float)(turn * 2 * NVG_PI);
        nvgBeginPath(vg);
        nvgArc(vg, at.cx, at.cy, inner, from, from + NVG_PI * 0.6f, NVG_CW);
        nvgLineCap(vg, NVG_ROUND);
        stroke(vg, 2, color::accent());
        count(vg, at, color::text2());
        brls::Application::setActiveEvent(true); // keep drawing
    }
    // The grey circle's line.
    void ring(NVGcontext* vg, const Disc& at, float radius, float thick)
    {
        nvgBeginPath(vg);
        nvgCircle(vg, at.cx, at.cy, radius);
        stroke(vg, thick, color::line());
    }
    void stroke(NVGcontext* vg, float width, NVGcolor c)
    {
        nvgStrokeColor(vg, a(c));
        nvgStrokeWidth(vg, width);
        nvgStroke(vg);
    }
    // A finished or failed step: a sign on a pale disc.
    void sign(NVGcontext* vg, const Disc& at, uint32_t glyph, NVGcolor c)
    {
        fillCircle(vg, at.cx, at.cy, at.r, a(color::alpha(c, 0.16f)));
        drawGlyph(vg, glyph, at.cx, at.cy, 16, a(c));
    }
    void count(NVGcontext* vg, const Disc& at, NVGcolor c)
    {
        if (number <= 0) {
            fillCircle(vg, at.cx, at.cy, 3, a(c));
            return;
        }
        nvgFontFaceId(vg, fontId(Face::SemiBold));
        nvgFontSize(vg, 12);
        nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
        nvgFillColor(vg, a(c));
        nvgText(vg, at.cx, at.cy + 0.5f, std::to_string(number).c_str(), nullptr);
    }

    int number;
    Mark mark = Mark::Later;
};


// The panel around the steps, with a line from each step's circle to the next.
class StepsPanel : public brls::Box
{
  public:
    StepsPanel()
        : Box(brls::Axis::COLUMN)
    {
        setBackgroundColor(color::panel());
        setBorderColor(color::line());
        setBorderThickness(1);
        setCornerRadius(RADIUS);
        setPadding(gap::s, gap::s, gap::s, gap::s);
        setMaxWidth(PAGE_WIDTH);
    }
    void addMarker(StepMarker* m) { markers.push_back(m); }
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override
    {
        for (size_t i = 1; i < markers.size(); i++) {
            const brls::Rect upper = markers[i - 1]->getFrame(), lower = markers[i]->getFrame();
            const float top = upper.getMaxY() + 4, bottom = lower.getMinY() - 4;
            nvgBeginPath(vg);
            nvgRect(vg, upper.getMidX() - 1, top, 2, bottom - top);
            nvgFillColor(vg, a(color::line()));
            nvgFill(vg);
        }
        Box::draw(vg, x, y, width, height, style, ctx);
    }

  private:
    std::vector<StepMarker*> markers;
};

// A game's steps in the list: a bar for each.
class StepTrack : public brls::View
{
  public:
    StepTrack()
    {
        setWidth(6 * PITCH);
        setHeight(LINE_HEIGHT);
        setShrink(0);
    }
    std::vector<NVGcolor> bars;
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style,
              brls::FrameContext*) override
    {
        const float top = y + std::floor((height - THICK) / 2);
        for (const NVGcolor& bar : bars) {
            nvgBeginPath(vg);
            nvgRoundedRect(vg, x, top, BAR, THICK, THICK / 2);
            nvgFillColor(vg, a(bar));
            nvgFill(vg);
            x += PITCH;
        }
    }

  private:
    static constexpr float BAR = 18, PITCH = BAR + 4, THICK = 6;
};

// An image of the home-screen icon that follows the file it shows. Without a
// file it is not visible but keeps its place, so nothing beside it moves.
class IconImage : public brls::Image
{
  public:
    explicit IconImage(float side)
    {
        setPositionType(brls::PositionType::ABSOLUTE);
        setWidth(side);
        setHeight(side);
        setCornerRadius(CONTROL_RADIUS);
        setVisibility(Visibility::INVISIBLE);
    }

    // Reads the file again only if its path, size or time is another.
    void showFile(const std::string& path)
    {
        const auto file         = std::filesystem::u8path(path); // names are UTF-8 on Windows too
        const std::string stamp = path.empty() ? "" : stampOf(path, file);
        if (stamp != shown) {
            shown = stamp;
            if (stamp.empty()) {
                clear();
            } else {
                std::ifstream in(file, std::ios::binary);
                const std::vector<unsigned char> data{ std::istreambuf_iterator<char>(in),
                                                       std::istreambuf_iterator<char>() };
                setImageFromMem(data.data(), (int)data.size());
            }
        }
        setVisibility(stamp.empty() ? Visibility::INVISIBLE : Visibility::VISIBLE);
    }

  private:
    static std::string stampOf(const std::string& path, const std::filesystem::path& file)
    {
        std::error_code noSize, noTime;
        const auto size = std::filesystem::file_size(file, noSize);
        const auto time = std::filesystem::last_write_time(file, noTime);
        if (noSize || noTime) {
            return "";
        }
        return path + ":" + std::to_string(size) + ":" +
               std::to_string((long long)time.time_since_epoch().count());
    }

    std::string shown;
};

// A line in a step: a mark, a text, and at the right a state and maybe a button
// with a Stop that takes its place.
class ListLine
{
  public:
    explicit ListLine(const std::string& say)
    {
        box  = hbox();
        mark = new Icon(glyph::TODO, 18, color::text3());
        box->setAlignItems(brls::AlignItems::FLEX_START);
        box->setMarginTop(gap::s);
        mark->setMarginTop(1);
        box->addView(mark);
        label = text(say, size::body, color::text());
        label->setMarginLeft(gap::s);
        label->setGrow(1);
        label->setShrink(1);
        box->addView(label);
        state = text("", 13, color::text3());
        state->setMarginLeft(gap::l);
        state->setShrink(0);
        state->setVisibility(Visibility::GONE);
        box->addView(state);
    }

    void addButton(Button* action, Button* stopIt)
    {
        button = action;
        stop   = stopIt;
        for (Button* b : { button, stop }) {
            b->setMarginLeft(gap::l);
            box->addView(b);
        }
        stop->setVisibility(Visibility::GONE);
    }

    // As tall as a line with a button.
    void setTall()
    {
        box->setMinHeight(CONTROL_HEIGHT);
        box->setAlignItems(brls::AlignItems::CENTER);
        mark->setMarginTop(0);
    }

    // borealis does not lay out an empty label well: it is hidden.
    void setState(const std::string& say, NVGcolor c)
    {
        state->setText(say);
        state->setTextColor(c);
        showIf(state, !say.empty());
    }

    void setMark(Mark m)
    {
        const bool done = m == Mark::Done, now = m == Mark::Now;
        mark->setIcon(done ? glyph::CHECK : now ? glyph::NEXT : glyph::TODO,
                      done ? color::ok() : now ? color::accent() : color::text3());
        label->setTextColor(done || now ? color::text() : color::text2());
    }

    brls::Box* box;
    Icon* mark;
    Text* label;
    Text* state;
    Button* button = nullptr;
    Button* stop   = nullptr;
};

// --- a step ---------------------------------------------------------------

// The state of the task a step shows.
struct Run
{
    std::string key;
    const Task& task;
    bool busy;    // runs, and the step shows it
    bool ended;   // ended well
    bool stopped; // was stopped here: no failure
    bool failed;

    bool is(const char* kind) const { return startsWith(key, kind); }
};

// What a step makes of the game's state.
struct Look
{
    bool isNow         = false; // the step to do next
    bool done          = false;
    bool blocked       = false; // Setup (or the console connection) comes first
    bool rebuildWaits  = false; // done, but its tools are gone since
    bool ready         = false; // not next, but it could run
    std::string detail;         // the text under its name
    std::string note;           // the status line, unless there is progress
    NVGcolor noteColor = color::ok();
    std::string waits;          // in the status line while there is no note
    std::string warning;        // after the progress
    std::string folder;         // for Show in folder
    int main = 0;               // the action to do now, -1: none of the row's
    std::vector<bool> want;     // the actions to show
};

// A step of a game's page. The page has one primary button, on the step to do
// next.
class GameStep
{
  public:
    const std::string id;

    virtual ~GameStep() = default;

    void build(StepsPanel* panel, int number, const std::string& name)
    {
        auto head = hbox();
        head->setHeight(48);
        head->setPadding(0, gap::m, 0, gap::s);
        marker = new StepMarker(number);
        title  = text(name, size::lead, color::text(), Face::SemiBold);
        title->setMarginLeft(gap::m);
        title->setShrink(1);
        head->addView(marker);
        head->addView(title);
        panel->addView(head);
        panel->addMarker(marker);

        auto row      = new brls::Box(brls::Axis::ROW);
        auto railRoom = new brls::Box();
        row->setAlignItems(brls::AlignItems::STRETCH);
        railRoom->setWidth(24);
        railRoom->setMarginLeft(gap::s);
        railRoom->setShrink(0);
        row->addView(railRoom);
        content = vbox();
        content->setGrow(1);
        content->setShrink(1);
        content->setMinWidth(0);
        content->setMarginLeft(gap::m);
        content->setPadding(0, gap::m, 0, 0);
        row->addView(content);

        top = new brls::Box(brls::Axis::ROW);
        top->setAlignItems(brls::AlignItems::FLEX_START);
        detail = o2n::desk::body("");
        detail->setGrow(1);
        detail->setShrink(1);
        top->addView(detail);
        content->addView(top);
        addContent();

        // The buttons are of one width, on a grid that keeps its room, so
        // that no button moves when another comes or goes. The first place is
        // for the main action, or in its stead Stop or the way to Setup.
        buttonRow = new ButtonRow(cells());
        buttonRow->setMarginTop(gap::m);
        stop = stopButton();
        stop->setVisibility(Visibility::GONE);
        buttonRow->add(stop);
        const Screen screen = setupScreen();
        setup = button(screen == Screen::Console ? "Open Console" : "Open Setup", Kind::Secondary,
                       [screen] { goTo(screen); });
        buttonRow->add(setup);
        addActions();
        show = button(showLabel(), Kind::Secondary, [path = showPath] { openFolder(*path); });
        buttonRow->add(show);
        content->addView(buttonRow);

        // Two lines that are always there, for progress and results. A
        // failure is below them and moves only the steps after this one.
        status = new StatusLine(2);
        status->setMarginTop(gap::s);
        content->addView(status);
        problem = new Problem();
        problem->setMarginTop(gap::s);
        problem->setMarginBottom(gap::l);
        content->addView(problem);
        panel->addView(row);
    }

    void fill(const GameState& g, bool isNow)
    {
        const std::string key = shownTask(g);
        const Task& t         = o2n::gui::task(key);
        const bool shown      = showsTask(g, key);
        const bool busy       = t.running && showsWork() && shown;
        const bool over       = t.ran && !busy && shown;
        const bool stopped    = over && !t.ok && t.trouble.code == "stopped";
        // "job_stopped": the shader step says that itself.
        const Run run{ key,     t,
                       busy,    over && t.ok,
                       stopped, over && !t.ok && !stopped && t.trouble.code != "job_stopped" };

        Look l;
        l.isNow = isNow;
        l.want.assign(actions.size(), true);
        look(g, run, l);
        fillTexts(run, l);
        fillButtons(run, l);
        *stopKey = key;
    }

  protected:
    GameStep(std::string id, std::string folder)
        : id(std::move(id))
        , folder(std::move(folder))
    {
    }

    virtual void look(const GameState& g, const Run& run, Look& l) = 0;
    virtual void addContent() {}
    virtual void addActions() {}
    virtual int cells() const { return 2; } // places kept in the button row
    virtual Screen setupScreen() const { return Screen::Setup; }
    virtual const char* showLabel() const { return "Show in folder"; }
    // The task whose progress and result the step shows: the one its buttons
    // start, or another that has to do with it.
    virtual std::string shownTask(const GameState&) const { return ownTask; }
    virtual bool showsTask(const GameState&, const std::string&) const { return true; }
    virtual bool showsWork() const { return true; }
    virtual bool stopping() const { return false; }
    // Buttons outside the row, for a step that has some.
    virtual bool rowGives(const Look&) const { return false; }
    virtual void placeButtons(const Run&, bool canStop, bool rowGone) {}
    virtual void moveFocus(brls::View* focus, brls::View* first, bool rowGone) {}

    Button* addAction(const std::string& label, Kind kind, std::function<void()> f)
    {
        actions.push_back(button(label, kind, std::move(f)));
        buttonRow->add(actions.back());
        return actions.back();
    }

    // Stops what the step shows then. A shader build runs on its own: the
    // engine is asked to stop it.
    Button* stopButton() const
    {
        return button("Stop", Kind::Danger, [key = stopKey, folder = folder] {
            if (startsWith(*key, "watch:")) {
                startTask("stop:" + folder, { "job-stop", folder });
            } else {
                stopTask(*key);
            }
        });
    }

    // A task that runs, or failed after the step's own task last ended.
    bool speaksFirst(const std::string& key) const
    {
        const Task& t = o2n::gui::task(key);
        return t.running ||
               (t.ran && !t.ok && t.finished > o2n::gui::task(ownTask).finished);
    }

    // The save of a path chosen on this step, while it runs or if the engine
    // refused the path; "" otherwise, and while the step's own task runs.
    std::string choiceTask(const char* what) const
    {
        const std::string key = setKey(folder, what);
        return !running(ownTask) && speaksFirst(key) ? key : "";
    }

    // The keyboard's focus was on a button that is gone: to the one there now.
    static void refocus(brls::View* focus, brls::View* gone, brls::View* to)
    {
        if (focus == gone && to && gone->getVisibility() == Visibility::GONE && visible(to)) {
            brls::Application::giveFocus(to);
        }
    }

    const std::string folder;
    std::string ownTask;  // what its buttons start
    std::string busyText; // progress as long as the engine sends none
    brls::Box* content = nullptr;
    brls::Box* top     = nullptr; // around the detail
    Text* detail       = nullptr;
    ButtonRow* buttonRow = nullptr;
    std::vector<Button*> actions;

  private:
    void fillTexts(const Run& run, Look& l)
    {
        marker->set(run.busy     ? Mark::Busy
                    : run.failed ? Mark::Problem
                    : l.done     ? Mark::Done
                    : l.isNow    ? Mark::Now
                                 : Mark::Later);
        title->setTextColor(l.done || l.isNow || l.ready ? color::text() : color::text2());
        detail->setText(l.detail);
        showIf(detail, !l.detail.empty());
        // An old failure stays until the new run ends, or the steps below
        // would jump.
        if (!run.busy) {
            problem->set(run.failed ? &run.task : nullptr);
        }
        if (run.stopped && l.note.empty()) {
            l.note      = "Stopped.";
            l.noteColor = color::text2();
        }
        if (!l.note.empty()) {
            status->setText(l.note, l.noteColor);
        } else if (run.busy) {
            const bool silent = run.task.text.empty() && run.task.total <= 0;
            status->setProgress(progressFraction(run.task),
                                (silent && !busyText.empty() ? busyText : progressText(run.task)) +
                                    l.warning);
        } else {
            status->setText(l.waits, l.waits.empty() ? l.noteColor : color::text2());
        }
    }

    void fillButtons(const Run& run, Look& l)
    {
        const int primary = l.isNow && !l.done && !l.blocked ? l.main : -1;
        for (size_t i = 0; i < actions.size(); i++) {
            actions[i]->setKind((int)i == primary ? Kind::Primary : Kind::Secondary);
            if (run.busy) {
                enable(actions[i], false);
            }
        }
        setup->setKind(l.isNow && l.blocked ? Kind::Primary : Kind::Secondary);
        *showPath = l.folder;
        showIf(show, !l.folder.empty());

        // A save cannot be stopped, nor the start of a shader build: only the
        // starter would stop, not the build.
        const bool canStop = run.busy && !run.is("set:") && !run.is("shaders:");
        const bool rowGone = rowGives(l);
        const bool stops   = canStop && !rowGone;
        showIf(stop, stops);
        showIf(setup, l.blocked && !stops);
        if ((l.blocked || stops) && !rowGone) {
            // The first action that would show gives them its place.
            const auto taken = std::find(l.want.begin(), l.want.end(), true);
            if (taken != l.want.end()) {
                *taken = false;
            }
        }
        for (size_t i = 0; i < actions.size(); i++) {
            showIf(actions[i], l.want[i]);
        }
        placeButtons(run, canStop, rowGone);

        Pressable* now = nullptr;
        for (auto* v : buttonRow->getChildren()) {
            if (visible(v)) {
                now = dynamic_cast<Pressable*>(v);
                break;
            }
        }
        if (now && now != first) {
            // A click meant for the button before is not one for this.
            if (first) {
                now->hold(SETTLE_SECONDS);
            }
            first = now;
        }
        brls::View* focus = brls::Application::getCurrentFocus();
        for (auto* v : buttonRow->getChildren()) {
            refocus(focus, v, now);
        }
        moveFocus(focus, now, rowGone);

        const bool ending = stopping();
        enable(stop, !ending);
        stop->setLabel(ending ? "Stopping…" : "Stop");
        showIf(buttonRow, cells() > 0 && !rowGone);
    }

    StepMarker* marker = nullptr;
    Text* title        = nullptr;
    StatusLine* status = nullptr;
    Problem* problem   = nullptr;
    Button* stop       = nullptr;
    Button* setup      = nullptr;
    Button* show       = nullptr;
    Pressable* first   = nullptr; // the button in the first place
    // For the buttons, which outlive a fill: the task to stop, the path to show.
    std::shared_ptr<std::string> stopKey  = std::make_shared<std::string>();
    std::shared_ptr<std::string> showPath = std::make_shared<std::string>();
};

// A step the engine knows. One of a kind this app does not know has its text
// and no actions.
class EngineStep : public GameStep
{
  public:
    EngineStep(const std::string& id, const std::string& folder)
        : GameStep(id, folder)
    {
    }

  protected:
    void look(const GameState& g, const Run& run, Look& l) override
    {
        const json::Value* step = g.step(id);
        if (!step) {
            return;
        }
        const json::Value& needs = (*step)["needs"];
        const std::string status = (*step)["status"].str();
        l.done         = status == "done";
        l.blocked      = status == "blocked";
        l.rebuildWaits = l.done && needs.size() > 0;
        l.detail       = tidy((*step)["detail"].str());
        lookAt(*step, g, run, l);
        if (l.blocked || l.rebuildWaits) {
            Strings names;
            for (size_t i = 0; i < needs.size(); i++) {
                names.push_back(needs[i].str());
            }
            const std::string list = joined(names, ", ");
            l.detail += l.rebuildWaits ? "\nNeeds " + list + " (Setup)."
                                       : "\nNeeds from Setup first: " + list + ".";
        }
    }

    virtual void lookAt(const json::Value& step, const GameState& g, const Run& run, Look& l) {}
};

// The game dump: its folder, or a NUP to extract one from.
class DumpStep : public EngineStep
{
  public:
    explicit DumpStep(const std::string& folder)
        : EngineStep("dump", folder)
    {
        ownTask  = setKey(folder, "exefs");
        busyText = "Checking the dump…";
    }

  protected:
    int cells() const override { return nups ? 3 : 1; }

    std::string shownTask(const GameState&) const override
    {
        return latest({ ownTask, "nup:" + folder });
    }

    void addContent() override
    {
        dump = new PathField(
            dumpFolders() ? "Your dump's folder" : "The exefs folder of your dump",
            [folder = folder](PathField::Take take) {
                const json::Value& game = stateTask(folder).result["game"];
                const std::string root  = game["dump_root"].str();
                pick(Pick::Folder, dumpFolders() ? "Your dump's folder" : "Your dump's exefs folder",
                     root.empty() ? game["local"]["exefs"].str() : root, take);
            },
            [folder = folder](const std::string& path) {
                picked(folder, dumpFolders() ? "dump-root" : "exefs", path);
            });
        dump->setMarginTop(gap::m);
        content->addView(dump);
        versions = hbox();
        versions->setAlignSelf(brls::AlignSelf::FLEX_START);
        versions->setMarginTop(gap::s);
        versions->setVisibility(Visibility::GONE);
        content->addView(versions);
    }

    void addActions() override
    {
        if (!nups) {
            return;
        }
        addAction("Extract a NUP…", Kind::Secondary, [folder = folder] {
            const std::string last  = g_nups[folder].nup;
            const std::string exefs = stateTask(folder).result["game"]["local"]["exefs"].str();
            const auto extract = [folder](const std::string& nup) {
                if (!nup.empty()) {
                    extractNup(folder, nup, "");
                }
            };
            pick(Pick::File, "Your dump's NUP file", dirName(last.empty() ? exefs : last), extract,
                 { "NUP file", "*.nup" });
        });
        // Goes on after a stop. After a failure to write, another folder.
        addAction("Extract to…", Kind::Secondary, [folder = folder] {
            const NupRun last = g_nups[folder];
            const Task& t     = task("nup:" + folder);
            if (last.nup.empty()) {
                return;
            }
            if (t.ran && !t.ok && !t.running && t.trouble.code == "stopped") {
                extractNup(folder, last.nup, last.parent);
                return;
            }
            pick(Pick::Folder, "Where to extract the NUP", dirName(last.nup),
                 [folder, nup = last.nup](const std::string& parent) {
                     if (!parent.empty()) {
                         extractNup(folder, nup, parent);
                     }
                 });
        });
    }

    void lookAt(const json::Value&, const GameState& g, const Run& run, Look& l) override
    {
        std::string exefs = g.local["exefs"].str();
        std::string root  = g.game["dump_root"].str();
        // An extraction gives the dump before the state is read again.
        const Task& nup = task("nup:" + folder);
        if (nup.ran && nup.ok && nup.finished > stateTask(folder).finished &&
            nup.result.has("exefs")) {
            exefs = nup.result["exefs"].str();
            root  = nup.result["root"].str();
        }
        if (!dumpFolders()) {
            root.clear();
        }
        // With several versions the dump decides which one is made: it stays
        // while work reads it, so that all of that is of one version.
        const bool held = g.game["several_versions"].truthy() && dumpInUse(folder);
        const bool free = !held && !run.busy;
        dump->field->setText(root.empty() ? exefs : root);
        dump->field->setEnabled(!held);
        enable(dump->browse, free);
        // Browse is this step's main action, a NUP the other way.
        dump->browse->setKind(l.isNow && !l.done ? Kind::Primary : Kind::Secondary);
        l.main = -1;
        fillVersions(g, exefs, free);
        if (l.done) {
            l.detail = root.empty() ? "The exefs folder of your dump; its romfs folder is next to it."
                                    : which(g, exefs) + " from your dump's folder.";
            l.folder = root.empty() ? dirName(exefs) : root;
        }
        if (nups) {
            lookAtNup(run, free, l);
        }
    }

  private:
    void lookAtNup(const Run& run, bool free, Look& l)
    {
        const std::string& code = run.task.trouble.code;
        const bool nup    = run.is("nup:");
        const bool again  = nup && !g_nups[folder].nup.empty();
        const bool goOn   = again && run.stopped;
        const bool toMove = again && run.failed &&
                            (code == "no_room" || code == "exists" || code == "no_write" ||
                             code == "io");
        enable(actions[0], free);
        enable(actions[1], free);
        actions[1]->setLabel(goOn ? "Continue" : "Extract to…");
        l.want[1] = goOn || toMove;
        if (nup && run.ended) {
            l.note = "Extracted.";
        }
    }

    // The version of an exefs in a dump folder: base/exefs or
    // updates/<version>/exefs.
    static std::string which(const GameState& g, const std::string& exefs)
    {
        const std::string name = splitPath(dirName(exefs)).second;
        if (name == "base") {
            // Its number, if the choices have it: an update can be merged into it.
            const json::Value& found = g.all["dump_choices"];
            for (size_t i = 0; i < found.size(); i++) {
                if (found[i]["exefs"].str() == exefs) {
                    return versionLabel(g.game, (long long)found[i]["version"].num());
                }
            }
            return "The base game";
        }
        const bool number = !name.empty() && name.size() <= 18 &&
                            name.find_first_not_of("0123456789") == std::string::npos;
        return number ? versionLabel(g.game, std::stoll(name)) : "Update " + name;
    }

    // The versions the dump folder has, if the profile takes several and
    // there are at least two.
    void fillVersions(const GameState& g, const std::string& exefs, bool free)
    {
        const json::Value& found = g.all["dump_choices"];
        showIf(versions, found.size() >= 2);
        if (found.size() < 2) {
            return;
        }
        Strings names, paths;
        for (size_t i = 0; i < found.size(); i++) {
            names.push_back(versionLabel(g.game, (long long)found[i]["version"].num()));
            paths.push_back(found[i]["exefs"].str());
        }
        if (!choice || paths != choicePaths) {
            clear(versions);
            choice = new Segmented(names, -1, [folder = folder, paths](int i) {
                setLocal(folder, "exefs", paths[i]);
            });
            versions->addView(choice);
            choicePaths = paths;
        }
        const auto at = std::find(paths.begin(), paths.end(), shownChoice(folder, "exefs", exefs));
        choice->setChosen(at == paths.end() ? -1 : (int)(at - paths.begin()));
        choice->setEnabled(free);
    }

    const bool nups = protocolMinor() >= 7;
    PathField* dump = nullptr;
    brls::Box* versions = nullptr;
    Segmented* choice   = nullptr;
    Strings choicePaths;
};

// The last step of a game: everything to the SD card.
//
// The first start of a game with modules shows its copy on the modules step.
// Which step's button started a game's last copy is kept here, also while the
// page is not shown.
std::map<std::string, std::string> g_copyFrom; // by folder

bool copyOnModules(const GameState& g)
{
    const std::string& from = g_copyFrom[g.folder];
    return from.empty() ? g.modulesMissing() : from == "modules";
}

// The result of a copy, with what is to do on the console.
std::string copiedText(const GameState& g, const std::string& key)
{
    const json::Value& result = task(key).result;
    if (result.has("pushed") && result["pushed"].size() == 0) {
        return "Nothing to copy.";
    }
    // The last copy of "everything" is the data; the title was in the one
    // before it.
    const CopyKeys keys(g.folder);
    const json::Value* before = key == keys.data ? &task(keys.game).result : nullptr;
    const auto said = [&](const char* what) {
        return result[what].truthy() || (before && (*before)[what].truthy());
    };
    std::string text = "Copied.";
    if (said("reinstall")) {
        text += " Install " + g.nsp() + (said("first_title") ? "" : " again") +
                " on the console (from /switch/pkp2nx/install; /switch/ounce2nx/install on older "
                "setups).";
    }
    if (said("icon_changed")) {
        text += " Icon changed: empty the icon cache (settings app, System), then restart the "
                "console.";
    }
    return text;
}

// The game's modules. The console writes them when the game first runs, so
// until then this step has three lines: copy, start there, fetch.
class ModulesStep : public EngineStep
{
  public:
    explicit ModulesStep(const std::string& folder)
        : EngineStep("modules", folder)
    {
        ownTask  = modulesKey(folder);
        busyText = "Fetching the modules…";
    }

  protected:
    std::string shownTask(const GameState& g) const override
    {
        Strings keys = { ownTask };
        if (copyOnModules(g)) {
            for (const auto& key : CopyKeys(folder).ofCopySteps()) {
                keys.push_back(key);
            }
        }
        return latest(keys);
    }

    void addContent() override
    {
        lines.assign({ ListLine(" "), ListLine(" "), ListLine(" ") });
        copyLine().addButton(button("Copy to the console", Kind::Secondary,
                                    [folder = folder] { firstCopy(folder); }),
                             stopButton());
        fetchLine().addButton(button("Fetch the modules", Kind::Secondary,
                                     [folder = folder] { fetchModules(folder); }),
                              stopButton());
        for (auto& line : lines) {
            line.setTall();
            content->addView(line.box);
        }
        copyLine().box->setMarginTop(gap::m);
    }

    void addActions() override
    {
        addAction("Fetch again", Kind::Secondary, [folder = folder] { fetchModules(folder); });
    }

    void lookAt(const json::Value& step, const GameState& g, const Run& run, Look& l) override
    {
        const bool noConsole = g.needsConsole(), card = cardBusy();
        for (auto& line : lines) {
            showIf(line.box, !l.done);
        }
        l.main    = -1;
        l.want[0] = l.done;
        enable(actions[0], !card && !noConsole);
        if (l.done) {
            l.folder = step["detail"].str();
            if (noConsole) {
                l.detail += "\nNeeds the console connection.";
            }
        } else {
            fillLines(g, run, l.isNow, noConsole, card);
        }
        if (run.ended && run.key == ownTask) {
            const long long n = (long long)run.task.result["count"].num();
            l.note = "Fetched " + std::to_string(n) + (n == 1 ? " module." : " modules.");
        } else if (run.ended) {
            l.note = copiedText(g, run.key);
        }
    }

    // The lines have the buttons until the modules are there.
    bool rowGives(const Look& l) const override { return !l.done; }

    void placeButtons(const Run& run, bool canStop, bool rowGone) override
    {
        if (!rowGone) {
            return;
        }
        const bool copying = canStop && run.is("push:"), fetching = canStop && run.is("pull:");
        showIf(fetchLine().button, !fetching); // the copy's: fillLines
        swapStop(copyLine(), copying);
        swapStop(fetchLine(), fetching);
    }

    void moveFocus(brls::View* focus, brls::View* first, bool rowGone) override
    {
        for (ListLine* line : { &copyLine(), &fetchLine() }) {
            // A copy's button may stay away after it: the fetch is next then.
            brls::View* back = visible(line->button) ? line->button : fetchLine().button;
            refocus(focus, line->button, rowGone ? line->stop : first);
            refocus(focus, line->stop, rowGone ? back : first);
        }
    }

  private:
    ListLine& copyLine() { return lines[0]; }
    ListLine& startLine() { return lines[1]; }
    ListLine& fetchLine() { return lines[2]; }

    static void firstCopy(const std::string& folder)
    {
        const GameState g(folder);
        if (g.needsConsole()) {
            goTo(Screen::Console);
            return;
        }
        g_copyFrom[folder] = "modules";
        if (g.copy.known) {
            copyChanged(folder);
        } else {
            copyAll(folder);
        }
    }

    static void swapStop(ListLine& line, bool stops)
    {
        const bool was = visible(line.stop);
        showIf(line.stop, stops);
        if (stops != was) {
            (stops ? line.stop : line.button)->hold(SETTLE_SECONDS);
        }
    }

    void fillLines(const GameState& g, const Run& run, bool isNow, bool noConsole, bool card)
    {
        const CopyState& copy = g.copy;
        const bool copied     = copy.starts;
        const bool canCopy    = g.done("nsp") && g.done("dump");
        copyLine().label->setText("Copy the game to the console.");
        startLine().label->setText("On the console: install " + g.nsp() +
                                   " (/switch/pkp2nx/install; /switch/ounce2nx/install on older "
                                   "setups), start the game, wait a minute.");
        fetchLine().label->setText("Fetch the modules the game saved.");
        copyLine().setMark(copied ? Mark::Done : isNow ? Mark::Now : Mark::Later);
        startLine().setMark(copied && isNow ? Mark::Now : Mark::Later);
        fetchLine().setMark(Mark::Later);

        std::string say;
        if (copied) {
            say = "Copied" + sizeText(g);
        } else if (!canCopy) {
            say = "After the dump and the title";
        } else if (noConsole) {
            say = "Set up the connection first";
        } else if (!copy.stale.empty()) {
            say = "Changed since the copy";
        }
        copyLine().setState(say, copied ? color::ok() : color::text3());

        Button* send = copyLine().button;
        send->setLabel(noConsole ? "Open Console" : copied ? "Copy again" : "Copy to the console");
        send->setKind(isNow && !copied && canCopy ? Kind::Primary : Kind::Secondary);
        enable(send, canCopy && (noConsole || (!card && !run.busy)));
        // Its Stop takes its place while the copy runs. With nothing to copy
        // it is not visible, but the place stays.
        const bool copying = run.busy && run.is("push:");
        const bool useful  = !copied || !copy.stale.empty() || !copy.known;
        send->setVisibility(copying  ? Visibility::GONE
                            : useful ? Visibility::VISIBLE
                                     : Visibility::INVISIBLE);

        Button* fetch = fetchLine().button;
        fetch->setKind(isNow && copied ? Kind::Primary : Kind::Secondary);
        enable(fetch, !card && !noConsole && !run.busy && g.done("dump"));
    }

    // How much of the card the copies take: the HOME menu shows only the
    // title's few MB.
    static std::string sizeText(const GameState& g)
    {
        const json::Value& bytes = g.all["copy"]["bytes"]; // the size, is it exact
        if (bytes.size() != 2 || bytes[0].num() <= 0) {
            return "";
        }
        return (bytes[1].truthy() ? ", " : ", about ") + consoleSize(bytes[0].num()) +
               " on the console";
    }

    std::vector<ListLine> lines;
};

// The shader pack, built by a job of its own that goes on without the app.
class ShaderStep : public EngineStep
{
  public:
    explicit ShaderStep(const std::string& folder)
        : EngineStep("shaders", folder)
    {
        ownTask  = "watch:" + folder;
        busyText = "Building…";
    }

  protected:
    int cells() const override { return 4; }
    const char* showLabel() const override { return "Show the work folder"; }
    bool stopping() const override { return running("stop:" + folder); }

    std::string shownTask(const GameState&) const override
    {
        const std::string choice = choiceTask("shader_pack"), start = "shaders:" + folder;
        return !choice.empty() ? choice : speaksFirst(start) ? start : ownTask;
    }

    void addActions() override
    {
        addAction("Build the pack", Kind::Primary, [folder = folder] { buildShaders(folder); });
        addAction("Choose a pack…", Kind::Secondary, [folder = folder] {
            const GameState g(folder);
            const std::string pack = g.local["shader_pack"].str();
            pick(Pick::File, "The game's shader pack", pack.empty() ? g.all["work"].str() : pack,
                 [folder](const std::string& path) { picked(folder, "shader_pack", path); },
                 { "Shader pack", "*.pack" });
        });
        // A build needs a drive with much room.
        workFolder = button("Change the work folder…", Kind::Secondary, [folder = folder] {
            // The folder of all games: "work" is this game's own, deeper in it.
            pick(Pick::Folder, "Where shader packs are built",
                 stateTask(folder).result["work_root"].str(),
                 [folder](const std::string& path) {
                     if (path.empty()) {
                         return;
                     }
                     settings().work = path;
                     saveSettings();
                     refreshDoctor();
                     refreshGame(folder);
                 });
        });
        buttonRow->add(workFolder);
    }

    // What holds for a moment only goes to the status line, not to the text:
    // more lines there would move the steps below during a build.
    void lookAt(const json::Value& step, const GameState& g, const Run& run, Look& l) override
    {
        const json::Value& job  = g.all["job"];
        const std::string state = job["state"].str(), work = tidy(g.all["work"].str());
        const bool noModules    = step["waits"].size() > 0;
        actions[0]->setLabel(state == "stopped" || state == "failed" ? "Continue"
                             : l.done                                ? "Build again"
                                                                     : "Build the pack");
        enable(actions[0], !run.busy && !l.blocked && !l.rebuildWaits && !noModules);
        enable(actions[1], !run.busy); // a finished pack needs no tools
        enable(workFolder, !run.busy);
        if (noModules) {
            l.main = -1;
            if (!l.done) {
                l.detail += "\nNeeds the game's modules.";
            }
        }
        if (!state.empty()) {
            l.folder = g.all["work"].str();
        }
        if (!run.busy && state == "stopped") {
            l.waits = "Stopped.";
        } else if (!run.busy && state == "failed" && !task(ownTask).ran) {
            l.detail += "\nThe last build stopped: " + tidy(job["error"].str());
        }
        if (job["skipped"].num() > 0) {
            l.detail += "\n" + std::to_string((long long)job["skipped"].num()) +
                        " skipped while finding shaders (" + work + "/extract/summary.txt).";
        }
        l.detail += "\nWork folder: " + work;
        // A pack goes to the work folder too, unless Setup has an output
        // folder.
        const std::string target = g.all["pack_target"].str();
        if (!target.empty() && tidy(dirName(target)) != work &&
            tidy(target) != tidy(g.local["shader_pack"].str())) {
            l.detail += "\nA new pack is written to " + tidy(target) + ".";
        }
        const int lost = (int)step["failed"].num();
        if (l.done && lost > 0 && !run.busy) {
            l.detail += "\n" + std::to_string(lost) + (lost == 1 ? " shader" : " shaders") +
                        " failed (" + work + "/build/failed.txt).";
        }
        if (run.busy) {
            lookAtBuild(l);
        }
    }

  private:
    void lookAtBuild(Look& l) const
    {
        const Task& start = task("shaders:" + folder);
        if (start.ok && start.result["low_space"].truthy()) {
            l.warning += " Little free space.";
        }
        if (start.ok && start.result["low_memory"].truthy()) {
            l.warning += " Less than 16 GB of memory: this takes longer, and it "
                         "pauses when other programs need the memory.";
        }
        // The engine could not stop it: it goes on.
        const Task& halt = task("stop:" + folder);
        if (halt.ran && !halt.ok && !halt.running && halt.finished > start.finished) {
            l.note      = errorText(halt);
            l.noteColor = color::bad();
        }
    }

    Button* workFolder = nullptr;
};

// The title for the HOME menu, with its icon.
class TitleStep : public EngineStep
{
  public:
    explicit TitleStep(const std::string& folder)
        : EngineStep("nsp", folder)
    {
        ownTask = "nsp:" + folder;
    }

  protected:
    int cells() const override { return 4; }

    std::string shownTask(const GameState&) const override
    {
        Strings keys             = { ownTask, CopyKeys(folder).title };
        const std::string choice = choiceTask("icon");
        if (!choice.empty()) {
            keys.push_back(choice);
        }
        return latest(keys);
    }

    void addContent() override
    {
        // At the top right, beside the name and the text. It takes no part in
        // the layout, so the buttons are as far below as in other steps.
        constexpr float SIDE = 64;
        preview = new IconImage(SIDE);
        preview->setPositionTop(-40);
        preview->setPositionRight(gap::m);
        content->addView(preview);
        detail->setMarginRight(SIDE + gap::l);
        top->setMinHeight(LINE_HEIGHT + gap::xs);
    }

    void addActions() override
    {
        addAction("Build the title", Kind::Primary, [folder = folder] {
            startTask("nsp:" + folder, { "build-nsp", folder }, readAgain(folder));
        });
        addAction("Choose an icon…", Kind::Secondary, [folder = folder] {
            pick(Pick::File, "The home-screen icon", iconPlace(folder),
                 [folder](const std::string& path) { pickedIcon(folder, path); },
                 { "Picture", "*.jpg *.jpeg *.png *.bmp *.gif *.psd *.webp *.heic *.heif *.avif "
                              "*.JPG *.JPEG *.PNG *.BMP *.GIF *.PSD *.WEBP *.HEIC *.HEIF "
                              "*.AVIF" });
        });
        removeIcon = button("Remove the icon", Kind::Secondary,
                            [folder = folder] { setLocal(folder, "icon", "none"); });
        buttonRow->add(removeIcon);
        // For a new icon: nothing else is sent, or taken off the console.
        copyTitle = button("Copy the title only", Kind::Secondary, [folder = folder] {
            startTask(CopyKeys(folder).title, { "push", folder, "nsp" }, readAgain(folder));
        });
        buttonRow->add(copyTitle);
    }

    void lookAt(const json::Value&, const GameState& g, const Run& run, Look& l) override
    {
        const std::string saved = g.local["icon"].str();
        const bool removed      = saved == "none"; // by the player: nothing takes its place
        const std::string icon  = removed ? "" : saved;
        if (saved.empty() && !run.busy) {
            takeDumpIcon(g.game["dump_icon"].str());
        }
        // A build of PKP2NX writes the runtime that goes into the title.
        const bool building = task("build-app").running;
        if (building) {
            l.waits = "Waits while PKP2NX itself is being built under Setup.";
        }
        actions[0]->setLabel(l.done ? "Build again" : "Build the title");
        enable(actions[0], !run.busy && !l.blocked && !l.rebuildWaits && !building);
        actions[1]->setLabel(icon.empty() ? "Choose an icon…" : "Change the icon…");
        enable(actions[1], !run.busy);
        showIf(removeIcon, !icon.empty());
        enable(removeIcon, !run.busy);
        showIf(copyTitle, l.done && g.copy.known);
        enable(copyTitle, !run.busy && !cardBusy() && !g.needsConsole());
        const bool copy = run.is("push:");
        busyText        = copy ? "Copying…" : "Building the title…";
        if (copy && run.ended) {
            l.note = copiedText(g, run.key);
        }
        if (l.done) {
            l.folder = dirName(g.all["nsp"].str());
        }
        preview->showFile(icon);
    }

  private:
    // Where to look for an icon: beside the one chosen now. If the app made
    // that one, in the dump, which often has the game's own.
    static std::string iconPlace(const std::string& folder)
    {
        const GameState g(folder);
        const std::string icon = g.local["icon"].str(), root = g.game["dump_root"].str();
        if (!icon.empty() && icon != "none" && !startsWith(icon, iconDir())) {
            return icon;
        }
        return root.empty() ? g.local["exefs"].str() : root;
    }

    // A NUP has the game's icon. With none chosen it is taken as if it had
    // been, once for each game.
    void takeDumpIcon(const std::string& icon) const
    {
        static std::set<std::string> taken;
        if (!icon.empty() && taken.insert(folder).second) {
            brls::sync([folder = folder, icon] { pickedIcon(folder, icon); });
        }
    }

    IconImage* preview = nullptr;
    Button* removeIcon = nullptr;
    Button* copyTitle  = nullptr;
};

// The clocks in handheld mode, a choice in local.ini that a copy takes to the
// console. The first is the console's own clocks. A third value, "system", can
// only be typed into the file: then neither is lit.
class ClockStep : public GameStep
{
  public:
    explicit ClockStep(const std::string& folder)
        : GameStep("clocks", folder)
    {
        ownTask = setKey(folder, "handheld_clocks");
    }

  protected:
    int cells() const override { return 0; }
    bool showsWork() const override { return false; } // the choice shows at once

    void addContent() override
    {
        choice = new Segmented({ "System Default", "Default RAM 1600" }, 0, [folder = folder](int i) {
            setLocal(folder, "handheld_clocks", i ? "memory_1600" : "retail");
        });
        choice->setAlignSelf(brls::AlignSelf::FLEX_START);
        choice->setMarginTop(gap::xs);
        content->addView(choice);
    }

    void look(const GameState& g, const Run&, Look& l) override
    {
        const std::string clocks =
            shownChoice(folder, "handheld_clocks", g.local["handheld_clocks"].str());
        choice->setChosen(clocks == "memory_1600" ? 1 : clocks == "system" ? -1 : 0);
        l.done = true; // one of them always holds
    }

  private:
    Segmented* choice = nullptr;
};

// The game's large or fast movies, re-encoded for the console. Not a step of
// the engine's: "movies" in the state tells of it (protocol 1.13).
class MovieStep : public GameStep
{
  public:
    explicit MovieStep(const std::string& folder)
        : GameStep("movies", folder)
    {
        ownTask = "movies:" + folder;
    }

  protected:
    void addActions() override
    {
        addAction("Re-encode movies", Kind::Secondary, [folder = folder] {
            startTask("movies:" + folder, { "movies", folder }, readAgain(folder));
        });
    }

    void look(const GameState& g, const Run& run, Look& l) override
    {
        const json::Value& movies = g.all["movies"];
        const std::string pack    = g.local["movie_pack"].str();
        const std::string status  = movies["status"].str();
        const std::string wait    = moviesWait(g);
        const bool idle           = !run.busy;
        if (idle)
            checkMovies(g);
        l.ready     = wait.empty();
        l.noteColor = color::text2();
        // Older engines cannot tell what a pack holds.
        l.done = g.all.has("movies") ? g.moviesDone() : !pack.empty();
        if (!pack.empty())
            l.folder = dirName(pack);
        // A run that was stopped, or that the app was closed on, keeps the
        // movies it finished.
        const bool resumes = run.stopped || movies["unfinished"].truthy();
        actions[0]->setLabel(runLabel(resumes, pack.empty(), status));
        enable(actions[0], idle && wait.empty() && !running(checkKey()));
        if (idle && !run.failed)
            lookAtResult(movies, status, wait, pack.empty() ? "" : homeShort(pack), run, l);
    }

  private:
    static const char* runLabel(bool resumes, bool noPack, const std::string& status)
    {
        if (resumes)
            return "Continue";
        if (noPack)
            return "Re-encode movies";
        return status == "incomplete" ? "Re-encode" : "Re-encode again";
    }


  private:
    std::string checkKey() const { return "movies-check:" + folder; }

    void lookAtResult(const json::Value& movies, const std::string& status, const std::string& wait,
                      const std::string& pack, const Run& run, Look& l) const
    {
        const Task& check = task(checkKey());
        const bool lacks  = status == "missing" || status == "incomplete";
        if (!wait.empty()) {
            l.note = wait;
        } else if (check.running) {
            l.note = "Checking the movies…";
        } else if (run.stopped && !lacks) {
            l.note = pack; // it is as it was; without one: "Stopped."
        } else if (status == "unknown" && check.ran && !check.ok) {
            l.note      = "The movies could not be checked: " + tidy(sentence(errorText(check)));
            l.noteColor = color::bad();
        } else if (lacks) {
            l.note      = movies["text"].str();
            l.noteColor = color::warn();
            if (status == "missing") {
                l.note += " Re-encode them: the game needs them to play right.";
            }
        } else if (status == "no_file") {
            l.note      = movies["text"].str();
            l.noteColor = color::bad();
        } else if (status == "not_needed" || status == "complete") {
            l.note = movies["text"].str();
        } else if (run.ended && run.task.result["count"].num() == 0) {
            l.note = "No movie of this game needs re-encoding.";
        } else {
            l.note = pack;
        }
    }
};

// The copy to the SD card, with a line for each part.
class CopyStep : public GameStep
{
  public:
    explicit CopyStep(const std::string& folder)
        : GameStep("copy", folder)
    {
        ownTask  = "push:" + folder;
        busyText = "Copying…";
    }

  protected:
    Screen setupScreen() const override { return Screen::Console; }

    // What Remove… takes off the console shows here too.
    std::string shownTask(const GameState&) const override
    {
        const CopyKeys keys(folder);
        return latest({ keys.changed, keys.game, keys.data, "remove:" + folder });
    }

    bool showsTask(const GameState& g, const std::string& key) const override
    {
        return startsWith(key, "remove:") || !copyOnModules(g);
    }

    void addContent() override
    {
        parts = vbox();
        parts->setMarginTop(gap::m);
        content->addView(parts);
    }

    void addActions() override
    {
        addAction("Copy what changed", Kind::Primary, [folder = folder] {
            g_copyFrom[folder] = "copy";
            copyChanged(folder);
        });
        addAction("Copy everything again", Kind::Secondary, [folder = folder] {
            g_copyFrom[folder] = "copy";
            copyAll(folder);
        });
    }

    void look(const GameState& g, const Run& run, Look& l) override
    {
        const CopyState& copy = g.copy;
        const bool title = g.done("nsp"), dump = g.done("dump"), card = cardBusy();
        l.done    = copy.all;
        l.blocked = g.needsConsole();
        l.detail  = detailText(g, title, dump);
        if (!l.blocked && card && !run.busy) {
            l.waits = "SD card busy.";
        }
        fillParts(g);

        // A changed pack or game.ini can go without a title. With all of it
        // copied the button stays on, for another SD card: the engine finds
        // out which one is in.
        const bool free = !card && !l.blocked;
        actions[0]->setLabel(copy.any ? "Copy what changed" : "Copy to the console");
        enable(actions[0], free && copy.known && (title || copy.any || copy.sendable > 0));
        enable(actions[1], free && title && dump);
        l.want[0] = copy.known;
        l.want[1] = copy.any || !copy.known;
        if (!copy.known) {
            actions[1]->setLabel("Copy to the console");
            l.main = 1;
        }
        if (run.ended) {
            l.note = run.is("remove:") ? removedText(run.task) : copiedText(g, run.key);
        }
    }

  private:
    static std::string detailText(const GameState& g, bool title, bool dump)
    {
        Strings lines;
        if (!g.copy.known) {
            lines.push_back("This checkout does not record copies.");
        } else if (!title && g.copy.any) {
            lines.push_back("Copying everything needs the title.");
        } else if (!title && !g.copy.sendable) {
            lines.push_back("After the title.");
        } else if (title && !dump) {
            lines.push_back("Code and data need the dump.");
        }
        const json::Value& warnings = g.all["warnings"];
        Strings lacks;
        for (size_t i = 0; i < warnings.size(); i++) {
            const std::string id = warnings[i]["id"].str();
            lacks.push_back(id == "shaders"  ? "the shader pack"
                            : id == "movies" ? "the movie pack"
                                             : id);
        }
        if (!joined(lacks, "").empty()) {
            lines.push_back("Without " + joined(lacks, " and ") + " the game does not run right.");
        }
        if (g.needsConsole()) {
            lines.push_back("Needs the console connection.");
        }
        return joined(lines, "\n");
    }

    static std::string removedText(const Task& t)
    {
        if (t.result["removed"].size() == 0) {
            return "None of these were on the console.";
        }
        return t.result["title_note"].truthy() ? "Uninstalled from the console."
                                               : "Removed from the console.";
    }

    void fillParts(const GameState& g)
    {
        const json::Value& all = g.all["copy"]["parts"];
        Strings ids;
        for (size_t i = 0; i < all.size(); i++) {
            ids.push_back(all[i]["id"].str());
        }
        if (ids != lineIds) {
            lineIds = ids;
            lines.clear();
            clear(parts);
            for (size_t i = 0; i < all.size(); i++) {
                lines.emplace_back(all[i]["title"].str());
                parts->addView(lines.back().box);
            }
            if (!lines.empty()) {
                lines[0].box->setMarginTop(0);
            }
        }
        const bool dumpChosen = !g.local["exefs"].str().empty();
        for (size_t i = 0; i < lines.size(); i++) {
            fillPart(lines[i], all[i], ids[i], dumpChosen);
        }
        showIf(parts, !lines.empty());
    }

    static void fillPart(ListLine& line, const json::Value& part, const std::string& id,
                         bool dumpChosen)
    {
        const std::string status = part["status"].str();
        uint32_t sign            = glyph::TODO;
        NVGcolor c               = color::text3();
        std::string say;
        if (status == "copied") {
            sign = glyph::CHECK;
            c    = color::ok();
            say  = "Copied " + whenText(part["time"].num());
        } else if (status == "changed" || status == "removed") {
            sign = glyph::WARN;
            c    = color::warn();
            say  = status == "changed" ? "Changed since the copy" : "Removed since the copy";
        } else if (status == "never") {
            say = "Not copied yet";
        } else if (id == "title") {
            say = "Not built yet";
        } else if (id == "ini") {
            say = "The profile cannot be read";
        } else if (id == "movies") {
            say = "Not on this PC: the console keeps its copy";
        } else {
            say = dumpChosen ? "Dump not found" : "No dump chosen";
        }
        line.mark->setIcon(sign, c);
        line.label->setTextColor(status == "missing" ? color::text2() : color::text());
        line.setState(say, c);
    }

    brls::Box* parts = nullptr;
    std::vector<ListLine> lines;
    Strings lineIds;
};

std::unique_ptr<GameStep> makeStep(const std::string& id, const std::string& folder)
{
    if (id == "dump") {
        return std::make_unique<DumpStep>(folder);
    }
    if (id == "modules") {
        return std::make_unique<ModulesStep>(folder);
    }
    if (id == "shaders") {
        return std::make_unique<ShaderStep>(folder);
    }
    if (id == "nsp") {
        return std::make_unique<TitleStep>(folder);
    }
    if (id == "clocks") {
        return std::make_unique<ClockStep>(folder);
    }
    if (id == "movies") {
        return std::make_unique<MovieStep>(folder);
    }
    if (id == "copy") {
        return std::make_unique<CopyStep>(folder);
    }
    return std::make_unique<EngineStep>(id, folder);
}

// What a page says in the place of a list or of a game's steps, and the button
// to the page that helps, if one does.
struct Notice
{
    std::string head, say;
    NVGcolor colour;
    const char* help = nullptr;
    Screen where     = Screen::Setup;
    Kind kind        = Kind::Secondary;
};

void addNotice(brls::Box* body, const Notice& notice)
{
    auto box = panel();
    box->setPadding(gap::xl, gap::xl, gap::xl, gap::xl);
    add(box, text(notice.head, size::lead, notice.colour, Face::SemiBold));
    if (!notice.say.empty()) {
        add(box, o2n::desk::body(notice.say), gap::s);
    }
    if (notice.help) {
        auto go = button(notice.help, notice.kind, [where = notice.where] { goTo(where); });
        add(box, go, gap::l);
    }
    add(body, box);
}

// --- the list -------------------------------------------------------------

class GameList
{
  public:
    using Open = std::function<void(const std::string&)>;

    GameList(brls::Box* body, Button* refresh, Open open)
        : body(body)
        , refresh(refresh)
        , open(std::move(open))
    {
    }

    void fill()
    {
        const Task& t = task("games");
        enable(refresh, !t.running);
        const std::string now = contents(t);
        if (now != built) {
            build(t);
            built = now;
        }
        for (auto& row : rows) {
            fillRow(row);
        }
    }

    // The settings that decide what is listed are others.
    void rebuild()
    {
        built.clear();
        fill();
    }

    brls::View* rowOf(const std::string& folder) const
    {
        for (const auto& row : rows) {
            if (row.folder == folder) {
                return row.view;
            }
        }
        return nullptr;
    }

  private:
    struct GameRow
    {
        std::string folder;
        brls::View* view  = nullptr;
        IconImage* icon   = nullptr;
        Text* sub         = nullptr; // under the name
        StepTrack* track  = nullptr;
        Dot* dot          = nullptr;
        Text* status      = nullptr;
    };

    // Profiles that are still being made, unless Settings hides them.
    static bool showExperimental() { return settings().experimental != "off"; }
    static bool listed(const json::Value& game)
    {
        return showExperimental() || !game["experimental"].truthy();
    }
    static bool overclocked(const json::Value& game) { return game["overclocking"].truthy(); }

    // All that the rows themselves depend on. Never "", which stands for a
    // list that was not built.
    static std::string contents(const Task& t)
    {
        if (!t.ran) {
            return "?";
        }
        if (!t.ok) {
            return "!" + t.trouble.text;
        }
        const json::Value& games = t.result["games"];
        std::string out          = showExperimental() ? "ok:+," : "ok:";
        for (size_t i = 0; i < games.size(); i++) {
            if (listed(games[i])) {
                out += games[i]["folder"].str() + (overclocked(games[i]) ? "!," : ",");
            }
        }
        return out + (protocolMinor() >= 13 ? "13" : "");
    }

    // What to say when there are no games to show, or none that are listed.
    static std::optional<Notice> insteadOfGames(const Task& t, bool anyListed)
    {
        if (t.ran && !t.ok && t.trouble.code == "no_repo") { // a first start
            return Notice{ "No checkout yet", "Choose the folder of a PKP2NX clone under Setup.",
                           color::text(), "Open Setup", Screen::Setup, Kind::Primary };
        }
        if (t.ran && !t.ok) {
            return Notice{ "The games could not be read", errorText(t), color::bad(),
                           "Open Setup", Screen::Setup };
        }
        if (anyListed) {
            return std::nullopt;
        }
        if (t.result["games"].size() > 0) {
            return Notice{ "No games",
                           "This checkout's games are experimental: Settings can show them.",
                           color::text(), "Open Settings", Screen::Settings };
        }
        if (t.running || !t.ran) {
            return Notice{ "Reading the games…", "", color::text2() };
        }
        return Notice{ "No games", "This checkout has no game profiles in games/ (docs/profile.md).",
                       color::text() };
    }

    void build(const Task& t)
    {
        rows.clear();
        clear(body);
        const json::Value& games = t.result["games"];
        std::vector<const json::Value*> plain, fast;
        // The engine says since protocol 1.13 which games play well only on
        // an overclocked console. Without that there is one list.
        const bool groups = protocolMinor() >= 13;
        for (size_t i = 0; i < games.size(); i++) {
            if (listed(games[i])) {
                (groups && overclocked(games[i]) ? fast : plain).push_back(&games[i]);
            }
        }
        if (const auto notice = insteadOfGames(t, !plain.empty() || !fast.empty())) {
            addNotice(body, *notice);
        } else {
            addGroup(groups ? "Overclocking not required, but recommended" : "", plain);
            if (groups && !plain.empty()) {
                addClocks();
            }
            addGroup("Overclocking required", fast);
        }
    }

    // The clocks of docs/settings.md, "Recommended clocks", and a guide to them.
    void addClocks()
    {
        auto box = panel();
        box->setMarginTop(gap::m);
        box->addView(text("Recommended clocks, handheld", size::body, color::text(), Face::SemiBold));
        for (const char* line : { "Switch V1: CPU stock, GPU governor on, memory about 1866 MHz.",
                                  "Switch Lite: CPU stock, GPU governor on, memory 2000 MHz." }) {
            auto clocks = o2n::desk::body(line);
            clocks->setMarginTop(gap::xs);
            box->addView(clocks);
        }
        auto note = caption("Measured with Horizon OC 2.6.2: a starting point, not a proven best. Stock "
                            "clocks work. Overclocking is at your own risk: if the game crashes or the "
                            "picture glitches, go back to stock. The guide is not by PKP2NX.");
        note->setIsWrapping(true);
        note->setMarginTop(gap::s);
        box->addView(note);
        auto guide = button("Open the Horizon OC guide", Kind::Secondary,
                            [] { openFolder("https://rentry.co/howtoget60fps"); });
        guide->setAlignSelf(brls::AlignSelf::FLEX_START);
        guide->setMarginTop(gap::m);
        box->addView(guide);
        body->addView(box);
    }

    void addGroup(const std::string& title, const std::vector<const json::Value*>& games)
    {
        if (games.empty()) {
            return;
        }
        if (!title.empty()) {
            auto head = heading(title);
            head->setMarginBottom(gap::m);
            head->setMarginTop(rows.empty() ? 0 : gap::xl);
            body->addView(head);
        }
        constexpr float PAD = gap::xs + 2;
        auto list           = panel();
        list->setPadding(PAD, PAD, PAD, PAD);
        for (const json::Value* game : games) {
            if (game != games.front()) {
                auto line = divider();
                line->setMarginLeft(gap::l);
                line->setMarginRight(gap::l);
                list->addView(line);
            }
            list->addView(addRow(*game));
        }
        body->addView(list);
    }

    // Everything in a row has its size from the start: a game's state comes
    // later, and must not move anything.
    brls::View* addRow(const json::Value& game)
    {
        constexpr float TILE = 48;
        GameRow r;
        r.folder = game["folder"].str();
        auto row = new Row([open = open, folder = r.folder] { open(folder); });
        row->setPadding(gap::m, gap::l - 2, gap::m, gap::m);
        r.view = row;

        // The title's icon, over a tile that shows without one.
        auto tile = new brls::Box(brls::Axis::ROW);
        tile->setWidth(TILE);
        tile->setHeight(TILE);
        tile->setShrink(0);
        tile->setJustifyContent(brls::JustifyContent::CENTER);
        tile->setAlignItems(brls::AlignItems::CENTER);
        tile->setBackgroundColor(color::field());
        tile->setCornerRadius(CONTROL_RADIUS);
        tile->addView(new Icon(glyph::GAMES, 24, color::text3()));
        r.icon = new IconImage(TILE);
        r.icon->setPositionTop(0);
        r.icon->setPositionLeft(0);
        tile->addView(r.icon);
        row->addView(tile);

        auto texts = vbox();
        texts->setGrow(1);
        texts->setShrink(1);
        texts->setMinWidth(0);
        texts->setMarginLeft(gap::l);
        auto name = hbox();
        name->setAlignItems(brls::AlignItems::CENTER);
        name->addView(text(game["name"].str(r.folder), size::lead, color::text(), Face::SemiBold));
        if (game["experimental"].truthy()) {
            auto tag = text("Experimental", size::body, color::warn());
            tag->setMarginLeft(gap::m);
            name->addView(tag);
        }
        texts->addView(name);
        r.sub = caption("");
        setSub(r, tidy(game["error"].str()));
        r.sub->setTextColor(color::text3());
        r.sub->setSingleLine(true);
        r.sub->setMarginTop(2);
        texts->addView(r.sub);
        row->addView(texts);

        r.track = new StepTrack();
        r.track->setMarginLeft(gap::xl);
        row->addView(r.track);

        auto state = hbox();
        state->setWidth(150);
        state->setShrink(0);
        state->setMarginLeft(gap::l);
        r.dot = new Dot();
        r.dot->setVisibility(Visibility::INVISIBLE);
        state->addView(r.dot);
        r.status = text(" ", size::body, color::text2());
        r.status->setMarginLeft(gap::s);
        r.status->setSingleLine(true);
        r.status->setShrink(1);
        state->addView(r.status);
        row->addView(state);

        auto arrow = new Icon(glyph::CHEVRON, 20, color::text3());
        arrow->setMarginLeft(gap::m);
        row->addView(arrow);
        rows.push_back(r);
        return row;
    }

    // An empty label would have no height.
    static void setSub(GameRow& r, const std::string& line)
    {
        r.sub->setText(line.empty() ? " " : line);
    }

    // A game's steps without the copy, as its page counts them.
    struct Progress
    {
        std::vector<bool> done;
        size_t finished = 0;
        std::string next; // the first that is not done

        explicit Progress(const GameState& g)
        {
            const json::Value& steps = g.all["steps"];
            for (size_t i = 0; i < steps.size(); i++) {
                const std::string id = steps[i]["id"].str();
                add(stepName(id, steps[i]["title"].str()), steps[i]["status"].str() == "done");
                if (id == "shaders" && g.all.has("movies")) {
                    add(MOVIE_STEP, g.moviesDone());
                }
            }
        }
        bool complete() const { return finished == done.size(); }

      private:
        void add(const std::string& name, bool isDone)
        {
            done.push_back(isDone);
            if (isDone) {
                finished++;
            } else if (next.empty()) {
                next = name;
            }
        }
    };

    static std::vector<NVGcolor> bars(const Progress& p, const CopyState& copy)
    {
        const NVGcolor quiet = color::alpha(color::ok(), 0.55f);
        NVGcolor todo        = color::accent(); // the first to do; the others are grey
        std::vector<NVGcolor> out;
        for (const bool done : p.done) {
            out.push_back(done ? quiet : todo);
            if (!done) {
                todo = color::line();
            }
        }
        if (!out.empty()) {
            out.push_back(copy.all ? quiet : copy.any ? color::warn() : todo);
        }
        return out;
    }

    // The row has room for little: the time left alone, if it is known.
    static std::string buildText(const Task& watch)
    {
        if (watch.left.empty()) {
            return progressText(watch);
        }
        const bool translating = watch.text.find("translating") != std::string::npos;
        return (translating ? "Translating, " : "Compiling, ") + watch.left;
    }

    static void setStatus(GameRow& r, const std::string& say, NVGcolor textColor)
    {
        r.dot->setVisibility(Visibility::INVISIBLE);
        r.status->setText(say);
        r.status->setTextColor(textColor);
    }

    static void setLight(GameRow& r, NVGcolor light, const std::string& say)
    {
        setStatus(r, say, color::text());
        r.dot->setColor(light);
        r.dot->setVisibility(Visibility::VISIBLE);
    }

    void fillRow(GameRow& r)
    {
        const Task& state = stateTask(r.folder);
        const Task& watch = task("watch:" + r.folder);
        const GameState g(r.folder);
        if (state.ok) {
            checkMovies(g);
        }
        const Progress steps(g);
        const std::string icon = g.local["icon"].str();
        r.track->bars = state.ok ? bars(steps, g.copy) : std::vector<NVGcolor>();
        r.icon->showFile(icon == "none" ? "" : icon);

        // The line under the name: the version, and what the status needs.
        std::string line = g.all.has("game") ? g.version() : "";
        const auto add   = [&line](const std::string& more) {
            line += (line.empty() ? "" : ". ") + more;
        };
        if (state.running && !state.ran) {
            setStatus(r, "Checking…", color::text3());
        } else if (CopyKeys(r.folder).anyRunning() || running(modulesKey(r.folder))) {
            setLight(r, color::accent(), "Copying");
        } else if (watch.running) {
            setLight(r, color::accent(), "Building shaders");
            add(buildText(watch));
        } else if (state.ran && !state.ok) {
            setLight(r, color::bad(), "Problem");
            line = tidy(sentence(state.trouble.text));
        } else if (g.all["warnings"].size() > 0) {
            setLight(r, color::warn(), "Pack missing");
        } else if (steps.done.empty()) {
            // Nothing is known yet: the status stays as it is.
        } else if (!steps.complete()) {
            // The copy is a step too.
            setStatus(r, std::to_string(steps.finished) + " of " +
                             std::to_string(steps.done.size() + 1) + " done",
                      color::text2());
            add("Next: " + steps.next);
        } else if (g.copy.all) {
            setLight(r, color::ok(), "Copied");
        } else if (g.copy.any) {
            setLight(r, color::warn(), "Copy again");
            const std::string stale = joined(g.copy.stale, ", ");
            if (!stale.empty()) {
                add("Changed since the copy: " + stale + ".");
            }
        } else {
            setLight(r, color::accent(), "Ready to copy");
        }
        if (state.ran || watch.running) {
            setSub(r, line);
        }
    }

    brls::Box* body;
    Button* refresh;
    Open open;
    std::vector<GameRow> rows;
    std::string built; // contents() of the rows there are
};

// --- one game -------------------------------------------------------------

class GamePage
{
  public:
    GamePage(const std::string& folder, brls::Box* body, const PageHead& head, Button* refresh,
             Button* remove)
        : folder(folder)
        , body(body)
        , title(head.title)
        , meta(head.meta)
        , refresh(refresh)
        , remove(remove)
    {
    }

    void fill()
    {
        const Task& t = stateTask(folder);
        const GameState g(folder);
        enable(refresh, !t.running);
        showIf(remove, protocolMinor() >= 12);
        enable(remove, g.all.has("remove") && !running("remove:" + folder) &&
                           !running("remove-local:" + folder));
        const Strings now = t.ran && !t.ok ? Strings{ "!" } : stepIds(g);
        if (!isBuilt || now != built) {
            build(t, g, now);
            built   = now;
            isBuilt = true;
        }
        if (g.all.has("game")) {
            const std::string version = g.version();
            title->setText(g.name());
            meta->setText((version.empty() ? "" : version + "      ") + "Profile games/" + folder);
        }
        fillWarnings(g.all["warnings"]);
        const std::string next = nextStep(g);
        for (auto& step : steps) {
            step->fill(g, step->id == next);
        }
    }

  private:
    // The steps in their order: the engine's, with the clocks before the title
    // and the movie pack after the shader pack; the copy is last. Older
    // engines know no clocks or no movies.
    static Strings stepIds(const GameState& g)
    {
        const json::Value& engine = g.all["steps"];
        bool clocks = g.local.has("handheld_clocks"), movies = protocolMinor() >= 5;
        Strings ids;
        if (engine.size() == 0) {
            return ids;
        }
        for (size_t i = 0; i < engine.size(); i++) {
            const std::string id = engine[i]["id"].str();
            if (id == "nsp" && clocks) {
                ids.push_back("clocks");
                clocks = false;
            }
            ids.push_back(id);
            if (id == "shaders" && movies) {
                ids.push_back("movies");
                movies = false;
            }
        }
        if (clocks) {
            ids.push_back("clocks");
        }
        if (movies) {
            ids.push_back("movies");
        }
        ids.push_back("copy");
        return ids;
    }

    // The step to do now. The engine does not count the movie pack: it comes
    // before the engine's next step if that is one after the shader pack.
    static std::string nextStep(const GameState& g)
    {
        const json::Value& engine = g.all["steps"];
        const std::string next    = g.all["next"].str();
        if (engine.size() == 0) {
            return next;
        }
        if (protocolMinor() >= 13 && g.all.has("movies") && !g.moviesDone()) {
            bool shaders = false;
            for (size_t i = 0; i < engine.size(); i++) {
                const std::string id = engine[i]["id"].str();
                if (id == next) {
                    return shaders ? "movies" : next;
                }
                shaders = shaders || id == "shaders";
            }
            if (next.empty()) {
                return "movies";
            }
        }
        return next.empty() ? "copy" : next;
    }

    void build(const Task& t, const GameState& g, const Strings& ids)
    {
        steps.clear();
        warnings = nullptr;
        warned.clear();
        clear(body);
        if (t.ran && !t.ok) {
            addNotice(body, { "This game's state could not be read", errorText(t), color::bad() });
            return;
        }
        if (ids.empty()) {
            addNotice(body, { "Reading the game…", "", color::text2() });
            return;
        }
        warnings = vbox();
        warnings->setMaxWidth(PAGE_WIDTH);
        body->addView(warnings);
        auto box   = new StepsPanel();
        int number = 0;
        for (const auto& id : ids) {
            // The numbers are for what every game needs: not the clocks, and
            // the movie pack since the engine can tell if it is complete.
            const bool counted =
                id != "clocks" && (id != "movies" || protocolMinor() >= 13);
            const json::Value* step = g.step(id);
            const std::string name  = id == "clocks"   ? CLOCK_STEP
                                      : id == "movies" ? MOVIE_STEP
                                                       : stepName(id, step ? (*step)["title"].str() : "");
            steps.push_back(makeStep(id, folder));
            steps.back()->build(box, counted ? ++number : 0, name);
        }
        body->addView(box);
    }

    // Packs the game needs and does not have, above the steps: a copy goes
    // without them, so they are said where they are seen.
    void fillWarnings(const json::Value& list)
    {
        Strings texts;
        for (size_t i = 0; i < list.size(); i++) {
            texts.push_back(list[i]["text"].str());
        }
        if (!warnings || texts == warned) {
            return;
        }
        warned = texts;
        clear(warnings);
        warnings->setMarginBottom(texts.empty() ? 0 : gap::l);
        if (texts.empty()) {
            return;
        }
        auto box = panel();
        box->setPadding(gap::l, gap::l, gap::l, gap::l);
        box->setBorderColor(color::warn());
        for (size_t i = 0; i < texts.size(); i++) {
            auto row  = hbox();
            auto sign = new Icon(glyph::WARN, 18, color::warn());
            auto line = o2n::desk::body(texts[i]);
            row->setAlignItems(brls::AlignItems::FLEX_START);
            row->setMarginTop(i ? gap::s : 0);
            sign->setMarginRight(gap::m);
            line->setGrow(1);
            line->setShrink(1);
            row->addView(sign);
            row->addView(line);
            box->addView(row);
        }
        warnings->addView(box);
    }

    const std::string folder;
    brls::Box* body;
    Text* title;
    Text* meta;
    Button* refresh;
    Button* remove;
    brls::Box* warnings = nullptr;
    Strings warned;
    std::vector<std::unique_ptr<GameStep>> steps;
    Strings built; // the steps there are; "!" for a state that was not read
    bool isBuilt = false;
};

// --- the tab --------------------------------------------------------------

class GamesTab;
GamesTab* g_live = nullptr; // while the page is shown

// The game shown. A tab's page is made anew each time it is shown, and opens
// where it was left.
std::string g_shown;

class GamesTab : public brls::Box
{
  public:
    GamesTab()
        : Box(brls::Axis::COLUMN)
        , listener([this](const std::string& key) { changed(key); })
    {
        const Page p = page(false, PAGE_WIDTH);
        p.root->setGrow(1);
        addView(p.root);
        header   = p.header;
        column   = p.column;
        scroller = p.scroller;
        open(g_shown);
        g_live = this;
    }

    ~GamesTab() override { gone(); }

    // Taken off the window. It lives on until the end of the frame, but what
    // is asked of the page then would put the focus on a row that goes away.
    void willDisappear(bool resetState) override
    {
        gone();
        Box::willDisappear(resetState);
    }

    void showList()
    {
        if (game) {
            open("");
        }
    }

    void listChanged()
    {
        if (list) {
            list->rebuild();
        }
    }

  private:
    void gone()
    {
        if (g_live == this) {
            g_live = nullptr;
        }
    }

    // Shows a game's page, or the list for "".
    void open(const std::string& next)
    {
        const std::string before = std::exchange(folder, next);
        g_shown                  = folder;
        list.reset();
        game.reset();
        clear(column);
        clear(header);
        if (scroller) {
            scroller->setContentOffsetY(0, false);
        }

        const bool isGame = !folder.empty();
        std::function<void()> goBack;
        if (isGame) {
            goBack = [this] { open(""); };
        }
        const PageHead head = pageHead(header, isGame ? listedName() : "Dump", isGame, goBack, "Dump");
        auto refresh = button("Refresh", Kind::Secondary, [this] { readAll(); });
        Button* remove = nullptr;
        if (isGame) {
            remove = button("Remove…", Kind::Secondary, [folder = folder] { openRemove(folder); });
            remove->setMarginRight(gap::s);
            enable(remove, false);
            head.actions->addView(remove);
        }
        head.actions->addView(refresh);
        auto body = vbox();
        column->addView(body);

        if (isGame) {
            game = std::make_unique<GamePage>(folder, body, head, refresh, remove);
            game->fill();
            // A drive with its files may be there by now.
            if (!running("state:" + folder)) {
                refreshGame(folder);
            }
        } else {
            list = std::make_unique<GameList>(body, refresh,
                                              [this](const std::string& f) { open(f); });
            list->fill();
        }
        // With the keyboard: on the way back in a game, and back in the list
        // on the row of the game that was open.
        if (focusVisible()) {
            brls::View* to = head.back;
            if (!to && list) {
                to = list->rowOf(before);
            }
            if (to) {
                brls::Application::giveFocus(to);
            }
        }
    }

    // The game's name as the list has it, until its state is read.
    std::string listedName() const
    {
        const json::Value& games = task("games").result["games"];
        for (size_t i = 0; i < games.size(); i++) {
            if (games[i]["folder"].str() == folder) {
                return games[i]["name"].str(folder);
            }
        }
        return folder;
    }

    // Refresh: the tools are looked for again too, as steps wait for them.
    void readAll()
    {
        refreshDoctor();
        g_movieChecks.clear();
        if (folder.empty()) {
            refreshGames();
        } else {
            refreshGame(folder);
        }
    }

    // A task started, went on or ended.
    void changed(const std::string& key)
    {
        if (key.empty()) { // another checkout
            open("");
            return;
        }
        const bool doctor = key == "doctor";
        if (game) {
            // Any work on the card makes this game's card buttons wait.
            if (doctor || key == "build-app" || folderOf(key) == folder || isCardTask(key)) {
                game->fill();
            }
        } else if (list) {
            bool shown = doctor || key == "games";
            for (const char* kind : { "state:", "watch:", "push:", "pull:" }) {
                shown = shown || startsWith(key, kind);
            }
            if (shown) {
                list->fill();
            }
        }
    }

    TaskListener listener;
    brls::Box* header              = nullptr;
    brls::Box* column              = nullptr;
    brls::ScrollingFrame* scroller = nullptr;
    std::string folder; // of the game shown, "" for the list
    // The one of them that is shown.
    std::unique_ptr<GameList> list;
    std::unique_ptr<GamePage> game;
};

// Calls one of the page's updates, while the page is shown.
void tellPage(void (GamesTab::*update)())
{
    if (g_live)
        (g_live->*update)();
}

} // namespace

brls::View* makeGamesTab()
{
    return new GamesTab();
}

void gamesShowList() { tellPage(&GamesTab::showList); }

void gamesChanged() { tellPage(&GamesTab::listChanged); }

void gamesForget()
{
    g_shown.clear();
    gamesShowList();
}

} // namespace o2n::gui
