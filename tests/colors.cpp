// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Color Presets and Colorblind Assist: when the runtime gets a table, and what colors are in it (src/common/color_table.c). What the
// GPU makes of it is not tested here.
#include <cassert>
#include <cmath>
#include <cstdlib>
#include <vector>

#include "core/pkp_feature.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "nxrt/host.h"

namespace pkp = nxrt::games::pkp;
namespace nxrt::games::pkp { extern const Feature kColorsFeature; }

namespace {
int g_preset, g_assist, g_calls;
bool g_testing = true, g_online, g_on;
O2nColorTable g_table;
void log_line(const char*, ...) {}
void color_table(const O2nColorTable* t) { ++g_calls; if ((g_on = t != nullptr)) g_table = *t; }
const O2nModHost g_test_host = [] { O2nModHost h{}; h.log = log_line; h.color_table = color_table; return h; }();
void frame() { Ctx c{}; pkp::kColorsFeature.game_frame(&c); }
void pick(int preset, int assist) { g_preset = preset, g_assist = assist; frame(); }

struct Color { int r, g, b; };
constexpr int kSide = O2N_COLOR_TABLE_SIDE;
std::vector<uint32_t> fill(const float* m) { std::vector<uint32_t> t(O2N_COLOR_TABLE_TEXELS); o2n_color_table_fill(t.data(), m); return t; }
Color at(const std::vector<uint32_t>& t, int x, int y, int z) {
    const uint32_t v = t[(z * kSide + y) * kSide + x];
    assert(v >> 24 == 255);
    return {int(v & 255), int(v >> 8 & 255), int(v >> 16 & 255)};
}
bool gray(Color c) { return std::abs(c.r - c.g) <= 1 && std::abs(c.g - c.b) <= 1; }
// The game's lookup along one color: linear light, to the power of 1 / 2.2, between texel centers; the GPU decodes the bytes.
double linear(int byte) { const double s = byte / 255.0; return s <= 0.04045 ? s / 12.92 : std::pow((s + 0.055) / 1.055, 2.4); }
double looked_up(const std::vector<uint32_t>& t, double light) {
    const double p = std::fmin(std::fmax(std::pow(light, 1 / 2.2) * kSide - 0.5, 0), kSide - 1);
    const int i = int(p), n = i + 1 < kSide ? i + 1 : i;
    return linear(at(t, i, i, i).r) * (1 - (p - i)) + linear(at(t, n, n, n).r) * (p - i);
}
}  // namespace

namespace nxrt { const O2nModHost* g_host = &g_test_host; }
namespace nxrt::games::pkp {
bool settings::get_bool(Key k) { assert(k == Key::Testing); return g_testing; }
int settings::get_int(Key k) { assert(k == Key::ColorPreset || k == Key::ColorblindAssist); return k == Key::ColorPreset ? g_preset : g_assist; }
uint64_t guest::scratch_top() { return 0; }
}  // namespace nxrt::games::pkp
extern "C" void pkp_native_call(Ctx* c, uint64_t fn, uint64_t) { assert(fn == 0x10000000 + pkp::layout::kIsOnline); c->x[0] = g_online; }

int main() {
    pkp::HookSet hooks;
    pkp::kColorsFeature.install({0x10000000, hooks});
    assert(hooks.size() == 0);
    frame();   // off: the runtime hears nothing
    g_testing = false, pick(1, 1);
    g_testing = true, g_online = true, frame();
    assert(g_calls == 0);
    g_online = false, frame();
    frame();
    assert(g_calls == 1 && g_on && g_table.shader_count == 18 && g_table.texture == 4 && g_table.uniform == 2 && g_table.weight == 0x14);
    g_online = true, frame();   // Link Play begins, and ends
    assert(g_calls == 2 && !g_on);
    g_online = false, frame();
    g_testing = false, frame();
    assert(g_calls == 4 && !g_on);
    g_testing = true;

    const float same[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    const auto plain = fill(same);
    assert(at(plain, 0, 0, 0).r == 0 && at(plain, 31, 0, 0).r == 255 && at(plain, 31, 0, 0).g == 0 && at(plain, 0, 31, 0).g == 255 && at(plain, 0, 0, 31).b == 255);
    double worst = 0;
    for (double v = 0.02; v < 0.95; v += 0.001) worst = std::fmax(worst, std::fabs(looked_up(plain, v) / v - 1));
    assert(worst < 0.03);   // the table alone hardly changes a color
    assert(looked_up(plain, 0) == 0 && looked_up(plain, 1) == 1);

    for (int preset = 0; preset < 5; ++preset)
        for (int assist = 0; assist < 4; ++assist) {
            pick(preset, assist);
            assert(g_on == (preset || assist));
            if (!g_on) continue;
            const auto t = fill(g_table.matrix);
            assert(at(t, 0, 0, 0).r == 0 && at(t, 0, 0, 0).g == 0 && at(t, 0, 0, 0).b == 0);
            if (preset != 2 && preset != 3)   // these two color gray on purpose
                for (int i = 0; i < kSide; ++i) assert(gray(at(t, i, i, i)) && std::abs(at(t, i, i, i).r - at(plain, i, i, i).r) <= 1);
            if (preset == 4) assert(gray(at(t, 25, 3, 12)));   // also with an assist
        }
    pick(1, 0);
    const Color was = at(plain, 20, 14, 10), vivid = at(fill(g_table.matrix), 20, 14, 10);
    assert(vivid.r > was.r && vivid.b < was.b);
    pick(2, 0);
    const Color warm = at(fill(g_table.matrix), 16, 16, 16);
    pick(3, 0);
    const Color cool = at(fill(g_table.matrix), 16, 16, 16);
    assert(warm.r > warm.b && cool.b > cool.r);
    for (int assist = 1; assist < 4; ++assist) {   // the color that is not seen shows in another one
        pick(0, assist);
        const auto t = fill(g_table.matrix);
        const Color red = at(t, 20, 8, 8), blue = at(t, 8, 8, 20), flat = at(plain, 8, 8, 8);
        assert(assist == 3 ? blue.r != flat.r || blue.g != flat.g : red.b != flat.b);
    }
    return 0;
}
