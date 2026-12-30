// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Free Crafting: its two hooks inside stand-ins that do what the game's callers do (addresses are main 3.0.0).
#include <cassert>
#include <cstdarg>
#include <map>

#include "core/pkp_feature.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "nxrt/host.h"

namespace pkp = nxrt::games::pkp;
namespace L = pkp::layout;

namespace nxrt::games::pkp { extern const Feature kFreeCraftFeature; }

namespace {
constexpr uint64_t kBase = 0x10000000;
std::map<uint64_t, nxrt::SiteHookFn> g_hooks;
bool g_on, g_testing, g_online;
int g_logs, g_owned, g_made;
constexpr int kNeeds = 2;   // materials for one

void log_line(const char*, ...) { g_logs++; }
const O2nModHost g_test_host = [] { O2nModHost h{}; h.log = log_line; return h; }();

int hook(uint64_t off, Ctx& c) { return g_hooks.at(kBase + off)(&c, 0, nullptr); }

// 0xb9b8a8, called as 0xb9b6c4 and 0xfea018 do: the owned count divided by the need, 99 at most.
int craftable() {
    Ctx c{};
    c.x[0] = 0, c.x[1] = 307, c.x[2] = 1;
    if (hook(0xb9b8a8, c)) return static_cast<int16_t>(c.x[0]);   // sxth at 0xb9b6c8 and 0xfea020
    assert(c.x[0] == 0 && c.x[1] == 307 && c.x[2] == 1);
    return g_owned / kNeeds > 99 ? 99 : g_owned / kNeeds;
}
// 0x7d5c00: bit 0 of w3 takes the materials (0x7d5e1c), then the item is given either way.
void craft(int count, uint32_t consume) {
    Ctx c{};
    c.x[0] = 0x1234, c.x[1] = 307, c.x[2] = static_cast<uint64_t>(count), c.x[3] = consume, c.x[4] = 0;
    assert(hook(0x7d5c00, c) == 0);
    assert(c.x[0] == 0x1234 && c.x[1] == 307 && c.x[2] == static_cast<uint64_t>(count) && c.x[4] == 0);
    if (c.x[3] & 1) g_owned -= kNeeds * count;
    g_made += count;
}
}  // namespace

namespace nxrt {
const O2nModHost* g_host = &g_test_host;
uint32_t hook_add_entry(uint64_t a, SiteHookFn fn, void*) { g_hooks[a] = fn; return 1; }
bool hook_remove(uint32_t) { return true; }
}  // namespace nxrt
namespace nxrt::games::pkp {
bool settings::get_bool(Key k) { assert(k == Key::FreeCraft || k == Key::Testing); return k == Key::Testing ? g_testing : g_on; }
uint64_t guest::scratch_top() { return 0; }
}  // namespace nxrt::games::pkp
extern "C" void pkp_native_call(Ctx* c, uint64_t fn, uint64_t) {
    assert(fn == kBase + L::kIsOnline);
    c->x[0] = g_online;
}

int main() {
    pkp::HookSet hooks;
    pkp::kFreeCraftFeature.install({kBase, hooks});
    assert(hooks.size() == 2 && !pkp::kFreeCraftFeature.in_vanilla);

    // Off, Testing off, or in Link Play: the game's own count and materials.
    for (int i = 0; i < 8; i++) {
        g_on = i & 1, g_testing = i & 2, g_online = i & 4;
        if (i == 3) continue;
        g_owned = 1, g_made = 0;
        assert(craftable() == 0);
        g_owned = 7;
        assert(craftable() == 3);
        craft(3, 1);
        assert(g_owned == 1 && g_made == 3 && g_logs == 0);
    }

    // On: 99 can be made with nothing, and what the player owns stays.
    g_on = g_testing = true, g_online = false;
    for (int owned : {0, 7}) {
        g_owned = owned, g_made = g_logs = 0;
        assert(craftable() == 99);
        craft(99, 1);
        assert(g_owned == owned && g_made == 99 && g_logs == 1);
        craft(1, 0);   // the game itself takes nothing here: nothing to say
        assert(g_owned == owned && g_logs == 1);
    }
}
