// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The save editor's screen: opens the backup, goes from page to page, and saves the changed copy.
// It keeps a short log (pokohexnx.log in the logs folder, sent only with Send logs): the save's
// version, the checks as numbers, and which fields changed; never names or values.

#include "editor.hpp"

#include "games.hpp"
#include "screens.hpp"
#include "../save_editor/tables_build.hpp"

#include <cstring>
#include <exception>
#include <utility>

#ifdef __SWITCH__
#include <switch.h>
#endif

using namespace o2n::ui;
namespace save = o2n::save;

namespace
{

// The game's text language for the names, from the console's language.
std::string nameLanguage()
{
    std::string code = "en";
#ifdef __SWITCH__
    u64 lc = 0;
    if (R_SUCCEEDED(setInitialize())) {
        if (R_SUCCEEDED(setGetSystemLanguage(&lc))) {
            char buf[9] = {};
            std::memcpy(buf, &lc, 8);
            code = buf;
        }
        setExit();
    }
#endif
    struct Map {
        const char* prefix;
        const char* lang;
    };
    static const Map map[] = { { "ja", "jp" },       { "fr", "fr" },     { "it", "it" },
                               { "de", "de" },       { "es", "es" },     { "zh-Hant", "zht" },
                               { "zh-TW", "zht" },   { "ko", "ko" },     { "zh-Hans", "zhs" },
                               { "zh-CN", "zhs" },   { "zh", "zhs" } };
    for (const Map& m : map) {
        if (code.compare(0, std::strlen(m.prefix), m.prefix) == 0) {
            return m.lang;
        }
    }
    return "en";
}

void editorLog(const std::string& line) { logLine("pokohexnx", line); }

brls::View* waitingPage()
{
    auto* page = new Page();
    page->add({card({text("Getting the names from your game files", 24.0f),
                     spaced(8.0f, note("The first time this can take a minute.", 19.0f))})});
    return page;
}

} // namespace

Editor::Editor(const std::string& from, std::function<void()> then)
    : backup(from), closed(std::move(then))
{
    registerAction("", brls::BUTTON_B, [this](brls::View*) { return goBack(); }, true, false,
                   brls::SOUND_BACK);
    registerAction("", brls::BUTTON_X, [this](brls::View*) {
        if (session && now != Topic::Changes)
            open(Topic::Changes);
        return true;
    }, true);
    registerAction("", brls::BUTTON_START, [this](brls::View*) {
        leaveApp();
        return true;
    }, true);
    for (const int step : {-1, 1})
        registerAction("", step < 0 ? brls::BUTTON_LB : brls::BUTTON_RB,
                       [this, step](brls::View*) { return turn(step); }, true);
}

Editor::~Editor()
{
    known->alive = false;
    brls::sync(closed);
}

// ---- Opening ----

// The names first (made on the console the first time), then the backup.
void Editor::start(const std::string& gameDir)
{
    clear();
    put("Save editor", "", waitingPage(), {{"B", "Back"}});
    brls::async([this, known = known, gameDir, from = backup] {
        try
        {
            known->names = save::NameTables::from_file(save::ensure_pack(gameDir, nameLanguage()));
        }
        catch (const std::exception& e)
        {
            editorLog(std::string("no names: ") + e.what());
        }
        std::string problem;
        try
        {
            known->opened = save::EditSession::open(from, known->names);
        }
        catch (const std::exception& e)
        {
            problem = e.what();
        }
        brls::sync([this, known, problem] {
            if (known->alive) // else `this` is gone
                begin(problem);
        });
    });
}

void Editor::begin(const std::string& problem)
{
    session = std::move(known->opened);
    if (!session)
    {
        editorLog("open failed: " + problem);
        return alert("Couldn't open this backup", problem + "\n\nNothing was changed.",
                     [] { brls::Application::popActivity(); });
    }
    editorLog(std::string("open: save version ") + session->common().layout().label + ", names " +
              (names().loaded() ? names().tables().language : std::string("none")));
    for (const save::LayoutCheck& check : session->checks())
        editorLog(std::string("check ") + check.group + (check.ok ? " ok: " : " MISMATCH: ") + check.detail);
    show(Topic::Start);
    if (!names().loaded())
        alert("Names aren't available",
              "The game files on the SD card couldn't be read for them. Items and villagers show as "
              "numbers. Editing still works.");
    guardTop();
}

// ---- From page to page ----

void Editor::show(Topic topic)
{
    now = topic;
    clear();
    std::vector<Hint> hints{{"A", "Choose"}, {"B", "Back"}};
    if (sheetsOf(*this, topic) > 1)
        hints.insert(hints.begin(), {"L / R", "Other page"});
    if (topic != Topic::Changes && topic != Topic::Start)
        hints.push_back({"X", "Changes"});
    put(titleOf(topic), "", makeEditorPage(*this, topic), hints);
    sayChanges();
}

void Editor::open(Topic topic)
{
    brls::sync([this, known = known, topic] {
        if (known->alive)
            show(topic);
    });
}

void Editor::sayChanges()
{
    const size_t count = session->pending().size();
    say(count == 0   ? "Edits a copy. Your save stays as it is"
        : count == 1 ? "1 change, not saved yet"
                     : std::to_string(count) + " changes, not saved yet");
}

bool Editor::goBack()
{
    if (!session || (now == Topic::Start && session->pending().empty()))
        brls::Application::popActivity();
    else if (now == Topic::Start)
        askFirst("Leave without saving?\n\nYour changes are lost.", "Leave",
                 [] { brls::Application::popActivity(); });
    else
        open(now == Topic::Items ? Topic::Bag : now == Topic::Entries ? Topic::Catalog : Topic::Start);
    return true;
}

bool Editor::turn(int step)
{
    if (!session)
        return true;
    const int sheets = sheetsOf(*this, now);
    if (sheets > 1)
    {
        sheet = (sheet + step + sheets) % sheets;
        place.erase(now);
        again();
    }
    return true;
}

void Editor::leaveApp()
{
    if (!session || session->pending().empty())
        return brls::Application::quit();
    askFirst("Close the app without saving?\n\nYour changes are lost.", "Close",
             [] { brls::Application::quit(); });
}

// + closes the app from every window. Over an editor with changes it does nothing.
void Editor::guardTop()
{
    brls::View* const top = brls::Application::getActivitiesStack().back()->getContentView();
    if (top == getParent())
        return;
    top->registerAction("", brls::BUTTON_START, [known = known, this](brls::View*) {
        if (!known->alive || session->pending().empty())
            brls::Application::quit();
        return true;
    }, true);
}

// ---- Questions and changes ----

bool Editor::edit(const std::function<void(save::EditSession&)>& change)
{
    try
    {
        change(*session);
    }
    catch (const std::exception& e)
    {
        alert("Not changed", e.what());
        guardTop();
        return false;
    }
    sayChanges();
    return true;
}

void Editor::choose(const std::string& question, const std::vector<std::string>& answers, int current,
                    std::function<void(int)> then)
{
    // The answer comes once the list is closed, so that another question can follow.
    auto chosen = std::make_shared<int>(-1);
    auto* list  = new brls::Dropdown(
        question, answers, [chosen](int number) { *chosen = number; }, current,
        [chosen, then = std::move(then)](int) {
            if (*chosen >= 0)
                then(*chosen);
        });
    brls::Application::pushActivity(new brls::Activity(list));
    guardTop();
}

void Editor::askNumber(const std::string& question, const std::string& hint, int digits,
                       std::function<void(long)> then)
{
    if (brls::ImeManager* const keys = brls::Application::getImeManager())
        keys->openForNumber(std::move(then), question, hint, digits);
}

void Editor::askText(const std::string& question, const std::string& hint, int most,
                     const std::string& before, std::function<void(std::string)> then)
{
    if (brls::ImeManager* const keys = brls::Application::getImeManager())
        keys->openForText(std::move(then), question, hint, most, before);
}

void Editor::askFirst(const std::string& question, const std::string& yes, std::function<void()> then)
{
    confirm(question, yes, std::move(then));
    guardTop();
}

void Editor::discard()
{
    askFirst("Discard all changes?", "Discard", [this] {
        if (edit([](save::EditSession& of) { of.discard(); }))
            open(Topic::Start);
    });
}

void Editor::saveCopy()
{
    std::string fields;
    for (const save::PendingChange& change : session->pending())
        fields += (fields.empty() ? "" : ", ") + change.key;
    editorLog("save: " + std::to_string(session->pending().size()) + " changes (" + fields + ")");
    say("Saving...");
    brls::Application::blockInputs(true);
    stayAwake(true);
    // The buttons are off, so nothing takes this page away before it is over.
    brls::async([this] {
        std::string problem;
        try
        {
            session->save_copy();
        }
        catch (const std::exception& e)
        {
            problem = e.what();
        }
        brls::sync([this, problem] {
            stayAwake(false);
            brls::Application::unblockInputs();
            editorLog(problem.empty() ? "saved a new backup" : "save failed: " + problem);
            sayChanges();
            if (!problem.empty())
            {
                alert("Not saved", problem);
                return guardTop();
            }
            alert("Edited copy saved",
                  "It is on the Saves page, marked as edited. Restore it there to play with it. The backup "
                  "you started from is still there too.",
                  [] { brls::Application::popActivity(); });
        });
    });
}

void o2n::ui::openSaveEditor(const std::string& gameDir, const std::string& backup,
                             std::function<void()> closed)
{
    // In a box of its own: borealis puts its own + on the outermost view.
    auto* editor = new Editor(backup, std::move(closed));
    editor->setGrow(1.0f);
    brls::Application::pushActivity(new brls::Activity(column({editor})));
    // Not before: what has the focus now gets it back when the editor closes.
    editor->start(gameDir);
}
