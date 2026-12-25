// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// Deletes parts of a game, or all of it. Which files belong to a part, and what may be deleted at
// all, is decided in o2n/remove.h; here the player is asked and told.

#include "games.hpp"
#include "kit.hpp"
#include "screens.hpp"

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

extern "C" {
#include "o2n/remove.h"
}

// Defined by their full names: what does not match the header does not compile.
using namespace o2n::ui;

namespace
{

// A path as it is shown: from the game's folder on, else from the PKP2NX folder on.
std::string shortPath(const Game& game, const std::string& full)
{
    for (const std::string& start : {game.dir + "/", onCard("")})
        if (full.compare(0, start.size(), start) == 0)
            return full.substr(start.size());
    return full;
}

// Some files of a game that are to go. Large (a plan is about 80 KiB), so there is only one,
// shared by the question, the thread that deletes and the dialog that counts.
struct Job
{
    explicit Job(const Game& of)
        : game(of), root(o2n_ui_root()), title(of.info ? titleOf(of) : "")
    {
    }

    // Finds the files of these parts. False, with the reason in `problem`, when it cannot.
    bool find(uint32_t parts)
    {
        const O2nRemoveGame whose = target();
        return o2n_remove_plan(&whose, parts, &plan, problem, sizeof(problem)) == 0;
    }

    // Deletes them; on the background thread.
    bool run()
    {
        const O2nRemoveGame whose = target();
        const auto count          = [](void* job, uint32_t gone) {
            static_cast<Job*>(job)->removed = gone;
        };
        return o2n_remove_run(&whose, &plan, count, this, problem, sizeof(problem)) == 0;
    }

    // The first `most` files in words, with this between them.
    std::string list(const char* between, uint32_t most) const
    {
        std::string out;
        for (uint32_t i = 0; i < plan.count && i < most; ++i)
            out += (i ? between : "") + shortPath(game, plan.t[i].path);
        return out;
    }

    const Game game;
    O2nRemovePlan plan{};
    char problem[O2N_PATH_MAX + 64] = {};
    // Written while deleting, read by the dialog.
    std::atomic<uint32_t> removed{0};
    std::atomic<bool> done{false};

  private:
    const std::string root;  // of the card, as it was when the job was made
    const std::string title; // the name its files in install/ have

    static std::string titleOf(const Game& game)
    {
        char name[O2N_NAME_MAX] = {};
        o2n_title_file_name(game.info->name, game.folder.c_str(), name, sizeof(name));
        return name;
    }

    // Points into this job's own strings.
    O2nRemoveGame target() const
    {
        return {root.c_str(), game.folder.c_str(), title.c_str()};
    }
};

using JobPtr = std::shared_ptr<Job>;

// The count on the dialog, refreshed on the UI thread until the job is done.
// It must not wait inside brls::async: borealis has one thread for those
// tasks, and the removal itself needs it.
void keepCounting(const JobPtr& job, brls::Label* status)
{
    brls::delay(200, [job, status] {
        if (job->done)
            return; // the dialog and its label may be gone
        status->setText("Removing (" + std::to_string(job->removed) + ")");
        keepCounting(job, status);
    });
}

// Deletes behind a dialog that cannot be closed, then calls `after` with whether all went.
void carryOut(const JobPtr& job, std::function<void(bool)> after)
{
    brls::Label* const status = text("Removing", 22.0f);
    brls::Box* const inside   = column({status});
    inside->setPadding(40.0f);

    auto* dialog = new brls::Dialog(inside);
    dialog->setCancelable(false);
    dialog->open();

    brls::async([job, dialog, after] {
        const bool all = job->run();
        job->done      = true; // before the dialog closes
        brls::sync([dialog, all, after] { dialog->close([all, after] { after(all); }); });
    });
    keepCounting(job, status);
}

// The page behind "Remove files": a switch for each part that is there.
class RemovePage : public Page
{
  public:
    RemovePage(const Game& of, int itsTab) : game(of), tab(itsTab)
    {
        add({section("On the SD card")});

        const auto look = std::make_shared<Job>(game);
        for (unsigned part = 0; part < O2N_RM_PARTS; ++part)
        {
            if (!look->find(O2N_RM_BIT(part)))
            {
                add({text(look->problem, 19.0f)});
                return;
            }
            if (look->plan.count > 0)
                addPart(part, *look);
        }
        if (switches.empty())
            add({note("Nothing to remove", 17.0f)});
        else
            add({spaced(24.0f, row({button("Remove", ButtonKind::Danger, [this] { ask(); },
                                           240.0f)}))});
    }

  private:
    const Game game;
    const int tab;
    std::vector<std::pair<unsigned, brls::BooleanCell*>> switches; // by part

    void addPart(unsigned part, const Job& found)
    {
        constexpr uint32_t SHOWN = 4;

        auto* cell = new brls::BooleanCell();
        cell->init(o2n_remove_title(part), false, [](bool) {}); // read when "Remove" is pressed
        switches.emplace_back(part, cell);

        auto* setting     = new Setting(cell);
        std::string files = found.list(", ", SHOWN);
        if (found.plan.count > SHOWN)
            files += " and " + std::to_string(found.plan.count - SHOWN) + " more";
        setting->say(files);
        add({setting});
    }

    void ask()
    {
        uint32_t parts = 0;
        std::string names;
        for (const auto& [part, cell] : switches)
        {
            if (!cell->isOn())
                continue;
            parts |= O2N_RM_BIT(part);
            names += std::string("\n") + o2n_remove_title(part);
        }
        if (parts == 0)
            return toast("Choose what to remove");
        confirm("Remove from " + game.displayName() + "?\n" + names, "Remove",
                [this, parts] { begin(parts); });
    }

    void begin(uint32_t parts)
    {
        const auto job = std::make_shared<Job>(game);
        if (!job->find(parts))
            return alert("Couldn't remove", job->problem);
        carryOut(job, [job, tab = tab](bool all) {
            // This page is gone from here on.
            brls::Application::popActivity(brls::TransitionAnimation::FADE, [job, tab, all] {
                reloadTabs(tab);
                if (all)
                    toast("Files removed");
                else
                    alert("Couldn't remove everything",
                          std::string(job->problem) + "\n\nRemove again to go on.");
            });
        });
    }
};

void uninstall(const Game& game, int tab)
{
    const auto job = std::make_shared<Job>(game);
    if (!job->find(O2N_RM_BIT(O2N_RM_GAME)))
        return alert("Couldn't uninstall", job->problem);

    std::string what = job->list(" and ", O2N_RM_TARGET_MAX);
    if (what.empty())
        what = "games/" + game.folder;
    const auto after = [job, tab](bool all) {
        reloadTabs(tab);
        if (all)
            alert("Uninstalled", "Delete the title in System Settings > Data Management.");
        else
            alert("Couldn't uninstall everything",
                  std::string(job->problem) + "\n\nUninstall again to go on.");
    };
    confirm("Uninstall " + game.displayName() + "?\n\nDeletes " + what + " on the SD card.",
            "Uninstall", [job, after] { carryOut(job, after); });
}

} // namespace

brls::View* o2n::ui::removeCard(const Game& game, int tab)
{
    const auto openPage = [game, tab] {
        auto* frame = new brls::AppletFrame(new RemovePage(game, tab));
        frame->setTitle("Remove from " + game.displayName());
        brls::Application::pushActivity(new brls::Activity(frame));
    };
    brls::Button* const all = button("Uninstall game", ButtonKind::Danger,
                                     [game, tab] { uninstall(game, tab); }, 240.0f);
    all->setMarginLeft(16.0f);
    return card({
        note("Delete this game's files on the SD card", 17.0f),
        spaced(14.0f, row({button("Remove files", ButtonKind::Plain, openPage, 240.0f), all})),
    });
}
