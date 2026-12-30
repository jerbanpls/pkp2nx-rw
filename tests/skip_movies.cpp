// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Skip Movies on a made-up movie manager that steps as game 3.0.0 does (the addresses are main's), with the scene that plays both movies.
#undef NDEBUG
#include <sys/mman.h>

#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "mods/pkp_skip_movies.h"
#include "nxrt/host.h"

namespace pkp = nxrt::games::pkp;
namespace L = pkp::layout;

namespace {
constexpr uint64_t kMain = 0x4000000, kSize = kMain + 0x1000;
uint8_t* g_mem;
uint64_t base() { return reinterpret_cast<uint64_t>(g_mem); }
template <class T> T& at(uint64_t a) { return *reinterpret_cast<T*>(a); }
uint64_t movies() { return base() + kMain; }

bool g_testing, g_skip, g_online;
int g_logs, g_players;

uint8_t& number() { return at<uint8_t>(movies() + 0x40); }
float& load_time() { return at<float>(movies() + 0x48); }
uint8_t& to_start() { return at<uint8_t>(movies() + 0x4c); }
uint8_t& no_picture() { return at<uint8_t>(movies() + 0x4d); }
float& fade() { return at<float>(movies() + 0x54); }
uint32_t& state() { return at<uint32_t>(movies() + 0x58); }
uint32_t& next() { return at<uint32_t>(movies() + 0x5c); }
int32_t& wait() { return at<int32_t>(movies() + 0x6c8); }
int g_in_line, g_picture_in;

void start(uint8_t n) {   // 0xeb370
    number() = n, load_time() = 0, to_start() = no_picture() = 1, next() = 1;
}
void call_for(uint8_t n) {   // 0xeb14c
    if (g_in_line > 0 || state() == 1 || state() == 2) g_in_line = n;
    else start(n);
}
void over() { number() = 0, to_start() = 0, next() = 3, wait() = 8; }   // 0xeae54

void update(float seconds) {   // 0x24ca28
    if (!(state() | next())) return;
    if (next() != state()) {
        state() = next();
        if (state() == 3) fade() = 30;   // 0x24ca68
    }
    if (state() == 1) {   // 0xea990
        next() = 2;
    } else if (state() == 2) {   // 0xeacc0
        if (no_picture()) {
            if ((load_time() += seconds) > 8) over();
            else if (g_picture_in && !--g_picture_in) no_picture() = 0;   // 0xebb68
        }
    } else if (state() == 3) {   // 0xea9ac
        if (fade() > 0) fade() -= 60 * seconds;
        else if (g_in_line) start(static_cast<uint8_t>(g_in_line)), g_in_line = 0;   // 0xeb080
        else next() = 0;
    }
    if (wait() > 0) --wait();   // 0xea9fc
    if (state() == next() && state() == 2 && to_start() && wait() <= 0) to_start() = 0, ++g_players, g_picture_in = 3;   // 0xeac98, 0xeaf84
}

int g_scene;
void scene() {   // 0xf84ee0, what it starts: 0xf850e0
    const auto plays = [](uint8_t n) { return number() == n && state() - 1 < 2; };
    if (g_scene == 2) g_scene = 3, call_for(1);
    else if (g_scene == 3) g_scene = 4;
    else if (g_scene == 4 && plays(1)) g_scene = 5, call_for(2);
    else if (g_scene == 5 && !plays(1)) g_scene = 6;
    else if (g_scene == 6 && plays(2)) g_scene = 7;
    else if (g_scene == 7 && !plays(2)) g_scene = 8;
}

void tick() {
    ::Ctx c{};
    pkp::kSkipMoviesFeature.game_frame(&c);
}
void fresh() {
    std::memset(reinterpret_cast<void*>(movies()), 0, 0x1000);
    at<uint64_t>(base() + 0x36e3df0) = movies();
    g_testing = g_skip = true, g_online = false;
    g_logs = g_players = g_in_line = g_picture_in = 0;
    g_scene = 2;
}

void log_line(const char*, ...) { ++g_logs; }
const O2nModHost g_test_host = [] {
    O2nModHost h{};
    h.log = log_line;
    h.readable = [](uint64_t a, uint64_t n) { return a >= base() && a + n <= base() + kSize; };
    return h;
}();
}  // namespace

namespace nxrt {
const O2nModHost* g_host = &g_test_host;
uint32_t hook_add_mid(uint64_t, SiteHookFn, void*) { return 0; }
}  // namespace nxrt
bool pkp::settings::get_bool(Key k) { return k == Key::Testing ? g_testing : k == Key::SkipMovies && g_skip; }
extern "C" void pkp_native_call(Ctx* c, uint64_t fn, uint64_t) {
    assert(fn == base() + L::kIsOnline);
    c->x[0] = g_online;
}

int main() {
    g_mem = static_cast<uint8_t*>(mmap(nullptr, kSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
    assert(g_mem != MAP_FAILED && !pkp::kSkipMoviesFeature.in_vanilla);
    pkp::HookSet hooks;
    pkp::kSkipMoviesFeature.install({base(), hooks});
    assert(hooks.size() == 0);

    tick();   // no movie manager yet
    // On: both movies are over in a few seconds, no player is made, and the scene goes on, at any frame rate and in either order.
    for (const float seconds : {1 / 60.0f, 1 / 30.0f, 1 / 6.0f}) {
        for (const bool scene_first : {false, true}) {
            fresh();
            float passed = 0;
            for (; (g_scene != 8 || state() || next()) && passed < 10; passed += seconds) {
                tick();
                if (scene_first) scene();
                update(seconds);
                if (!scene_first) scene();
            }
            assert(g_scene == 8 && passed < 5 && g_players == 0 && g_logs == 2);
        }
    }
    // Off, Testing off, Link Play: nothing is written.
    for (int off = 0; off < 3; ++off) {
        fresh();
        (off == 0 ? g_skip : off == 1 ? g_testing : g_online) = off == 2;
        for (int i = 0; i < 300; ++i) tick(), update(1 / 30.0f), scene();
        assert(g_scene == 5 && g_players == 1 && !no_picture() && g_logs == 0);
        assert(load_time() < 1 && wait() == 0);
    }
    // A movie whose picture is there is left alone.
    g_online = false;
    tick();
    assert(load_time() < 1 && wait() == 0 && g_logs == 0);
    std::puts("skip movies ok");
}
