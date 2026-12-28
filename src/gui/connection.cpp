// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "connection.hpp"

#include "engine.hpp"
#include "tasks.hpp"

#include <map>

using namespace o2n;
using namespace o2n::gui;

namespace
{

// How the last task on the card ended, and what was chosen then.
struct
{
    std::string chosen;
    bool good   = false;
    bool locked = false;
} g_last;

std::string chosenNow()
{
    const auto& s = settings();
    return s.via + "\n" + s.host + "\n" + s.port + "\n" + s.user + "\n" + s.pass;
}

// What a task that uses the card says about the connection.
void note(const std::string& key)
{
    if (!isCardTask(key) || key == "send-logs")
        return;
    const Task& t = task(key);
    if (t.running || !t.ran)
        return;
    const std::string& code = t.trouble.code;
    const bool locked       = code == "card_locked" || (t.ok && t.result["locked"].truthy());
    const bool broke        = code == "no_card" || code == "lost" || locked;
    const bool testFailed   = key == "card" && !t.ok && code != "stopped"; // whatever it was: the page says it
    if (t.ok || broke || testFailed)
        g_last = {chosenNow(), t.ok && !locked, locked};
    else if (!g_last.good)
        g_last = {}; // it failed for a reason of its own, which must not pass for the old one
}

} // namespace

const std::vector<std::string>& gui::connectionWays()
{
#if defined(_WIN32) || defined(__linux__)
    static const std::vector<std::string> ways{"ftp", "usb", "folder"};
#else
    static const std::vector<std::string> ways{"ftp", "folder"};
#endif
    return ways;
}

// What the setting stands for: a word for a way, and else the folder itself.
std::string gui::connectionWay()
{
    static const std::map<std::string, std::string> WORDS = {
        {"", "ftp"}, {"ftp", "ftp"}, {"usb", "usb"}, {"mtp", "usb"}};
    const auto word = WORDS.find(settings().via);
    return word == WORDS.end() ? "folder" : word->second;
}

bool gui::addressFromEnv()
{
    return settings().host.empty() &&
           doctorCheck("console")["detail"].str().find(".env") != std::string::npos;
}

std::string gui::connectionMissing(const std::string& way, const std::string& folder)
{
    if (settings().repo.empty())
        return "Choose a checkout under Setup first.";
    if (way == "ftp" && settings().host.empty() && !addressFromEnv())
        return "Enter the address the FTP app on your Switch shows.";
    if (way == "folder" && folder.empty())
        return "Choose the folder first.";
    return {};
}

std::string gui::consoleReason()
{
    const std::string way = connectionWay();
    return connectionMissing(way, way == "folder" ? settings().via : "");
}

Reach gui::consoleReach()
{
    if (!consoleReason().empty())
        return Reach::NotSet;
    if (g_last.chosen != chosenNow())
        return Reach::Unknown;
    if (!g_last.good && cardBusy())
        return Reach::Unknown; // being tried again
    return g_last.good ? Reach::Good : Reach::Bad;
}

bool gui::cardLocked() { return consoleReach() == Reach::Bad && g_last.locked; }

std::string& gui::lastCardFolder()
{
    static std::string folder;
    if (connectionWay() == "folder")
        folder = settings().via;
    return folder;
}

std::string gui::reachText()
{
    const std::string way = connectionWay();
    const bool folder     = way == "folder";
    switch (consoleReach())
    {
    case Reach::NotSet: return "No connection set up";
    case Reach::Good:
        return folder ? "SD card found" : way == "usb" ? "Switch connected by USB" : "Switch connected over Wi-Fi";
    case Reach::Bad:
        return cardLocked() ? "SD card is locked" : folder ? "SD card not found" : "Switch not found";
    case Reach::Unknown: break;
    }
    return cardBusy() ? "Connecting\u2026" : "Connection not tested yet";
}

void gui::watchConnection()
{
    static const TaskListener ear = tasksChanged().listen(note);
}
