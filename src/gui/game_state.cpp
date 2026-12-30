// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "game_state.hpp"
#include "desk.hpp"
#include "saves.hpp"
#include "widgets.hpp"

#include "icon.hpp"

#include <algorithm>
#include <borealis.hpp>
#include <ctime>
#include <iterator>
#include <set>
#include <thread>
#include <utility>

using namespace o2n;
using namespace o2n::gui;

bool gui::startsWith(const std::string& s, const std::string& head)
{
    return s.compare(0, head.size(), head) == 0;
}

std::string gui::joined(const Strings& items, const std::string& sep)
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

namespace
{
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
} // namespace

std::string gui::dirName(const std::string& path)
{
    return splitPath(path).first;
}

std::string gui::lastName(const std::string& path)
{
    return splitPath(path).second;
}

// How long ago a time of the engine's (seconds since 1970) was.
std::string gui::whenText(double at)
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
std::string gui::folderOf(const std::string& key)
{
    const size_t from = key.find(':');
    if (from == std::string::npos) {
        return "";
    }
    const size_t to = key.find(':', from + 1);
    return key.substr(from + 1, to == std::string::npos ? to : to - from - 1);
}

const Task& gui::stateTask(const std::string& folder)
{
    return task("state:" + folder);
}

std::string gui::setKey(const std::string& folder, const std::string& what)
{
    return "set:" + folder + ":" + what;
}

std::string gui::modulesKey(const std::string& folder)
{
    return "pull:" + folder + ":modules";
}

// For a task that changed something of the game: read its state again.
std::function<void(const Task&)> gui::readAgain(const std::string& folder)
{
    return [folder](const Task&) { refreshGame(folder); };
}

namespace
{
// Which step's button started a game's last copy, by folder. Also kept while the
// page is not shown.
std::map<std::string, std::string> g_copyFrom;
// The games whose copy waits for the save backups, and those that got none as these failed: with
// `finished` of that run.
std::set<std::string> g_waits;
std::map<std::string, unsigned long long> g_held;

// The same as dumpChanging, and says why nothing starts.
bool waitsForDump(const std::string& folder)
{
    if (!dumpChanging(folder)) {
        return false;
    }
    desk::alert("Your NUP Is Being Unpacked",
                "The version in it becomes the game's dump when that is done. Start this again then, "
                "so that everything is of one version. You can also stop the unpacking.");
    return true;
}

void copyNow(const std::string& folder, bool all)
{
    if (waitsForDump(folder)) {
        return;
    }
    const CopyKeys keys(folder);
    if (!all) {
        startTask(keys.changed, { "push", folder, "changed" }, readAgain(folder));
        return;
    }
    // The data only after the game: without that it is of no use.
    const auto gameCopied = [folder, data = keys.data](const Task& t) {
        if (t.ok) {
            startTask(data, { "push", folder, "romfs" }, readAgain(folder));
        } else {
            refreshGame(folder);
        }
    };
    startTask(keys.game, { "push", folder, "game" }, gameCopied);
}
} // namespace

bool gui::copyWaits(const std::string& folder)
{
    return g_waits.count(folder) > 0;
}

bool gui::copyHeld(const std::string& folder)
{
    const auto held   = g_held.find(folder);
    const Task& saves = task("saves");
    return backsUpFirst() && held != g_held.end() && !saves.running && saves.finished == held->second;
}

std::string gui::copyStartedOn(const std::string& folder)
{
    return g_copyFrom[folder];
}

// Copies what changed, or all of it. `step` is the one it is started on, which shows it.
void gui::startCopy(const std::string& folder, const char* step, bool all)
{
    // With another checkout nobody tells how the backups went.
    static const TaskListener forget = tasksChanged().listen([](const std::string& key) {
        if (key.empty()) {
            g_waits.clear();
            forgetMovieChecks();
        }
    });
    g_copyFrom[folder] = step;
    if (!backsUpFirst()) {
        copyNow(folder, all);
        return;
    }
    if (running("saves")) { // it would not start again, nor the copy after it
        return;
    }
    g_waits.insert(folder);
    fetchSaves([folder, all](const Task& t) {
        g_waits.erase(folder);
        if (t.ok) {
            copyNow(folder, all);
        } else if (t.trouble.code != "stopped") { // a stop here stops the copy too
            g_held[folder] = t.finished;
        }
        tasksChanged().tell("state:" + folder); // the pages look at the game again
    });
}

void gui::fetchModules(const std::string& folder)
{
    if (waitsForDump(folder)) {
        return;
    }
    startTask(modulesKey(folder), { "pull", folder, "modules" }, readAgain(folder));
}

void gui::buildTitle(const std::string& folder)
{
    startTask("nsp:" + folder, { "build-nsp", folder }, readAgain(folder));
}

void gui::encodeMovies(const std::string& folder)
{
    if (waitsForDump(folder)) {
        return;
    }
    startTask("movies:" + folder, { "movies", folder }, readAgain(folder));
}

// Does anything run that reads the dump chosen now?
bool gui::dumpInUse(const std::string& folder)
{
    const std::string others[] = { modulesKey(folder), "shaders:" + folder, "watch:" + folder,
                                   "movies:" + folder };
    return CopyKeys(folder).anyRunning() ||
           std::any_of(std::begin(others), std::end(others),
                       [](const std::string& key) { return running(key); });
}

bool gui::dumpChanging(const std::string& folder)
{
    return running("nup:" + folder) &&
           stateTask(folder).result["game"]["several_versions"].truthy();
}

void gui::buildPack(const std::string& folder)
{
    if (!waitsForDump(folder)) {
        buildShaders(folder);
    }
}

void gui::shrinkPack(const std::string& folder)
{
    startTask("shrink:" + folder, { "shrink-pack", folder }, readAgain(folder));
}

std::string gui::buildGoesOn(const std::string& folder)
{
    const Task& halt = task("stop:" + folder);
    if (!halt.ran || halt.running || halt.finished < task("shaders:" + folder).finished) {
        return "";
    }
    if (!halt.ok) {
        return errorText(halt);
    }
    return halt.result["stopped"].truthy() ? "" : "Stop found no running build. It may have just ended.";
}

// A build is stopped and followed by what it keeps there: with another folder that is not found.
void gui::setWorkFolder(const std::string& path)
{
    if (buildingShaders()) { // it can start while the folder is being chosen
        desk::alert("The Work Folder Was Not Changed",
                    "The shader pack is being built in the one from before. Change it when the build is done.");
        return;
    }
    settings().work = path;
    saveSettings();
    refreshAll();
}

// The key of the task to show out of several: one that runs, else the one
// that ended last, else the first.
std::string gui::latest(const Strings& keys)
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

namespace
{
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
} // namespace

// Saves a choice; an empty value removes it. It replaces one of the same key
// that still waits.
void gui::setLocal(const std::string& folder, const std::string& key, const std::string& value)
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
std::string gui::shownChoice(const std::string& folder, const std::string& key, const std::string& saved)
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
void gui::picked(const std::string& folder, const std::string& key, const std::string& path)
{
    if (path.empty()) {
        refreshGame(folder);
    } else {
        setLocal(folder, key, path);
    }
}

// Since protocol 1.8 the engine takes a dump's folder (base/,
// updates/<version>/) or anything in it; before, only an exefs folder.
bool gui::dumpFolders()
{
    return protocolMinor() >= 8;
}

// The icons the app made are kept here.
std::string gui::iconDir()
{
    return dataDir() + "/icons";
}

// A picture for the icon: made into one the title builder takes, unless it is
// one already (icon.cpp). That can take a while, so a thread does it.
void gui::pickedIcon(const std::string& folder, const std::string& picture)
{
    if (picture.empty()) {
        refreshGame(folder);
        return;
    }
    const LocalTask work(setKey(folder, "icon"), "Converting the picture…");
    if (!work) {
        return;
    }
    // It stays, if it is one made before.
    const std::string inUse = stateTask(folder).result["game"]["local"]["icon"].str();
    std::thread([=, dir = iconDir(), ffmpeg = ffmpegProgram()] {
        std::string why;
        const std::string made = icon::fileFor(picture, { dir, folder, inUse }, ffmpeg, why);
        brls::sync([=] {
            if (made.empty()) {
                work.end({ "bad_icon", why, "" });
            } else if (work.end()) {
                setLocal(folder, "icon", made);
            }
        });
    }).detach();
}

// --- extracting a NUP -----------------------------------------------------

namespace
{
std::map<std::string, NupRun> g_nups; // by folder
}

NupRun gui::lastNup(const std::string& folder)
{
    return g_nups[folder];
}

// Unpacks the profile's update into a dump folder named like the NUP, beside
// it or in `parent`. That folder becomes the game's dump.
void gui::extractNup(const std::string& folder, const std::string& nup, const std::string& parent)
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
std::string gui::versionLabel(const json::Value& game, long long number)
{
    const std::string digits = std::to_string(number);
    const std::string name   = game["version_names"][digits].str();
    if (name.empty()) {
        return number ? "Update " + digits : "Base Game";
    }
    return "Version " + name + " (" + (number ? "update " + digits : "base game") + ")";
}

// The result of a copy, with what is to do on the console.
std::string gui::copiedText(const GameState& g, const std::string& key)
{
    const json::Value& result = task(key).result;
    if (result.has("pushed") && result["pushed"].size() == 0) {
        // Said about the moment of that copy, not about what changed since.
        return g.copy.stale.empty() ? "Nothing to copy: the card has it all." : "";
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
        text += said("installable")
                    ? " Now open PKP2NX in the homebrew menu on your Switch and press Install."
                    : " Install " + g.nsp() + (said("first_title") ? "" : " again") +
                          " on the console (from /switch/pkp2nx/install; /switch/ounce2nx/install on "
                          "older setups).";
    }
    if (said("pack_waits")) {
        // The last copy's word counts: it may have sent what the one before it left.
        const json::Value& from = result["pack_waits"].truthy() ? result : *before;
        text += " The smaller shader pack was not sent; the console keeps the one it has. " +
                from["pack_waits"].str();
    }
    if (said("icon_changed")) {
        text += " Icon changed: empty the icon cache (settings app, System), then restart the "
                "console.";
    }
    return text;
}

// Why the game's movies cannot be checked or re-encoded now, "" if they can.
std::string gui::moviesWait(const GameState& g)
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

namespace
{
// The movie checks started by themselves, so that each runs once. Refresh
// forgets them.
std::set<std::string> g_movieChecks;
} // namespace

void gui::forgetMovieChecks()
{
    g_movieChecks.clear();
}

// Lets the engine compare the movie pack with the dump if the state does not
// know how they stand. It waits for the doctor's answer: without ffmpeg a
// check would fail, and not run again.
void gui::checkMovies(const GameState& g)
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

// What a game needs copied depends on the card that is there: its state is read anew.
void gui::testConnection()
{
    startTask("card", { "card" }, [](const Task& t) {
        std::set<std::string> games;
        for (const auto& part : t.result["dropped"].members()) {
            games.insert(part.first);
        }
        for (const json::Value& other : t.result["other_card"].list()) {
            games.insert(other.str());
        }
        for (const std::string& folder : games) {
            refreshGame(folder);
        }
    });
}

bool gui::onOtherCard(const std::string& folder)
{
    const Task& card = task("card");
    if (!card.ok || card.finished < task(latest(CopyKeys(folder).ofCopySteps())).finished) {
        return false;
    }
    const auto& others = card.result["other_card"].list();
    return std::any_of(others.begin(), others.end(),
                       [&](const json::Value& other) { return other.str() == folder; });
}

CopyState::CopyState(const json::Value& state, bool otherCard)
{
    const json::Value& parts = state["copy"]["parts"];
    known  = state.has("copy");
    all    = known && parts.size() > 0;
    starts = known;
    bool packListed = false;
    for (size_t i = 0; i < parts.size(); i++) {
        const std::string id = parts[i]["id"].str();
        std::string status   = parts[i]["status"].str();
        // The pack is gone from this computer, and the console keeps its copy: nothing to do.
        if (!otherCard && id == "movies" && status == "missing" && state["movies"]["status"].str() == "complete") {
            status = "copied";
        }
        if (!otherCard) {
            add(id, status, parts[i]["title"].str());
        } else if (status != "removed") { // what is missing here cannot be sent there either
            add(id, status == "missing" ? status : "never", "");
            if (status == "missing") {
                lacking.push_back(parts[i]["title"].str());
            }
        }
        packListed = packListed || id == "pack";
    }
    // The engine leaves out a shader pack that is gone from here; only the card before has it.
    if (otherCard && parts.size() > 0 && !packListed) {
        lacking.push_back("Shader Pack");
    }
}

void CopyState::add(const std::string& id, const std::string& status, const std::string& name)
{
    const bool changed = status == "changed", removed = status == "removed";
    if (status == "copied" || status == "waiting") {
        any   = true;
        waits = waits || status == "waiting";
        return;
    }
    all = false;
    any = any || changed;
    // A first start needs these four as they are here now. The game runs without any other part.
    if (id == "code" || id == "title" || id == "ini" || id == "romfs") {
        starts = false;
    }
    if (changed || removed) {
        stale.push_back(name);
    }
    if (changed || removed || status == "never") {
        if (id == "title") {
            title = true;
        } else {
            sendable++;
        }
    }
}

const char* const gui::MOVIE_STEP = "Movie Pack";
const char* const gui::CLOCK_STEP = "Handheld Clocks";

// The app's name for a step of the engine's.
std::string gui::stepName(const std::string& id, const std::string& engineTitle)
{
    static const std::map<std::string, std::string> names = {
        { "dump", "Game Dump" },
        { "nsp", "Title (NSP)" },
        { "modules", "Game Modules" },
        { "shaders", "Shader Pack" },
        { "copy", "Copy to the Console" },
    };
    const auto it = names.find(id);
    return it == names.end() ? engineTitle : it->second;
}

StepsSoFar::StepsSoFar(const GameState& g)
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

void StepsSoFar::add(const std::string& name, bool isDone)
{
    done.push_back(isDone);
    if (isDone) {
        finished++;
    } else if (next.empty()) {
        next = name;
    }
}

// The step to do now. The engine does not count the movie pack: it comes
// before the engine's next step if that is one after the shader pack.
std::string gui::nextStep(const GameState& g)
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
