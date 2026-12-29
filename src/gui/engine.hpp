// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include "json.hpp"
#include "signal.hpp"

#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace o2n::gui
{

// ---- The Activity page's log (UI thread) ----

enum class LogLevel
{
    Info,
    Warn,
    Error,
    Command,
    Fix,
};

struct LogLine
{
    LogLevel level;
    std::string text;
    std::string when;
};

// Without what names a person's console, game or home folder.
std::string redact(const std::string& text);
void addLog(LogLevel level, const std::string& text); // redacts it first
void clearLog();
const std::deque<LogLine>& logLines();
Signal<>& logChanged(); // told after each change

// ---- What the app keeps in desktop.ini ----

// As text, as they are typed; empty means that nothing was chosen.
struct Settings
{
    // The checkout in use, those confirmed by hand, and the Python that runs them.
    std::string repo;
    std::vector<std::string> trusted;
    std::string python;
    // The checkout whose games' paths are still to be copied to the one in use.
    std::string adoptFrom;

    // How the console is reached.
    std::string via;
    std::string cardFolder; // kept while another way is chosen
    std::string host;
    std::string port;
    std::string user;
    std::string pass;

    // Builds: inputs, folders, and how hard the shader build works.
    std::string keys;
    std::string work;
    std::string output;
    std::string threads, memory;    // numbers; the memory in GiB
    std::string bestOfTwo, fixPack; // "on"

    // "on": new save backups are copied here before each copy to the console.
    std::string savesFirst;

    // "off" leaves the experimental games out of the list.
    std::string experimental;

    // Updates. The check at start runs only with autoUpdate "on"; empty is off.
    std::string testBuilds;
    std::string autoUpdate;

    // "light" or "dark"; empty: as the system.
    std::string look;

    // "dev": Setup shows every part. Empty: what a player needs.
    std::string view;
};

// The ones in use. Whoever changes one saves them.
Settings& settings();
std::string settingsFile(); // where they are kept
Settings readSettings();
void saveSettings(); // a failure is logged, and shown once

// ---- Folders and programs ----

std::string appDir(); // where the program is
std::string dataDir(); // what it stores: checkouts, saves
std::string helperFile(const std::string& name); // one of the app's own engine folder; "" when it is not there
std::vector<std::string> pythonCommand();        // the one chosen, or the system's
std::string ffmpegProgram();

// ---- Checkouts ----

std::string findRepo();
std::string enginePath(const std::string& repo); // its engine script; "" when it is no checkout
std::string newestCheckoutWithGames(const std::string& exclude);
bool checkoutHasRuntime(const std::string& repo);
std::string checkoutOrigin(const std::string& repo); // "app" for one that came with the app
// Of one the app downloaded, in words and as a commit ("?" when its note about that is damaged).
// Both are empty for any other.
std::string checkoutSource(const std::string& repo);
std::string checkoutCommit(const std::string& repo);
// Whether its code may run: the user confirmed this version of it, or it was not downloaded.
bool checkoutTrusted(const std::string& repo);
void trustCheckout(const std::string& repo);

// ---- The version that comes with the app ----

// What payload.json says of it. All is empty in an app that brings none.
struct Payload
{
    std::string dir;      // where it is
    std::string repo;     // "owner/name" on GitHub
    std::string commit;   // whole, or none
    std::string checkout; // the folder it is unpacked to, one for each version
    std::string python;   // the folder of its Python, by name
};
const Payload& payload(); // read once
bool bundledToolsReady();

// ---- Commands of the engine and of the download helper ----

constexpr int PROTOCOL_MAJOR = 1;

// Why something failed: a word for the app to go by, and for the reader what happened and what
// can be done about it (which may be nothing).
struct Trouble
{
    std::string code;
    std::string text;
    std::string fix;
};

// Whom a started command tells how it goes, on the UI thread. What nobody wants is left empty.
// First any number of onProgress, then onResult or onTrouble, last and in any case onEnd.
struct Call
{
    std::function<void(const json::Value&)> onProgress;
    std::function<void(const json::Value&)> onResult;
    std::function<void(const Trouble&)> onTrouble;
    std::function<void(bool ok)> onEnd;

    // For run() itself: the command line of a background query, which goes into the log only
    // when there is something to say about it.
    std::shared_ptr<std::string> unlogged;
};

// What a command is for: the engine of the checkout, or the app's own download helper.
enum class Program
{
    Engine,
    Fetcher,
};

// Gives the command's number, 0 when it could not start: then the call was told already.
int run(Program program, const std::vector<std::string>& args, Call call);

int running(); // how many there are
void stop(int id);
// Stops all of them, tells nobody any more how they went, and forgets the greeting: another
// checkout is chosen, or it is the end.
void abandonAll();
void shutdown(); // the end: that, and waits for them

// The engine's greeting: what it is and can do. Null until a command of the present checkout ran.
const json::Value& hello();
int protocolMinor(); // of the protocol it speaks, 1.x

} // namespace o2n::gui
