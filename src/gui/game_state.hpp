// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

// What is known of a game, and what is asked of the engine for it: its tasks, copies, choices
// and steps. No views: the pages show it.

#include "engine.hpp"
#include "tasks.hpp"

#include <functional>
#include <map>
#include <string>
#include <vector>

namespace o2n::gui
{

using Strings = std::vector<std::string>;

// ---- Small helpers ----

bool startsWith(const std::string& s, const std::string& head);
std::string joined(const Strings& items, const std::string& sep);
std::string dirName(const std::string& path); // the folder it is in, "" for a bare name
std::string lastName(const std::string& path);
std::string whenText(double at); // how long ago, for seconds since 1970

// ---- A game's tasks ----

// Task keys are "what:folder" or "what:folder:part".
std::string folderOf(const std::string& key);
const Task& stateTask(const std::string& folder);
std::string setKey(const std::string& folder, const std::string& what);
std::string modulesKey(const std::string& folder);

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
std::function<void(const Task&)> readAgain(const std::string& folder);
// Copies what changed, or all of it. `step` is the one it is started on, which shows it.
void startCopy(const std::string& folder, const char* step, bool all);
std::string copyStartedOn(const std::string& folder); // that step
// The save backups are copied here before a copy: that runs now, and the copy starts right after.
bool copyWaits(const std::string& folder);
// It failed, so there was no copy. Until the backups are looked at again, for whatever reason.
bool copyHeld(const std::string& folder);
void fetchModules(const std::string& folder);
void buildTitle(const std::string& folder);
void encodeMovies(const std::string& folder);
void buildPack(const std::string& folder); // the shader pack
void shrinkPack(const std::string& folder); // the finished one, written again in its small form
// Why the last Stop did not end the shader build, "" if it did or there was none.
std::string buildGoesOn(const std::string& folder);
void setWorkFolder(const std::string& path); // empty: the default. Not while shaders build
// Does anything run that reads the dump chosen now?
bool dumpInUse(const std::string& folder);
// Is a NUP being unpacked that can make another version the game's dump at its end? What reads the
// dump waits for that, or parts of two versions would mix.
bool dumpChanging(const std::string& folder);
// The key of the task to show out of several: one that runs, else the one that ended last, else
// the first.
std::string latest(const Strings& keys);

// ---- Choices kept in the game's local.ini ----

// Saves a choice; an empty value removes it.
void setLocal(const std::string& folder, const std::string& key, const std::string& value);
// The value to show for a choice: the one given last until it was saved and read again.
std::string shownChoice(const std::string& folder, const std::string& key, const std::string& saved);
// What a file dialog or a path field gave. Nothing (cancelled, or emptied) is no removal.
void picked(const std::string& folder, const std::string& key, const std::string& path);
bool dumpFolders(); // the engine takes a dump's folder, not only its exefs
std::string iconDir();
void pickedIcon(const std::string& folder, const std::string& picture);

// The last extraction of each game, to go on with or to send elsewhere.
struct NupRun
{
    std::string nup, parent;
};
NupRun lastNup(const std::string& folder);
void extractNup(const std::string& folder, const std::string& nup, const std::string& parent);

// ---- What the engine says about a game ----

std::string versionLabel(const json::Value& game, long long number);

// The parts of a copy, compared with what the engine noted at the last one
// (protocol 1.2).
struct CopyState
{
    bool known   = false; // the engine keeps notes
    bool any     = false; // something was copied from here
    bool all     = false; // the card has every part as it is here
    bool starts  = false; // the card has what a first start needs, as it is here
    bool title   = false; // the title is one a copy would send
    bool waits   = false; // the console keeps its own shader pack for now
    int sendable = 0;     // the other parts it would send now
    Strings stale;        // parts to copy again, by name
    Strings lacking;      // parts that are gone from here and that another card does not have

    // otherCard: the notes are about another SD card than the one that is there now.
    CopyState(const json::Value& state, bool otherCard);

  private:
    void add(const std::string& id, const std::string& status, const std::string& name);
};

// Whether the connection test, since the last copy, found a card that got none of it from here.
bool onOtherCard(const std::string& folder);

// Asks the engine whether the console answers, and which card it has.
void testConnection();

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
        , copy(all, onOtherCard(folder))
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

    // The Connection page has something to set up first.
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

// The result of a copy, with what is to do on the console.
std::string copiedText(const GameState& g, const std::string& key);

// Why the game's movies cannot be checked or re-encoded now, "" if they can.
std::string moviesWait(const GameState& g);
// Lets the engine compare the movie pack with the dump, once, if the state does not know.
void checkMovies(const GameState& g);
void forgetMovieChecks();

extern const char* const MOVIE_STEP;
extern const char* const CLOCK_STEP;
// The app's name for a step of the engine's.
std::string stepName(const std::string& id, const std::string& engineTitle);

// A game's steps without the copy, as its page counts them.
struct StepsSoFar
{
    std::vector<bool> done;
    size_t finished = 0;
    std::string next; // the first that is not done

    explicit StepsSoFar(const GameState& g);
    bool complete() const { return finished == done.size(); }

  private:
    void add(const std::string& name, bool isDone);
};

// The step to do now: an id of the engine's, "movies" or "copy".
std::string nextStep(const GameState& g);

} // namespace o2n::gui
