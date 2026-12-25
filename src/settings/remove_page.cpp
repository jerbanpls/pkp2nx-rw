// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "games.hpp"
#include "kit.hpp"
#include "screens.hpp"

#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <vector>

extern "C" {
#include "o2n/remove.h"
}

namespace o2n::ui
{
namespace
{

std::string gameTitleName(const Game& game)
{
    if (!game.hasInfo || !game.info)
        return {};
    char buf[O2N_NAME_MAX] = {};
    o2n_title_file_name(game.info->name, game.folder.c_str(), buf, sizeof(buf));
    return buf;
}

std::string shortenPath(const Game& game, const std::string& full)
{
    std::string gdir = game.dir() + "/";
    if (full.compare(0, gdir.size(), gdir) == 0)
        return full.substr(gdir.size());
    std::string rdir = root() + "/";
    if (full.compare(0, rdir.size(), rdir) == 0)
        return full.substr(rdir.size());
    return full;
}

std::string formatPartNote(const Game& game, const O2nRemovePlan& plan)
{
    std::string out;
    uint32_t limit = plan.count < 4 ? plan.count : 4;
    for (uint32_t i = 0; i < limit; ++i)
    {
        if (i > 0)
            out += ", ";
        out += shortenPath(game, plan.t[i].path);
    }
    if (plan.count > 4)
        out += " and " + std::to_string(plan.count - 4) + " more";
    return out;
}

std::string formatUninstallList(const Game& game, const O2nRemovePlan& plan)
{
    if (plan.count == 0)
        return "games/" + game.folder;
    std::string out;
    for (uint32_t i = 0; i < plan.count; ++i)
    {
        if (i > 0)
            out += " and ";
        out += shortenPath(game, plan.t[i].path);
    }
    return out;
}

// A plan is about 80 KiB: it stays off the stack and is shared, not copied.
using PlanPtr = std::shared_ptr<O2nRemovePlan>;

struct ProgressCtx
{
    std::atomic<uint32_t> removed{0};
    std::atomic<bool> done{false};
};

void onRemoveProgress(void* ctx, uint32_t removed)
{
    static_cast<ProgressCtx*>(ctx)->removed.store(removed);
}

// The count on the dialog, refreshed on the UI thread until the job is done.
// It must not wait inside brls::async: borealis has one thread for those
// tasks, and the removal itself needs it.
void showProgress(std::shared_ptr<ProgressCtx> progress, brls::Label* status)
{
    brls::delay(200, [progress, status]() {
        if (progress->done.load())
            return; // the dialog and its label may be gone
        status->setText("Removing (" + std::to_string(progress->removed.load()) + ")");
        showProgress(progress, status);
    });
}

void executeRemoval(const std::string& rootDir, const std::string& folder, const std::string& title,
                    PlanPtr plan, std::function<void(bool, std::string)> onDone)
{
    auto* box = column();
    box->setPadding(40.0f);
    auto* statusLbl = text("Removing", 22.0f);
    box->addView(statusLbl);

    auto* dlg = new brls::Dialog(box);
    dlg->setCancelable(false);
    dlg->open();

    auto progress = std::make_shared<ProgressCtx>();
    brls::async([progress, dlg, rootDir, folder, title, plan, onDone]() {
        char err[O2N_PATH_MAX + 64] = {};
        const O2nRemoveGame target = { rootDir.c_str(), folder.c_str(), title.c_str() };
        bool ok = o2n_remove_run(&target, plan.get(), onRemoveProgress, progress.get(), err,
                                 sizeof(err)) == 0;
        progress->done.store(true); // before the dialog closes
        std::string errMsg(err);
        brls::sync([dlg, ok, errMsg, onDone]() {
            dlg->close([ok, errMsg, onDone]() {
                if (onDone)
                    onDone(ok, errMsg);
            });
        });
    });
    showProgress(progress, statusLbl);
}

class RemovePage : public Page
{
  public:
    explicit RemovePage(int index) : gameIndex(index)
    {
        Game& game   = games()[gameIndex];
        folderName   = game.folder;
        displayTitle = game.displayName();
        titleName    = gameTitleName(game);
        rootDir      = root();

        content->addView(section("On the SD card"));

        auto partPlan     = std::make_shared<O2nRemovePlan>();
        uint32_t rowCount = 0;
        for (unsigned part = 0; part < O2N_RM_PARTS; ++part)
        {
            char err[256] = {};
            const O2nRemoveGame target = removeTarget();
            if (o2n_remove_plan(&target, O2N_RM_BIT(part), partPlan.get(), err, sizeof(err)) != 0)
            {
                content->addView(text(err, 19.0f));
                return;
            }
            if (partPlan->count == 0)
                continue;

            ++rowCount;
            Setting& s = rows.emplace_back();
            auto* cell = new brls::BooleanCell();
            cell->init(o2n_remove_title(part), false, [this, part](bool on) {
                uint32_t bit = O2N_RM_BIT(part);
                if (on)
                    selectedBits |= bit;
                else
                    selectedBits &= ~bit;
            });
            s.cell = cell;
            addSetting(content, s);
            setNote(s, formatPartNote(game, *partPlan));
        }

        if (rowCount == 0)
        {
            content->addView(note("Nothing to remove", 17.0f));
            return;
        }

        auto* r = row();
        r->setMarginTop(24.0f);
        auto* btn = button("Remove", ButtonKind::Danger, [this]() { onRemoveClicked(); });
        btn->setWidth(240.0f);
        r->addView(btn);
        content->addView(r);
    }

  private:
    int gameIndex = 0;
    std::string rootDir;
    std::string folderName;
    std::string displayTitle;
    std::string titleName;
    uint32_t selectedBits = 0;
    std::deque<Setting> rows;

    // Points into this page's own strings.
    O2nRemoveGame removeTarget() const
    {
        return { rootDir.c_str(), folderName.c_str(), titleName.c_str() };
    }

    void onRemoveClicked()
    {
        if (selectedBits == 0)
        {
            toast("Choose what to remove");
            return;
        }

        std::string msg = "Remove from " + displayTitle + "?\n";
        for (unsigned part = 0; part < O2N_RM_PARTS; ++part)
        {
            if (selectedBits & O2N_RM_BIT(part))
                msg += std::string("\n") + o2n_remove_title(part);
        }

        confirm(msg, "Remove",
                [this]() {
                    auto plan = std::make_shared<O2nRemovePlan>();
                    char err[O2N_PATH_MAX + 64] = {};
                    const O2nRemoveGame target = removeTarget();
                    if (o2n_remove_plan(&target, selectedBits, plan.get(), err, sizeof(err)) != 0)
                    {
                        alert("Couldn't remove", err);
                        return;
                    }
                    int idx = gameIndex;
                    executeRemoval(rootDir, folderName, titleName, plan,
                                   [idx](bool ok, const std::string& runErr) {
                                       brls::Application::popActivity(
                                           brls::TransitionAnimation::FADE,
                                           [idx, ok, runErr]() {
                                               reloadTabs(idx);
                                               if (ok)
                                                   toast("Removed");
                                               else
                                                   alert("Couldn't remove everything",
                                                         runErr + "\n\nRemove again to go on.");
                                           });
                                   });
                });
    }
};

void startUninstall(int index)
{
    Game& game          = games()[index];
    std::string rootDir = root();
    std::string folder  = game.folder;
    std::string title   = gameTitleName(game);
    std::string display = game.displayName();

    auto plan           = std::make_shared<O2nRemovePlan>();
    char err[O2N_PATH_MAX + 64] = {};
    const O2nRemoveGame target = { rootDir.c_str(), folder.c_str(), title.c_str() };
    if (o2n_remove_plan(&target, O2N_RM_BIT(O2N_RM_GAME), plan.get(), err, sizeof(err)) != 0)
    {
        alert("Couldn't uninstall", err);
        return;
    }

    std::string what = formatUninstallList(game, *plan);
    std::string msg  = "Uninstall " + display + "?\n\nDeletes " + what + " on the SD card.";
    confirm(msg, "Uninstall",
            [index, rootDir, folder, title, plan]() {
                executeRemoval(rootDir, folder, title, plan,
                               [index](bool ok, const std::string& runErr) {
                                   reloadTabs(index);
                                   if (ok)
                                       alert("Uninstalled",
                                             "Delete the title in System Settings > Data "
                                             "Management.");
                                   else
                                       alert("Couldn't uninstall everything",
                                             runErr + "\n\nUninstall again to go on.");
                               });
            });
}

} // namespace

brls::View* removeCard(int index)
{
    auto* c = card();
    c->addView(note("Delete this game's files on the SD card", 17.0f));

    auto* r = row();
    r->setMarginTop(14.0f);

    auto* rmBtn = button("Remove files", ButtonKind::Plain, [index]() {
        auto* frame = new brls::AppletFrame(new RemovePage(index));
        frame->setTitle("Remove from " + games()[index].displayName());
        brls::Application::pushActivity(new brls::Activity(frame));
    });
    rmBtn->setWidth(240.0f);
    r->addView(rmBtn);

    auto* unBtn = button("Uninstall game", ButtonKind::Danger, [index]() { startUninstall(index); });
    unBtn->setWidth(240.0f);
    unBtn->setMarginLeft(16.0f);
    r->addView(unBtn);

    c->addView(r);
    return c;
}

} // namespace o2n::ui
