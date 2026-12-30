// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Color Presets (Key::ColorPreset) and Colorblind Assist (Key::ColorblindAssist): the world in other colors. The game's last scene pass
// can look its color up in a second table, which the game itself leaves off (its parameter 14 of 73, LdrLutIntensity, is 0). The runtime puts a
// table of ours there (o2n/colortable.h): no memory of the game's constants is written, and no hook is needed. HUD and menus are drawn later.
#include "core/pkp_feature.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "nxrt/host.h"
#include "nxrt/log.h"

namespace nxrt::games::pkp {
namespace {
// All builds of that pass (plComposite2) in game 3.0.0 with the second table. The first two are the ones seen
// in play: for a scene that is made larger here, and for one at the full 1280x720.
constexpr uint64_t kPasses[] = {
    0x075fd7285c64b798, 0xfabb12171c09d390, 0xff354b70c8f24ce4, 0x099a85fe5d720b36, 0x8dfdfbb7ea851ae2, 0xaf42d59747187cd0, 0x15a3c6a25d4b6996, 0x19b9a1556f68d951,
    0x430a7ad00ead38a4, 0x47deb220143d98b0, 0xa25c0b457ac664d2, 0xe49aedb1445b7260, 0x608db89b483c7333, 0x62bdf8846a1158bd,
    0x75b1fd932c6c72a5, 0x78e1ce2057952d67, 0x91da8485aca84ba7, 0xd2e26b1d5708ad30,
};
// Its texture slot 4 (InputLdr3dLut), and in uniform buffer 2 (cbComposite2, filled by main+0x1f8d798) the weight at 0x14.
constexpr uint8_t kTexture = 4, kUniform = 2;
constexpr uint16_t kWeight = 0x14;

// All matrices are for linear light, by rows.
struct Matrix { float m[9]; };
constexpr Matrix kSame = {{1, 0, 0, 0, 1, 0, 0, 0, 1}};
constexpr Matrix operator*(const Matrix& a, const Matrix& b) {   // b first
    Matrix r{};
    for (int i = 0; i < 9; ++i)
        for (int k = 0; k < 3; ++k) r.m[i] += a.m[i / 3 * 3 + k] * b.m[k * 3 + i % 3];
    return r;
}
// 0: gray by the light each color gives (Rec. 709); 1: as it is; above: stronger colors.
constexpr Matrix saturation(float s) {
    constexpr float kLight[3] = {0.2126f, 0.7152f, 0.0722f};
    Matrix r{};
    for (int i = 0; i < 9; ++i) r.m[i] = kLight[i % 3] * (1 - s) + s * kSame.m[i];
    return r;
}
constexpr Matrix gains(float red, float green, float blue) { return {{red, 0, 0, 0, green, 0, 0, 0, blue}}; }
constexpr Matrix kPresets[] = {kSame, saturation(1.3f), gains(1.06f, 1.0f, 0.82f), gains(0.86f, 0.98f, 1.08f), saturation(0)};

// What someone without that cone does not see is what `sees` (the simulation of Machado, Oliveira and Fernandes, 2009, at full strength)
// takes away. `shift` moves it to the colors they do see. White, gray and black stay.
constexpr Matrix assist(const Matrix& sees, const Matrix& shift) {
    Matrix lost{};
    for (int i = 0; i < 9; ++i) lost.m[i] = kSame.m[i] - sees.m[i];
    Matrix r = shift * lost;
    for (int i = 0; i < 9; ++i) r.m[i] += kSame.m[i];
    return r;
}
constexpr Matrix kFromRed = {{0, 0, 0, 0.7f, 1, 0, 0.7f, 0, 1}}, kFromBlue = {{1, 0, 0.7f, 0, 1, 0.7f, 0, 0, 0}};
constexpr Matrix kAssists[] = {
    kSame,
    assist({{0.152286f, 1.052583f, -0.204868f, 0.114503f, 0.786281f, 0.099216f, -0.003882f, -0.048116f, 1.051998f}}, kFromRed),
    assist({{0.367322f, 0.860646f, -0.227968f, 0.280085f, 0.672501f, 0.047413f, -0.011820f, 0.042940f, 0.968881f}}, kFromRed),
    assist({{1.255528f, -0.076749f, -0.178779f, -0.078411f, 0.930809f, 0.147602f, 0.004733f, 0.691367f, 0.303900f}}, kFromBlue),
};

uint64_t g_base;
int g_preset, g_assist;   // as the runtime has them

void frame(::Ctx* c) {
    int preset = settings::get_int(settings::Key::ColorPreset), assist = settings::get_int(settings::Key::ColorblindAssist);
    if ((preset | assist) && (!settings::get_bool(settings::Key::Testing) || guest::call(c, g_base + layout::kIsOnline, 0) & 1)) preset = assist = 0;
    if (preset == g_preset && assist == g_assist) return;
    g_preset = preset, g_assist = assist;
    if (preset | assist) {
        O2nColorTable table = {kPasses, sizeof kPasses / sizeof kPasses[0], kTexture, kUniform, kWeight, {}};
        const Matrix both = kAssists[assist] * kPresets[preset];
        for (int i = 0; i < 9; ++i) table.matrix[i] = both.m[i];
        g_host->color_table(&table);
    } else {
        g_host->color_table(nullptr);
    }
    NXLOG_I("pkp", "colors: preset %d, colorblind assist %d", preset, assist);   // by the player, so not often
}

void install(const FeatureInstall& in) { g_base = in.base; }
}  // namespace

extern const Feature kColorsFeature;
const Feature kColorsFeature = {.name = "colors", .install = &install, .game_frame = &frame};
}  // namespace nxrt::games::pkp
