// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "work_view.hpp"
#include "tiles.hpp"

#include <algorithm>
#include <utility>

using namespace o2n::ui;

WorkView::WorkView(std::function<void()> then) : brls::Box(brls::Axis::COLUMN), after(std::move(then))
{
    setAlignItems(brls::AlignItems::STRETCH);
    setBackgroundColor(color.background);
    setPadding(40.0f, EDGE, 40.0f, EDGE);

    const auto pressed = [this](brls::View*) {
        press();
        return true;
    };
    registerAction("", brls::BUTTON_B, pressed, true);
    registerAction("", brls::BUTTON_START, pressed, true); // not out of the app in between
}

void WorkView::begin(const std::string& title, const std::string& below, const std::string& label,
                     std::function<void()> toDo, size_t stack)
{
    fill = new brls::Box();
    fill->setHeight(10.0f);
    fill->setCornerRadius(5.0f);
    fill->setBackgroundColor(color.action);
    fill->setWidthPercentage(0.0f);
    brls::Box* const track = column({fill});
    track->setCornerRadius(5.0f);
    track->setBackgroundColor(color.main.soft);
    place(color.main, Scene::Hills, title, below, label, spaced(20.0f, track));

    work = std::move(toDo);
    pthread_attr_t how;
    pthread_attr_init(&how);
    if (stack)
        pthread_attr_setstacksize(&how, stack);
    const auto run = [](void* view) -> void* {
        auto* const self = static_cast<WorkView*>(view);
        self->work();
        self->over = true;
        return nullptr;
    };
    working = pthread_create(&worker, &how, run, this) == 0;
    pthread_attr_destroy(&how);
    if (working)
        stayAwake(true);
    timer.setCallback([this] { tick(); });
    timer.start(100);
}

void WorkView::finish()
{
    timer.stop();
    if (!working)
        return;
    pthread_join(worker, nullptr);
    working = false;
    stayAwake(false);
}

void WorkView::place(const Surface& on, Scene scene, const std::string& words, const std::string& below,
                     const std::string& label, brls::View* more)
{
    brls::View* const old = getChildren().empty() ? nullptr : getChildren().front();
    brls::Box* const all  = column();
    all->setBackgroundColor(on.fill);
    all->setCornerRadius(26.0f);
    all->setPadding(44.0f, 52.0f, 40.0f, 52.0f);
    all->setGrow(1.0f);
    line      = spaced(12.0f, wrapped(below, 22.0f, on.soft));
    theButton = button(label, ButtonKind::Primary, [this] { press(); }, 260.0f);
    all->addView(new ConsolePicture(300.0f, scene));
    all->addView(gapFiller());
    all->addView(headline(words, 42.0f, on.ink));
    all->addView(line);
    if (more)
        all->addView(more);
    all->addView(spaced(28.0f, row({theButton})));
    addView(all);
    if (!old)
        return;
    brls::Application::giveFocus(theButton);
    removeView(old);
}

void WorkView::show(bool good, const std::string& title, const std::string& text)
{
    place(good ? color.main : color.warm, good ? Scene::Hills : Scene::Question, title, text,
          good ? "Done" : "Close", nullptr);
}

void WorkView::setPart(uint64_t done, uint64_t total)
{
    if (total > 0)
        fill->setWidthPercentage(100.0f * static_cast<float>(std::min(done, total)) / static_cast<float>(total));
}

void WorkView::tick()
{
    if (working && !over)
        return refresh();
    finish();
    if (over)
        ended();
    else // there was no thread
        show(false, "Not Enough Memory", "Close PKP2NX, open it again, then try once more.");
}

void WorkView::press()
{
    if (working)
        pressed();
    else
        brls::Application::popActivity(brls::TransitionAnimation::FADE, after);
}
