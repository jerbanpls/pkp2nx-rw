// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Vanilla Mode (mods.ini: vanilla) with the real entry point (mods/pokopia/pkp_mods.cpp) and the real repairs: what is installed,
// what runs each frame, whether the Testing features ask for a log, and that the player's own settings stay.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "core/pkp_feature.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "nxrt/host.h"
#include "ui/pkp_options_model.h"

extern "C" void o2n_mods_install(const O2nModHost* host);
extern "C" bool o2n_mods_want_log(const char* game_dir);
extern "C" void o2n_mods_background(void);

namespace {
std::vector<uint64_t> g_sites;
nxrt::SiteHookFn g_step;
int g_installed, g_frames, g_logs;
uint32_t keep(uint64_t addr, nxrt::SiteHookFn fn) {
    if (g_sites.empty()) g_step = fn;   // the first hook is the once-a-frame one
    g_sites.push_back(addr);
    return static_cast<uint32_t>(g_sites.size());
}
void log_line(const char*, ...) {}
bool force_log(const char*) { return ++g_logs > 0; }
}  // namespace

namespace nxrt {
uint32_t hook_add_inline(uint64_t addr, InlineHookFn, void*) { return keep(addr, nullptr); }
uint32_t hook_add_mid(uint64_t addr, SiteHookFn fn, void*) { return keep(addr, fn); }
uint32_t hook_add_entry(uint64_t addr, SiteHookFn fn, void*) { return keep(addr, fn); }
uint32_t hook_add_call(uint64_t addr, SiteHookFn fn, void*) { return keep(addr, fn); }
bool hook_remove(uint32_t) { return true; }
}  // namespace nxrt

namespace nxrt::games::pkp {
namespace options_detail { void time_sample() {} }
namespace achievements { void background() {} }
namespace own_music { void background() {} }
static void installed(const FeatureInstall& in) { ++g_installed; in.hooks.add_mid(in.base + 0x1000 + 4 * g_installed, nullptr); }
static void framed(::Ctx*) { ++g_frames; }
// A mod, Link Play building, and our tabs.
extern const Feature kJumpFeature, kLinkInteractFeature, kOptionsFeature;
const Feature kJumpFeature = {.name = "jump", .install = &installed, .game_frame = &framed};
const Feature kLinkInteractFeature = {.name = "link_interact", .install = &installed};
const Feature kOptionsFeature = {.name = "options", .install = &installed, .game_frame = &framed};
}  // namespace nxrt::games::pkp

extern "C" void pkp_native_call(Ctx* c, uint64_t fn, uint64_t) {}   // the repairs call the game only from their hooks

int main(int, char** argv) {
    namespace fs = std::filesystem;
    using namespace nxrt::games::pkp;
    const fs::path dir = argv[1], ini = dir / "mods.ini";
    fs::create_directories(dir);
    const uint8_t id[32] = {0x24, 0xb7, 0xf2, 0x79, 0x35, 0x53, 0xd9, 0xd2, 0x74, 0x60, 0x9f, 0xdd, 0x0d, 0xb4, 0xb9, 0x0f};
    const std::string where = dir.string();
    O2nModHost host{};
    host.main_base = 0x10000000, host.game_dir = where.c_str(), host.main_build_id = id, host.log = log_line, host.force_log = force_log;
    host.main_word = [](uint32_t) { return 0x90018308u; };   // as the banner's repair expects its place
    const auto start = [&](const char* text) {
        std::ofstream(ini) << text;
        g_sites.clear(), g_installed = g_frames = g_logs = 0;
        o2n_mods_install(&host);
        ::Ctx c{};
        g_step(&c, 0, nullptr);
        o2n_mods_background();
    };

    // On: the frame step, and the hooks of the repairs (five of the bug fixes, one of the banner, one of the mouse), nothing else; Testing features ask for no log.
    start("camera_aim = on\ncheats = on\ntesting = on\nvanilla = on\n");
    assert(g_installed == 0 && g_frames == 0 && g_logs == 0 && g_sites.size() == 8);
    assert(!o2n_mods_want_log(where.c_str()));
    // The player's settings are as they were.
    std::stringstream left;
    left << std::ifstream(ini).rdbuf();
    for (const char* line : {"camera_aim = on\n", "cheats = on\n", "testing = on\n", "vanilla = on\n"}) assert(left.str().find(line) != std::string::npos);
    settings::load(where.c_str());
    assert(settings::get_bool(settings::Key::CameraAim) && settings::get_bool(settings::Key::Cheats));

    // Off, and without the line: everything.
    for (const char* text : {"testing = on\nvanilla = off\n", "testing = on\n"}) {
        start(text);
        assert(g_installed == 3 && g_frames == 2 && g_sites.size() == 11);
        assert(o2n_mods_want_log(where.c_str()));
    }
    assert(!settings::get_bool(settings::Key::Vanilla));
    std::puts("vanilla mode ok");
}
