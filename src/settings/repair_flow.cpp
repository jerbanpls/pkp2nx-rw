// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "repair_flow.hpp"

#include <exception>

using namespace o2n::repair;

namespace
{
const char COPY_AGAIN[] = "copy PKP2NX to this Switch again with the PC app. Your saves stay as they are.";
}

void Flow::say(Words::Face face, const std::string& title, const std::string& body)
{
    now       = Words{};
    now.face  = face;
    now.title = title;
    now.body  = body;
    now.leave = "Exit";
}

Flow::Flow(const swupd::Paths& on) : paths(on) { look(); }

void Flow::look()
{
    try
    {
        if (!swupd::kitLeft(paths))
            return say(Words::Face::Fine, "Nothing to Undo",
                       "This app can undo an update that was installed on this Switch, and there "
                       "is none. If the game or the app does not start, " +
                           std::string(COPY_AGAIN));
        found = swupd::scan(paths);
        if (found.changes.empty())
            return say(Words::Face::Fine, "The Previous Version Is in Place",
                       "Its files are complete, so there is nothing to repair.");
        say(Words::Face::Asks, "Go back to the previous version?",
            "Use this if the game or the app stopped working after an update. Your saves and "
            "settings stay as they are. This brings back:");
        if (found.current[0] != found.kit.old[0])
            now.list.push_back("The part that runs the game");
        if (found.current[1] != found.kit.old[1] || found.current[2] != found.kit.old[2])
            now.list.push_back("The PKP2NX App");
        now.hold = "to go back";
    }
    catch (const std::exception& e)
    {
        say(Words::Face::Trouble, "This Can't Be Undone Here",
            "No files were changed. To fix the game or the app, " + std::string(COPY_AGAIN));
        now.detail = e.what();
    }
}

Words Flow::working()
{
    Words w;
    w.face  = Words::Face::Asks;
    w.title = "Going back...";
    w.body  = "This takes a few seconds. Please don't turn off the Switch.";
    return w;
}

void Flow::repair()
{
    try
    {
        swupd::repair(paths, found);
        say(Words::Face::Fine, "Done",
            "The previous version is back, and every file was checked. Start the "
            "game from the HOME Menu as usual.");
    }
    catch (const std::exception& e)
    {
        // Every step can be done again: a second try goes on where this one stopped.
        say(Words::Face::Trouble, "That Didn't Work",
            "Close every game, open this app again and try once more. If it stops again, " +
                std::string(COPY_AGAIN));
        now.detail = e.what();
    }
}
