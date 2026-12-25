// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

// The Saves page: the backups on the console and here, and the ways between the two.

#include "cards.hpp"
#include "connection.hpp"
#include "desk.hpp"
#include "engine.hpp"
#include "pick.hpp"
#include "saves.hpp"
#include "screens.hpp"
#include "tasks.hpp"
#include "widgets.hpp"

#include <algorithm>
#include <ctime>
#include <memory>
#include <string>
#include <vector>

using namespace o2n;
using namespace o2n::gui;

namespace
{

// One backup, wherever it is.
struct Backup
{
    std::string name;
    double bytes = 0, time = 0;
    std::string cardPath; // empty: not on the card, as far as is known
    bool jksv = false;    // there it is in JKSV's folder
    bool here = false;
};

std::string dayAndTime(double at)
{
    const auto then = static_cast<std::time_t>(at);
    if (then <= 0)
        return "Unknown date";
    const auto dayOf = [](std::time_t t)
    {
        char day[48];
        std::strftime(day, sizeof(day), "%B %d, %Y", std::localtime(&t));
        return std::string(day);
    };
    const std::time_t now = std::time(nullptr);
    const std::string day = dayOf(then);
    char hour[16];
    std::strftime(hour, sizeof(hour), "%I:%M %p", std::localtime(&then));
    const std::string clock = hour[0] == '0' ? hour + 1 : hour;
    return (day == dayOf(now) ? "Today" : day == dayOf(now - 24 * 60 * 60) ? "Yesterday" : day) + ", " + clock;
}

// The newest list there is of both sides, the last one made first.
std::vector<Backup> backups()
{
    const Task &both = task("saves"), &here = task("saves-here");
    std::vector<Backup> all;
    for (const json::Value& row : both.result["card"].list())
        all.push_back({row["name"].str(), row["bytes"].num(), row["time"].num(), row["path"].str(),
                       row["place"].str() == "jksv", row["kept"].truthy()});
    const bool newer = here.ok && here.finished > both.finished;
    for (const json::Value& row : (newer ? here : both).result["here"].list())
    {
        const std::string name = row["name"].str();
        const double bytes     = row["bytes"].num();
        const auto same        = std::find_if(all.begin(), all.end(), [&](const Backup& b)
                                              { return b.name == name && b.bytes == bytes; });
        if (same == all.end())
            all.push_back({name, bytes, row["time"].num(), "", false, true});
        else
            same->here = true;
    }
    std::stable_sort(all.begin(), all.end(), [](const Backup& a, const Backup& b) { return a.time > b.time; });
    return all;
}

bool cardRead() { return task("saves").result.has("card"); }

class SavesTab : public brls::Box
{
  public:
    SavesTab() : brls::Box(brls::Axis::COLUMN)
    {
        const desk::Page page(this);
        desk::PageHead head(page.header, "Saves");
        head.addBack(goBack, "Back");
        head.actions->addView(desk::button("Show in folder", desk::Kind::Secondary, [] { openFolder(savesDir()); }));

        auto* columns = desk::add(page.column, new desk::Columns(900.0f, 0.0f));
        buildTile(columns->main);
        list = desk::vbox();
        columns->side->addView(list);

        listener = tasksChanged().listen(
            [this](const std::string& key)
            {
                // The engine's greeting comes with its first answer, whatever that is about.
                if (key.empty() || key == "doctor" || key == "saves-here" || isCardTask(key))
                    refresh();
                // Stopped or failed on the way: what was copied until then is here.
                const Task& t = task("saves");
                if (key == "saves" && t.ran && !t.running && !t.ok && !running("saves-here"))
                    listSavesHere();
            });
        if (savesOffered())
        {
            listSavesHere();
            if (consoleReach() == Reach::Good && !cardBusy())
                listSaves();
        }
        refresh();
    }

  private:
    void buildTile(brls::Box* column)
    {
        const ui::Surface& on = ui::color.sea;
        auto* tile            = desk::plate(on);
        tile->setMinHeight(330.0f);
        tile->addView(new ui::MarkPicture(56.0f, ui::Mark::Save, on.ink));
        tile->addView(desk::spacer());
        tile->addView(new desk::Text("Copy your backups to this PC", 24.0f, on.ink, desk::Face::SemiBold));
        say = desk::add(tile, new desk::Text("", 15.0f, on.soft), desk::gap::s);
        bar = desk::add(tile, new desk::TileProgress(on), desk::gap::l);

        auto* row = desk::hbox();
        fetch     = desk::button("Copy new backups", desk::Kind::Primary, [] { fetchSaves(); });
        row->addView(fetch);
        look = desk::add(row, new desk::QuietButton("Look on the Switch", on, listSaves), desk::gap::s);
        halt = desk::add(row, new desk::QuietButton("Stop", on, [] { stopTask("saves"); }), desk::gap::s);
        desk::add(tile, row, desk::gap::l);
        column->addView(tile);

        problem = desk::add(column, new Problem(), desk::gap::m);
        connect = desk::add(column,
                            desk::button("Set up the connection", desk::Kind::Secondary, [] { goTo(Screen::Console); }),
                            desk::gap::m);

        auto* first = desk::add(column, desk::panel(), desk::gap::l);
        before      = new desk::Check("Copy new backups here before each copy to the Switch", settings().savesFirst == "on",
                                      [](bool on)
                                      {
                                          settings().savesFirst = on ? "on" : "";
                                          saveSettings();
                                      });
        first->addView(before);
        desk::add(first, desk::caption("If that fails, the copy does not start, so nothing on the Switch changes."),
                  desk::gap::s);

        auto* fresh = desk::add(column, desk::panel(), desk::gap::l);
        fresh->addView(desk::heading("Back up your save now"));
        sayAsk = desk::add(fresh, desk::body(""), desk::gap::s);
        ask    = desk::add(fresh, desk::button("Make a backup", desk::Kind::Secondary, [] { askForSave(true); }),
                           desk::gap::m);
        unask  = desk::add(fresh, desk::button("Never mind", desk::Kind::Secondary, [] { askForSave(false); }),
                           desk::gap::m);
        for (auto* one : {ask, unask})
            one->setAlignSelf(brls::AlignSelf::FLEX_START);
    }

    void refresh()
    {
        const Task& t             = task("saves");
        const bool offered        = savesOffered();
        const std::string missing = consoleReason();
        const bool free           = offered && missing.empty() && !cardBusy();
        const auto all            = backups();

        fetch->setEnabled(free);
        look->setEnabled(free);
        before->setEnabled(offered);
        const bool asked = t.result["asked"].truthy();
        sayAsk->setText(asked ? "Now close the game and open PKP2NX on your Switch. It makes the backup there. "
                                "Then come back here and copy it to this PC."
                              : "Only your Switch can read the save in use. This leaves it a request: the next time "
                                "you open PKP2NX there, it makes the backup.");
        ask->setEnabled(free && savesManaged());
        unask->setEnabled(free);
        showIf(ask, !asked);
        showIf(unask, asked);
        showIf(fetch, !t.running);
        showIf(look, !t.running);
        showIf(halt, t.running);
        showIf(bar, t.running);
        if (t.running)
            bar->set(t.progress.share(), t.stopAsked ? "Stopping\u2026" : progressText(t.progress, "Connecting\u2026"));
        say->setText(status(t, offered, missing, all));
        problem->set(t.ran && !t.running && !t.ok && t.trouble.code != "stopped" ? &t : nullptr);
        showIf(connect, !missing.empty());
        fillList(all, free);
    }

    static std::string status(const Task& t, bool offered, const std::string& missing, const std::vector<Backup>& all)
    {
        if (!offered)
            return protocolMinor() > 0 ? "The PKP2NX version in use can't do this yet. Update it under Setup."
                                       : "Starting\u2026";
        if (!missing.empty())
            return missing;
        const auto count = [](size_t n) { return std::to_string(n) + (n == 1 ? " backup" : " backups"); };
        if (t.ok && !t.running && !t.result["sent"].isNull())
            return "Sent. Restore it in the PKP2NX app on your Switch, under Saves.";
        const Task& here = task("saves-here");
        if (const Task& last = here.finished > t.finished ? here : t;
            last.ok && !t.running && !last.result["deleted"].isNull())
            return "Deleted.";
        if (t.ok && !t.running && t.result.has("copied"))
        {
            const size_t got = t.result["copied"].size(), bad = t.result["damaged"].size();
            std::string text = got ? count(got) + " copied and checked." : "No new backups.";
            if (bad)
                text += " " + count(bad) + (bad == 1 ? " is" : " are") + " damaged and not copied.";
            return text;
        }
        if (!cardRead())
            return "PKP2NX and JKSV backups on your Switch, copied and checked.";
        const auto fresh = std::count_if(all.begin(), all.end(), [](const Backup& b) { return !b.here; });
        const std::string left =
            fresh ? count(static_cast<size_t>(fresh)) + " only on your Switch." : "Every backup on your Switch is here too.";
        return !t.running && t.trouble.code == "stopped" ? "Stopped. " + left : left;
    }

    static std::string whereIs(const Backup& b)
    {
        if (b.cardPath.empty())
            return cardRead() ? "Only on this PC" : "On this PC";
        const std::string by = b.jksv ? ", made by JKSV" : "";
        return (b.here ? "On the Switch and on this PC" : "Only on the Switch") + by;
    }

    void fillList(const std::vector<Backup>& all, bool free)
    {
        std::string looks = free ? "free" : "busy";
        for (const Backup& b : all)
            looks += "\n" + b.name + "|" + dayAndTime(b.time) + "|" + whereIs(b);
        if (looks == listed)
            return;
        listed = looks;
        desk::clear(list);
        if (all.empty())
        {
            auto* none = desk::plate(ui::color.quiet);
            none->addView(new desk::Text("No backups here yet", desk::size::lead, ui::color.quiet.ink, desk::Face::SemiBold));
            desk::add(none, new desk::Text("They show up here once you copy them from your Switch.", desk::size::body,
                                           ui::color.quiet.soft),
                      desk::gap::xs);
            list->addView(none);
        }
        for (const Backup& b : all)
            desk::add(list, line(b, free), desk::gap::m);
    }

    static brls::Box* line(const Backup& b, bool free)
    {
        const ui::Surface& on = ui::color.quiet;
        auto* card            = desk::plate(on);
        card->setAxis(brls::Axis::ROW);
        card->setAlignItems(brls::AlignItems::CENTER);
        card->setPadding(desk::gap::m, desk::gap::m, desk::gap::m, desk::gap::xl);
        auto* words = desk::vbox();
        words->setWidth(0.0f);
        words->setGrow(1.0f);
        words->addView(new desk::Text(dayAndTime(b.time), desk::size::lead, on.ink, desk::Face::SemiBold));
        desk::add(words, new desk::Text(whereIs(b), 13.0f, on.soft), 2.0f);
        auto* name = new desk::PathText(b.name, desk::size::caption);
        name->ink  = on.soft;
        name->setGrow(0.0f);
        words->addView(name);
        card->addView(words);

        desk::QuietButton* go = nullptr;
        if (!b.here)
            go = new desk::QuietButton("Copy here", on, [path = b.cardPath] { fetchSaves({}, {path}); });
        else if (b.cardPath.empty() && cardRead())
            go = new desk::QuietButton("Send to Switch", on, [name = b.name] { sendSave(name); });
        if (go)
        {
            go->setEnabled(free);
            card->addView(go);
        }
        if (savesManaged())
        {
            auto* remove = new desk::QuietButton("Delete", on, [b] { askToDelete(b); });
            // One that is only here needs no console.
            remove->setEnabled(free || (b.here && !running("saves") && !running("saves-here")));
            card->addView(remove);
        }
        return card;
    }

    static void askToDelete(const Backup& b)
    {
        const std::string which = dayAndTime(b.time) + "\n" + b.name + "\n\n";
        if (b.cardPath.empty() || !b.here)
        {
            const bool only = cardRead();
            return desk::confirm(b.here ? "Delete this backup from this PC?" : "Delete this backup from your Switch?",
                                 which + (only ? "It's the only copy. You can't get it back."
                                               : "You can't get it back."),
                                 "Delete",
                                 [b]
                                 {
                                     if (b.here)
                                         deleteSaveHere(b.name);
                                     else
                                         deleteSaveOnCard(b.cardPath);
                                 },
                                 desk::Care::Destroys);
        }
        const auto where = std::make_shared<int>(0);
        desk::Dialog question{"Delete this backup from where?", which + "What you delete you can't get back.",
                              "Delete",
                              [b, where]
                              {
                                  if (*where == 0)
                                      deleteSaveHere(b.name);
                                  else
                                      deleteSaveOnCard(b.cardPath, *where == 2 ? b.name : "");
                              }};
        question.look    = desk::Kind::Danger;
        question.content = new desk::Segmented({"This PC", "Switch", "Both"}, 0, [where](int i) { *where = i; });
        question.open();
    }

    TaskListener listener;
    desk::Text* say          = nullptr;
    desk::TileProgress* bar  = nullptr;
    desk::Button* fetch      = nullptr;
    desk::QuietButton* look  = nullptr;
    desk::QuietButton* halt  = nullptr;
    desk::Button* connect    = nullptr;
    desk::Button* ask        = nullptr;
    desk::Button* unask      = nullptr;
    desk::Text* sayAsk       = nullptr;
    desk::Check* before      = nullptr;
    Problem* problem         = nullptr;
    brls::Box* list          = nullptr;
    std::string listed; // what the list shows
};

} // namespace

brls::View* gui::makeSavesTab() { return new SavesTab(); }
