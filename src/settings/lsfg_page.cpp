// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The screen while the frame generation files are made. How they are made is lsfg_make.cpp's.

#include "games.hpp"
#include "lsfg_make.hpp"
#include "screens.hpp"
#include "work_view.hpp"

#include <algorithm>
#include <functional>
#include <string>
#include <utility>

using namespace o2n::ui;
namespace lsfg = o2n::lsfg;

namespace
{

class LsfgView : public WorkView
{
  public:
    explicit LsfgView(std::function<void()> then) : WorkView(std::move(then))
    {
        begin("Making the Frame Generation Files", "Reading Lossless.dll", "Please Wait", [this] {
            o2n_ui_work_behind();
            // The second one is where other Switch projects have it.
            outcome = lsfg::make({{onCard("lsfg/Lossless.dll"), "sdmc:/config/lsfg/Lossless.dll"},
                                  onCard("lsfg/cache")},
                                 progress, [](const std::string& words) { logLine("lsfg", words); });
        }, lsfg::STACK);
        theButton->setState(brls::ButtonState::DISABLED);
    }

    ~LsfgView() override
    {
        progress.cancel = true;
        finish();
    }

  private:
    lsfg::Progress progress;
    lsfg::Outcome outcome;

    void refresh() override
    {
        lsfg::watchMemory(progress);
        const unsigned done = progress.done, total = progress.total;
        setPart(done, total);
        if (total)
            line->setText("Shader " + std::to_string(std::min(done + 1, total)) + " of " +
                          std::to_string(total) + ". Keep PKP2NX open and the console on");
    }

    void pressed() override {} // it takes less time than an explanation

    void ended() override { show(outcome.good, outcome.title, outcome.text); }
};

} // namespace

void o2n::ui::makeLsfgFiles(std::function<void()> then)
{
    const auto start = [then = std::move(then)] {
        brls::Application::pushActivity(new brls::Activity(new LsfgView(then)));
    };
    refreshApp();
    if (runningGame())
        askToEndGame("The game is still open. It uses these files, and the memory that making them takes.", start);
    else
        start();
}
