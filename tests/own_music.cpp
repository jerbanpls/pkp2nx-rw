// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Your Own Music with real WAV files, a made-up music manager laid out as game 3.0.0 reads it, and a sound thread that takes buffers.
#undef NDEBUG
#include <sys/mman.h>
#include <sys/stat.h>

#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "mods/pkp_cheats.h"
#include "mods/pkp_own_music.h"
#include "nxrt/host.h"

namespace pkp = nxrt::games::pkp;
namespace L = pkp::layout;

namespace {
constexpr uint64_t kMain = 0x4000000, kSize = kMain + 0x4000;
uint8_t* g_mem;
uint64_t base() { return reinterpret_cast<uint64_t>(g_mem); }
template <class T> T& at(uint64_t a) { return *reinterpret_cast<T*>(a); }
uint64_t music() { return base() + kMain + 0x10; }   // 0x10def8: the object + player * 0x300 + 0x10
uint64_t movies() { return base() + kMain + 0x1000; }
uint64_t output() { return base() + kMain + 0x2000; }

bool g_testing = true, g_on = true, g_offline = true;
int g_game_volume = -1, g_calls;
nxrt::SiteHookFn g_volume_hook, g_buffer_hook;
std::string g_log;

void set_volume(uint32_t v) {   // 0xf6c5c with its hook
    Ctx c{};
    c.x[0] = v;
    assert(g_volume_hook(&c, 0, nullptr) == 0);
    if ((c.x[0] & 0xffff) <= 10) g_game_volume = static_cast<int>(c.x[0]);
    ++g_calls;
}
void song(uint16_t id, uint8_t layer) { at<uint16_t>(music() + 0x2b0) = id, at<uint8_t>(music() + 0x2b8) = layer; }   // 0x105dd4, 0x105f7c
void tick() {
    Ctx c{};
    pkp::kOwnMusicFeature.game_frame(&c);
}
// 0x1322740: x19 the output, w20 channels, w21 the format, x26 the samples; `was` is what the game mixed.
std::vector<int16_t> buffers(int count, uint32_t channels = 2, int16_t was = 0, uint32_t format = 2) {
    std::vector<int16_t> all;
    at<uint32_t>(output() + 0x18) = 240;
    for (int i = 0; i < count; ++i) {
        std::vector<int16_t> b(240 * channels, was);
        Ctx c{};
        c.x[19] = output(), c.x[20] = channels, c.x[21] = format, c.x[26] = reinterpret_cast<uint64_t>(b.data());
        assert(g_buffer_hook(&c, 0, nullptr) == 0);
        all.insert(all.end(), b.begin(), b.end());
    }
    return all;
}
std::string g_dir;
void wav(const char* name, uint32_t rate, uint16_t channels, uint32_t frames, const std::function<int16_t(uint32_t, int)>& sample, uint16_t bits = 16) {
    std::ofstream f(g_dir + "/music/" + name, std::ios::binary);
    const auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<char*>(&v), 4); };
    const auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<char*>(&v), 2); };
    const uint32_t bytes = frames * channels * bits / 8;
    f << "RIFF", u32(bytes + 50), f << "WAVELIST", u32(5), f << "abcde" << '\0';   // an odd chunk has a byte more
    f << "fmt ", u32(16), u16(1), u16(channels), u32(rate), u32(rate * channels * bits / 8), u16(static_cast<uint16_t>(channels * bits / 8)), u16(bits);
    f << "data", u32(bytes);
    for (uint32_t i = 0; i < frames; ++i)
        for (int c = 0; c < channels; ++c) u16(static_cast<uint16_t>(sample(i, c)));
}
void remove_file(const char* name) { assert(!std::remove((g_dir + "/music/" + name).c_str())); }
void seconds(int n) { while (n--) pkp::own_music::background(); }

void log_line(const char* form, ...) {
    char line[512];
    va_list a;
    va_start(a, form);
    std::vsnprintf(line, sizeof line, form, a);
    va_end(a);
    g_log += line, g_log += '\n';
}
O2nModHost g_test_host = [] {
    O2nModHost h{};
    h.log = log_line;
    h.readable = [](uint64_t a, uint64_t n) { return a >= base() && a + n <= base() + kSize; };
    return h;
}();
}  // namespace

namespace nxrt {
const O2nModHost* g_host = &g_test_host;
uint32_t hook_add_entry(uint64_t a, SiteHookFn fn, void*) { assert(a == base() + 0xf6c5c); g_volume_hook = fn; return 1; }
uint32_t hook_add_mid(uint64_t a, SiteHookFn fn, void*) { assert(a == base() + 0x1322740); g_buffer_hook = fn; return 2; }
}  // namespace nxrt
bool pkp::settings::get_bool(Key k) { return k == Key::Testing ? g_testing : k == Key::OwnMusic && g_on; }
bool pkp::cheats::offline_now() { return g_offline; }
extern "C" void pkp_native_call(Ctx* c, uint64_t fn, uint64_t) {
    assert(fn == base() + 0xf6c5c);
    set_volume(static_cast<uint32_t>(c->x[0]));
}

int main(int, char** argv) {
    g_dir = argv[1];
    mkdir(g_dir.c_str(), 0755), mkdir((g_dir + "/music").c_str(), 0755);
    g_test_host.game_dir = g_dir.c_str();
    g_mem = static_cast<uint8_t*>(mmap(nullptr, kSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
    assert(g_mem != MAP_FAILED && !pkp::kOwnMusicFeature.in_vanilla);
    seconds(1);   // not installed (Vanilla Mode): nothing
    pkp::HookSet hooks;
    pkp::kOwnMusicFeature.install({base(), hooks});
    assert(hooks.size() == 2);
    tick();   // no music manager yet
    at<uint64_t>(base() + 0x36e3e58) = base() + kMain;
    at<uint64_t>(base() + L::kMovies) = movies();
    song(12, 0);

    // An empty folder, and files it cannot play: the game's music stays.
    set_volume(10);
    seconds(1), tick();
    wav("bad.wav", 48000, 2, 100, [](uint32_t, int) { return 0; }, 24);
    seconds(40), tick();
    assert(g_game_volume == 10 && g_calls == 1 && g_log.find("bad.wav: left out") != std::string::npos);
    assert(buffers(3, 2, 77) == std::vector<int16_t>(3 * 480, 77));

    // Two songs in the order of their names, the bad one between them left out, then from the first again. Mono goes to both sides.
    wav("a.WAV", 48000, 2, 100000, [](uint32_t, int c) { return static_cast<int16_t>(c ? -10000 : 10000); });
    wav("c.wav", 48000, 1, 100000, [](uint32_t, int) { return 4000; });
    seconds(30), tick();
    assert(g_game_volume == 0 && g_calls == 2);
    std::vector<int16_t> out = buffers(400);   // 96,000 frames, the first song's
    assert(out[0] == 0 && out[2 * 50000] == 4998 && out[2 * 50000 + 1] == -4998);   // half the file's at full volume
    for (size_t i = 2; i < out.size(); i += 2) assert(std::abs(out[i] - out[i - 2]) <= 1);   // no click at the start
    seconds(1);
    out = buffers(500);
    assert(out[0] == 4998 && out[2 * 60000] == 1999 && out[2 * 60000 + 1] == 1999);
    assert(g_log.find("a.WAV: next song") < g_log.find("c.wav: next song"));
    seconds(1);
    assert(buffers(400)[2 * 60000] == 4998);

    // The game's Settings screen: the volume is ours too, and comes back to the game as it was set last.
    set_volume(5);
    assert(g_game_volume == 0);
    seconds(1), buffers(400), seconds(1);
    out = buffers(1, 6, 100);   // six channels: only the front two
    assert(std::abs(out[0] - 100) > 900 && out[2] == 100 && out[5] == 100);
    assert(buffers(1, 2, 9, 3) == std::vector<int16_t>(480, 9));   // another sample format: left alone

    // Whatever is not the town's music is the game's: an event's layer, a music player near by, a stop, a movie, Link Play, both switches.
    const auto game_plays = [&](const std::function<void(bool)>& set) {
        set(true), tick();
        assert(g_game_volume == 5);
        buffers(100);
        assert(buffers(2, 2, 300) == std::vector<int16_t>(960, 300));
        set(false), tick();
        assert(g_game_volume == 0);
        seconds(1);
    };
    game_plays([](bool on) { song(90, on ? 11 : 0); });
    game_plays([](bool on) { at<uint16_t>(music() + 0x290) = on ? 7 : 0; });
    game_plays([](bool on) { song(on ? 0 : 12, 0); });
    game_plays([](bool on) { at<uint32_t>(movies() + 0x58) = on ? 2 : 0; });
    game_plays([](bool on) { g_offline = !on; });
    game_plays([](bool on) { g_on = !on; });
    game_plays([](bool on) { g_testing = !on; });

    // A card that is late: silence, never old sound.
    out = buffers(1200);
    assert(out[2 * 270000] == 0 && out.back() == 0);
    seconds(1);

    // Loud sound over loud sound stays within 16 bits; 24,000 Hz takes twice as many frames, with the ones between made up.
    remove_file("a.WAV"), remove_file("bad.wav"), remove_file("c.wav");
    wav("d.wav", 24000, 2, 200000, [](uint32_t i, int) { return static_cast<int16_t>(i & 1 ? 32767 : 32765); });
    for (int i = 0; i < 6; ++i) buffers(400), seconds(1);
    set_volume(10);
    buffers(200);
    for (const int16_t s : buffers(4, 2, 30000)) assert(s == 32767);
    for (const int16_t s : buffers(4)) assert(s >= 16376 && s <= 16379);

    // The folder is empty again: the game's music.
    remove_file("d.wav");
    for (int i = 0; i < 12; ++i) buffers(400), seconds(1);
    tick();
    assert(g_game_volume == 10);
    std::puts("own music ok");
}
