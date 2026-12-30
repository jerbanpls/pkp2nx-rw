// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// The Legendary Tracker on a made-up game memory, laid out as main 3.0.0 reads it (addresses at each field).
#include <cassert>
#include <cstdint>
#include <cstring>
#include <string>
#include <sys/mman.h>

#include "core/pkp_layout.h"
#include "mods/pkp_legendary.h"
#include "nxrt/host.h"

namespace {
uint8_t* g_mem;
constexpr uint64_t kSave = 0x4000000, kState = 0x5000000, kGen = 0x5100000, kSize = 0x5200000;
uint64_t base() { return reinterpret_cast<uint64_t>(g_mem); }
template <class T> T& at(uint64_t offset) { return *reinterpret_cast<T*>(g_mem + offset); }
int g_lines;
void log_line(const char*, ...) { ++g_lines; }
bool readable(uint64_t a, uint64_t n) { return a >= base() && a + n <= base() + kSize; }
const O2nModHost g_test_host = [] { O2nModHost h{}; h.log = log_line; h.readable = readable; return h; }();

// The draw, one line per instruction of 0x16bbd4..0x16bc30 (w1 = 100, *x2 = the seed as 0xa68330 left it).
uint32_t game_draw(uint32_t seed) {
    uint32_t w8 = seed, w9 = seed, w10, w11 = 0x8dde6e40;
    w8 = w9 + w8;
    w9 = 0x00bc602f;
    w8 = w8 ^ w9;
    w9 = 0x9e3779b9;
    w10 = w8 * w9;
    w8 = w8 * w11;
    w8 = (w8 & ~0x3fu) | (w10 >> 26);   // bfxil w8, w10, #26, #6
    w8 = w8 ^ w10;
    w10 = 0xc6ef3720;
    w9 = w8 * w9;
    w8 = w8 * w10;
    w8 = w8 ^ (w9 >> 12);
    w8 = w8 + w9;
    return w8 - w8 / 100 * 100;
}
uint32_t seed_with(uint32_t draw) {
    for (uint32_t s = 1;; ++s)
        if (game_draw(s) == draw) return s;
}

void town(uint32_t seed) {
    std::memset(g_mem + kState, 0, 0x100);
    at<uint64_t>(0x36e3c50) = base() + kState;     // 0xa68270: the game state, one load
    at<uint64_t>(0x36e3e78) = base() + kSave;      // 0x62b8cc: the save root, one load
    at<uint8_t>(kState + 0x30) = 3;                // 0x80a39c: the stage
    at<uint8_t>(kState + 0xae) = 2;                // 0xc5b90
    at<uint64_t>(kState + 0xb8) = base() + kGen;   // 0xa6827c
    at<uint32_t>(kGen + 0xa1ec) = seed;            // 0x2473c8
    at<uint16_t>(kGen + 0xa1f0) = 0;               // 0x247410
    at<uint8_t>(kGen + 0xa1f2) = 0;                // 0x24746c
    at<uint8_t>(kSave + 0x6ed4bb) = 0;             // 0x62b8f8
    at<uint8_t>(kSave + 0x75ee08) = 0;             // 0x49fe8c
}
std::string text() {
    const char* s = nxrt::games::pkp::legendary::status();
    return s ? s : "";
}
bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }
}  // namespace

namespace nxrt { const O2nModHost* g_host = &g_test_host; }

int main() {
    g_mem = static_cast<uint8_t*>(mmap(nullptr, kSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
    assert(g_mem != MAP_FAILED);
    nxrt::games::pkp::HookSet hooks;
    nxrt::games::pkp::legendary::kLegendaryFeature.install({base(), hooks});
    assert(hooks.size() == 0 && text().empty());   // nothing loaded yet

    // The chance is met at the draw itself and missed one above it: 55 Suicune, Raikou, Mewtwo; 62 Phione; 63 Cresselia; 65 Entei.
    for (uint32_t d = 0; d < 100; ++d) {
        town(seed_with(d));
        const std::string s = text();
        assert(has(s, "Suicune (Eevee)") == (d <= 55) && has(s, "Raikou (Pikachu)") == (d <= 55) && has(s, "Mewtwo (Dragonite)") == (d <= 55));
        assert(has(s, "Phione (Starmie)") == (d <= 62) && has(s, "Cresselia (Butterfree)") == (d <= 63) && has(s, "Entei (Arcanine)") == (d <= 65));
        assert(has(s, "no legendary") == (d > 65) && !has(s, "Clefairy") && s.size() < 160);
        const int lines = g_lines;
        assert(text() == s && g_lines == lines);   // one log line per seed
    }

    town(seed_with(10));   // today's island: what the save keeps, and this run's draw while it is still in memory
    at<uint8_t>(kSave + 0x6ed4bb) = 0xfd;
    assert(has(text(), "Can appear"));              // the other bits are not the used-today one
    at<uint8_t>(kSave + 0x6ed4bb) = 2, at<uint8_t>(kSave + 0x75ee08) = 4;
    assert(text() == "Today's island: Pikachu doll. Raikou comes to it on some trips.");
    at<uint16_t>(kGen + 0xa1f0) = 0x61c;
    assert(text() == "Today's island: Pikachu doll. No legendary there this time.");
    at<uint8_t>(kGen + 0xa1f2) = 1;
    assert(text() == "Today's island: Pikachu doll. Raikou can appear there.");
    at<uint8_t>(kState + 0x30) = 0xc;               // on the island
    assert(has(text(), "Raikou can appear"));
    at<uint8_t>(kSave + 0x75ee08) = 3;
    assert(text() == "Today's island: Clefairy doll. No legendary comes to this one.");
    for (uint8_t n : {0, 6, 7, 10, 255}) {
        at<uint8_t>(kSave + 0x75ee08) = n;
        assert(text().empty());
    }
    at<uint8_t>(kSave + 0x6ed4bb) = 0;
    assert(text().empty());                         // on an island without a doll: its seed is not the next trip's

    // Nothing certain to say: no seed, no Dream Island code, a Cloud Island, Link Play.
    town(0);
    assert(text().empty());
    town(5), at<uint8_t>(kState + 0xae) = 0;
    assert(text().empty());
    town(5), at<uint8_t>(kState + 0x30) = 0x11;
    assert(text().empty());
    town(5), at<uint8_t>(kState + 0xb0) = 1;        // 0x20f10
    assert(text().empty());

    town(5);   // it only reads
    at<uint8_t>(kSave + 0x6ed4bb) = 2, at<uint8_t>(kSave + 0x75ee08) = 1;
    assert(!mprotect(g_mem, kSize, PROT_READ) && !text().empty());
    return 0;
}
