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

constexpr int PROTOCOL_MAJOR = 1;

struct Settings
{
    std::string repo;
    std::string python;
    std::string via;
    std::string host;
    std::string port;
    std::string user;
    std::string pass;
    std::string keys;
    std::string work;
    std::string output;
    std::string threads;
    std::string memory;
    std::string bestOfTwo;
    std::string fixPack;
    std::string experimental;
    std::string testBuilds;
    std::string autoUpdate;
    std::vector<std::string> trusted;
};

Settings& settings();
std::string dataDir();
std::string newestCheckoutWithGames(const std::string& exclude);
void loadSettings();
bool saveSettings(std::string* error = nullptr);
std::string settingsFile();
std::string checkoutSource(const std::string& repo, std::string* commit = nullptr);
std::string checkoutOrigin(const std::string& repo);
bool checkoutTrusted(const std::string& repo);
void trustCheckout(const std::string& repo);
std::string enginePath(const std::string& repo);
std::string findRepo();
std::string appDir();
std::string fetcherPath();
std::vector<std::string> pythonCommand();
std::string payloadDir();
std::string payloadCommit();
std::string payloadRepo();
std::string payloadCheckout();
bool checkoutHasRuntime(const std::string& repo);
bool bundledToolsReady();
std::string ffmpegProgram();

struct Call
{
    std::function<void(const json::Value& line)> progress;
    std::function<void(const json::Value& data)> result;
    std::function<void(const std::string& code, const std::string& text, const std::string& fix)>
        error;
    std::function<void(bool ok)> done;
    std::shared_ptr<std::string> header;
    std::string repo;
};

int run(const std::vector<std::string>& args, Call call);
int runFetch(const std::vector<std::string>& args, Call call);
void stop(int id);
int running();
void stopAll();
void forgetViews();
void shutdown();
const json::Value& hello();
void forgetHello();
int protocolMinor();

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

const std::deque<LogLine>& logLines();
void addLog(LogLevel level, const std::string& text);
void clearLog();
void setLogListener(std::function<void()> listener);
std::string redact(const std::string& text);

} // namespace o2n::gui
