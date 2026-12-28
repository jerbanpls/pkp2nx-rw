// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The save editor's screen: backs the save up, opens the backup, goes from page to page, saves the
// changed copy, and puts it in the game when the player wants that.
// It keeps a short log (pokohexnx.log in the logs folder, sent only with Send logs): the save's
// version, the checks as numbers, and which fields changed; never names or values.

#include "editor.hpp"

#include "../save_editor/tables_build.hpp"

#include <cstring>
#include <exception>
#include <utility>

#ifdef __SWITCH__
#include <switch.h>
#endif

using namespace o2n::ui;
namespace save  = o2n::save;
namespace saves = o2n::saves;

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

brls::View* waitingPage(const std::string& what, const std::string& below)
{
    auto* page = new Page();
    page->add({card({text(what, 24.0f), spaced(8.0f, note(below, 19.0f))})});
    return page;
}

// One line of a question; the names of a whole wheel are longer than that.
std::string shortened(const std::string& words)
{
    size_t end = 60;
    if (words.size() <= end)
        return words;
    while (end > 0 && (static_cast<unsigned char>(words[end]) & 0xC0) == 0x80)
        --end; // not in the middle of a letter
    return words.substr(0, end) + "...";
}

} // namespace

Editor::Editor(const Game& game, const o2n::saves::Backup& backup, const std::optional<O2nUiPlayer>& whose,
               std::function<void()> then)
    : gameDir(game.dir), saved(savesOf(game)), likely(backup.player), player(whose), closed(std::move(then))
{
    known->backup = backup.path;
    registerAction("", brls::BUTTON_B, [this](brls::View*) { return goBack(); }, true, false,
                   brls::SOUND_BACK);
    registerAction("", brls::BUTTON_X, [this](brls::View*) {
        if (session && now != Topic::Changes)
        {
            before = now;
            open(Topic::Changes);
        }
        return true;
    }, true);
    registerAction("", brls::BUTTON_Y, [this](brls::View*) {
        undo();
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

// A backup of the save first, unless it is about a backup.
void Editor::start()
{
    if (!player)
        return readBackup();
    clear();
    put("Save Editor", "", waitingPage("Backing Up Your Save First",
                                       "This can take half a minute. Keep this app open."), {});
    brls::Application::blockInputs(true);
    stayAwake(true);
    // The buttons are off, so nothing takes this page away before it is over.
    brls::async([this] {
        saves::Answer answer;
        if (saves::lookForCutOff(saved).is == saves::CutOff::Is::Open)
            answer = {false, "Finish the Restore First",
                      "A restore of this save didn't get to its end. Open Saves: it asks you how to go on."};
        else
            answer = saves::backUp(saved, *player, [](const std::string&) {});
        brls::sync([this, answer] {
            stayAwake(false);
            brls::Application::unblockInputs();
            if (!answer.done)
                return leaveWith(answer.title, answer.text);
            known->backup = answer.path;
            readBackup();
        });
    });
}

// Says how it ended, and closes the editor.
void Editor::leaveWith(const std::string& title, const std::string& why)
{
    alert(title, why, [] { brls::Application::popActivity(); });
}

// The names first (made on the console the first time), then the backup.
void Editor::readBackup()
{
    clear();
    put("Save Editor", "", waitingPage("Getting the Names from Your Game Files",
                                       "The first time this can take a minute."), {{"B", "Back"}});
    brls::async([this, known = known, gameDir = gameDir, from = known->backup] {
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
        return leaveWith("Couldn't Open This Backup", problem + "\n\nNothing was changed.");
    }
    editorLog(std::string("open: save version ") + session->common().layout().label + ", names " +
              (names().loaded() ? names().tables().language : std::string("none")));
    for (const save::LayoutCheck& check : session->checks())
        editorLog(std::string("check ") + check.group + (check.ok ? " ok: " : " MISMATCH: ") + check.detail);
    show(Topic::Start);
    if (!names().loaded())
        alert("Names Aren't Available",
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
        hints.insert(hints.begin(), {"L / R", "Other Page"});
    if (session->can_undo())
        hints.push_back({"Y", "Undo"});
    if (topic != Topic::Changes && topic != Topic::Start)
        hints.push_back({"X", "Changes"});
    hints.push_back({"+", "Exit"});
    put(titleOf(*this, topic), "", makeEditorPage(*this, topic), hints);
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
    say(count == 0   ? "Your save is not changed until you say so"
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
        open(now == Topic::Changes ? before : above(*this, now));
    return true;
}

// Takes back the last change, on whatever page it was made.
void Editor::undo()
{
    if (!session)
        return;
    if (!session->can_undo())
        return toast("Nothing to undo");
    std::string what;
    if (edit([&what](save::EditSession& of) { what = of.undo(); }))
    {
        toast("Undone: " + what);
        again();
    }
}

bool Editor::turn(int step)
{
    if (!session)
        return true;
    const int sheets = sheetsOf(*this, now);
    if (sheets > 1)
    {
        sheet[now] = (sheetOf(now) + step + sheets) % sheets;
        place.erase(now);
        again();
    }
    return true;
}

int Editor::sheetOf(Topic topic) const
{
    const auto open = sheet.find(topic);
    return open == sheet.end() ? 0 : open->second;
}

std::string Editor::wordsOf(Topic topic) const
{
    const auto words = wanted.find(topic);
    return words == wanted.end() ? "" : words->second;
}

void Editor::fromTheTop(Topic topic)
{
    sheet.erase(topic);
    wanted.erase(topic);
    place.erase(topic);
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
        alert("Not Changed", e.what());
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

void Editor::takeBack(const save::PendingChange& change)
{
    std::vector<std::string> with;
    if (!edit([&](save::EditSession& of) { with = of.goes_with(change.key); }))
        return;
    std::string question = "Undo this change?\n\n" + shortened(change.what);
    if (!with.empty())
        question += "\n\nThis changes with it:";
    constexpr size_t SHOWN = 3;
    for (size_t i = 0; i < with.size() && i < SHOWN; ++i)
        question += "\n" + shortened(with[i]);
    if (with.size() > SHOWN)
        question += "\nand " + std::to_string(with.size() - SHOWN) + " more";
    askFirst(question, "Undo", [this, key = change.key] {
        if (edit([&key](save::EditSession& of) { of.drop(key); }))
            again();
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
        std::string problem, copy;
        try
        {
            copy = session->save_copy();
        }
        catch (const std::exception& e)
        {
            problem = e.what();
        }
        brls::sync([this, problem, copy] {
            stayAwake(false);
            brls::Application::unblockInputs();
            editorLog(problem.empty() ? "saved a new backup" : "save failed: " + problem);
            sayChanges();
            if (!problem.empty())
            {
                alert("Not Saved", problem);
                return guardTop();
            }
            show(now); // the changes are none any more
            askToUse(copy);
        });
    });
}

// ---- Into the game ----

void Editor::askToUse(const std::string& copy)
{
    const auto later = [] {
        toast("Your edited save is on the Saves page");
        brls::Application::popActivity();
    };
    const std::string warning = tooNewFor(copy);
    decide("Your changes are saved. Use this save in the game now?\n\n" +
               (warning.empty() ? "Your current save is backed up first." : warning),
           "Not Now", later, "Use It", [this, copy] {
               withGameClosed(saved, [this, copy] {
                   if (player)
                       return use(copy, *player);
                   withPlayer(saved, "Use it for which player?", likely,
                              [this, copy](const O2nUiPlayer& of, const std::string&) { use(copy, of); });
               });
           });
    guardTop();
}

void Editor::use(const std::string& copy, const O2nUiPlayer& of)
{
    clear();
    put("Save Editor", "", waitingPage("Putting Your Edited Save in the Game",
                                       "This can take half a minute. Keep this app open."), {});
    brls::Application::blockInputs(true);
    stayAwake(true);
    brls::async([this, copy, of] {
        const saves::Answer answer = saves::restore(saved, copy, of, [](const std::string&) {});
        brls::sync([this, answer] {
            stayAwake(false);
            brls::Application::unblockInputs();
            if (!answer.done)
                return leaveWith(answer.title, answer.text);
            leaveWith("Your Edited Save Is in the Game",
                      "Start the game to play with it. Your save from before is on the Saves page.");
        });
    });
}

void o2n::ui::openSaveEditor(const Game& game, const saves::Backup& backup,
                             const std::optional<O2nUiPlayer>& player, std::function<void()> closed)
{
    // In a box of its own: borealis puts its own + on the outermost view.
    auto* editor = new Editor(game, backup, player, std::move(closed));
    editor->setGrow(1.0f);
    brls::Application::pushActivity(new brls::Activity(column({editor})));
    // Not before: what has the focus now gets it back when the editor closes.
    editor->start();
}
