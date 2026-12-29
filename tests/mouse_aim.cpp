// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// The cursor's place in the pixels of the game's screen, on a made-up game memory.
#undef NDEBUG
#include <sys/mman.h>

#include <cassert>
#include <cmath>

#include "core/pkp_feature.h"
#include "nxrt/host.h"

namespace {
constexpr uint64_t kSize = 0x3800000;
uint8_t* g_mem;
nxrt::SiteHookFn g_ray;
uint64_t base() { return reinterpret_cast<uint64_t>(g_mem); }
template <class T> T& at(uint64_t a) { return *reinterpret_cast<T*>(a); }
bool readable(uint64_t a, uint64_t n) { return a >= base() && a + n <= base() + kSize; }
void quiet(const char*, ...) {}
const O2nModHost g_test_host = [] { O2nModHost h{}; h.log = quiet; h.readable = readable; return h; }();

void aims(float x, float y, float want_x, float want_y) {
    Ctx c{};
    c.v[0].f[0] = x, c.v[1].f[0] = y;
    assert(g_ray(&c, 0, nullptr) == 0);   // the game makes the call itself
    assert(std::fabs(c.v[0].f[0] - want_x) < 0.01f && std::fabs(c.v[1].f[0] - want_y) < 0.01f);
}
}  // namespace

namespace nxrt {
const O2nModHost* g_host = &g_test_host;
uint32_t hook_add_call(uint64_t a, SiteHookFn fn, void*) { assert(a == base() + 0x349fec); g_ray = fn; return 1; }
bool hook_remove(uint32_t) { return true; }
}  // namespace nxrt
namespace nxrt::games::pkp { extern const Feature kUsbMouseFeature; }

int main() {
    g_mem = static_cast<uint8_t*>(mmap(nullptr, kSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(g_mem != MAP_FAILED);
    nxrt::games::pkp::HookSet hooks;
    nxrt::games::pkp::kUsbMouseFeature.install({base(), hooks});
    assert(g_ray);
    aims(960, 540, 960, 540);   // no screen yet: untouched
    const uint64_t a = base() + 0x1000, b = base() + 0x2000, screen = base() + 0x3000;
    at<uint64_t>(base() + 0x3732800) = a, at<uint64_t>(a + 0xf0) = b, at<uint64_t>(b + 0x18) = screen;
    aims(960, 540, 960, 540);   // 0x0
    at<int32_t>(screen + 0x4340) = 1280, at<int32_t>(screen + 0x4344) = 720;
    aims(960, 540, 640, 360);
    aims(1920, 1080, 1280, 720);
    aims(0, 0, 0, 0);
    at<int32_t>(screen + 0x4340) = 1920, at<int32_t>(screen + 0x4344) = 1080;
    aims(300, 900, 300, 900);
}
