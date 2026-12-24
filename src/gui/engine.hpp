// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include "json.hpp"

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

std::string redact(const std::string& text);
void addLog(LogLevel level, const std::string& text);
void clearLog();
void setLogListener(std::function<void()> listener);
const std::deque<LogLine>& logLines();

// ---- What the app keeps in desktop.ini ----

struct Settings
{
    // The checkout in use, those confirmed by hand, and the Python that runs them.
    std::string repo;
    std::vector<std::string> trusted;
    std::string python;

    // How the console is reached.
    std::string via;
    std::string host;
    std::string port;
    std::string user;
    std::string pass;

    // Builds: inputs, folders, and how hard the shader build works.
    std::string keys;
    std::string work;
    std::string output;
    std::string threads;
    std::string memory;
    std::string bestOfTwo;
    std::string fixPack;
    std::string experimental;

    // Updates. The check at start runs only with autoUpdate "on"; empty is off.
    std::string testBuilds;
    std::string autoUpdate;

    // "dev": Setup shows every part. Empty: what a player needs.
    std::string view;
};

Settings& settings();
std::string settingsFile();
void loadSettings();
bool saveSettings(std::string* error = nullptr);

// ---- Folders and programs ----

std::string appDir();
std::string dataDir();
std::string fetcherPath();
std::vector<std::string> pythonCommand();
std::string ffmpegProgram();

// ---- Checkouts ----

std::string findRepo();
std::string enginePath(const std::string& repo);
std::string newestCheckoutWithGames(const std::string& exclude);
bool checkoutHasRuntime(const std::string& repo);
std::string checkoutOrigin(const std::string& repo);
// Of one the app downloaded, in words and as a commit ("?" when its note about that is damaged).
// Both are empty for any other.
std::string checkoutSource(const std::string& repo);
std::string checkoutCommit(const std::string& repo);
bool checkoutTrusted(const std::string& repo);
void trustCheckout(const std::string& repo);

// ---- The version that comes with the app ----

std::string payloadDir();
std::string payloadRepo();
std::string payloadCommit();
std::string payloadCheckout();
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

    // For run() itself: the checkout it is for, and the command line of a background query,
    // which goes into the log only when there is something to say about it.
    std::string repo;
    std::shared_ptr<std::string> unlogged;
};

// Both give the command's number, 0 when it could not start.
int run(const std::vector<std::string>& args, Call call);
int runFetch(const std::vector<std::string>& args, Call call);

int running();
void stop(int id);
void stopAll();
// Ends everything and waits for it, before the app quits.
void shutdown();
// The callbacks of commands started before this are not called any more.
void forgetViews();

// The engine's greeting, and the minor number of the protocol it gave.
const json::Value& hello();
void forgetHello();
int protocolMinor();

} // namespace o2n::gui
