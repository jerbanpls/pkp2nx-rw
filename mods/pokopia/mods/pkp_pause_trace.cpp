// SPDX-License-Identifier: GPL-3.0-or-later
// Switch port only: a log-only trace of the pause menu's step machine (2026-12-16), to reuse the game's own Save and Quit popup for a
// Save that keeps playing. Nothing in the game is changed: the hooks are inline and only read.
//
// What it relies on (main 3.0.0, from the disassembly on the PC):
//  * 0x10d13f8 (menu, step, flag) sets the menu's step: +164 the step now, +168 the one before. Hook at 0x10d1410 (after its prologue):
//    x0 the menu, w1 the new step, w2 the flag, x30 the caller.
//  * 0x10d1710 (menu) runs the step each frame (a switch on +164, steps 1..31). Its Save and Quit branch: 0x10d189c asks whether action
//    14 is allowed, then 0x10d18c8 asks the autosave to save now and the menu goes to step 3, which waits and leaves for the title.
#include <atomic>
#include <cstdint>

#include "core/pkp_feature.h"
#include "core/pkp_guest.h"
#include "nxrt/log.h"

namespace nxrt::games::pkp {
namespace {

constexpr const char* kTag = "pkp";
constexpr uint64_t kSetStep = 0x10d1410;     // mov w20, w2 (in 0x10d13f8, after the prologue)
constexpr uint64_t kSaveQuit = 0x10d189c;    // mov x0, x19 (the Save and Quit branch of 0x10d1710)

std::atomic<uint32_t> g_lines{0};
uint64_t g_base = 0;

void on_step(::Ctx* c, uint64_t, void*) {
    if (g_lines.fetch_add(1, std::memory_order_relaxed) >= 300) return;
    const uint64_t m = c->x[0];
    const uint32_t now = guest::ok(m + 164, 8) ? guest::rd<uint32_t>(m + 164) : 0xffffffffu;
    const uint64_t lr = c->x[30] & 0xffffffffffull;   // without the pointer signature bits
    NXLOG_I(kTag, "pause trace: menu 0x%llx step %u -> %u (flag %u) from main+0x%llx", static_cast<unsigned long long>(m), now,
            static_cast<uint32_t>(c->x[1]), static_cast<uint32_t>(c->x[2] & 0xff),
            static_cast<unsigned long long>(lr >= g_base ? lr - g_base : lr));
}

void on_save_quit(::Ctx* c, uint64_t, void*) {
    if (g_lines.fetch_add(1, std::memory_order_relaxed) >= 300) return;
    NXLOG_I(kTag, "pause trace: Save and Quit branch, menu 0x%llx step %u", static_cast<unsigned long long>(c->x[19]),
            guest::ok(c->x[19] + 164, 4) ? guest::rd<uint32_t>(c->x[19] + 164) : 0xffffffffu);
}

void install(const FeatureInstall& in) {
    g_base = in.base;
    const bool a = in.hooks.add_inline(in.base + kSetStep, &on_step);
    const bool b = in.hooks.add_inline(in.base + kSaveQuit, &on_save_quit);
    NXLOG_I(kTag, "pause trace: log only, hooks %s %s", a ? "on" : "FAILED", b ? "on" : "FAILED");
}

}  // namespace

extern const Feature kPauseTraceFeature;   // external linkage, so the registry's weak reference finds it
const Feature kPauseTraceFeature = {.name = "pause_trace", .install = &install};

}  // namespace nxrt::games::pkp
