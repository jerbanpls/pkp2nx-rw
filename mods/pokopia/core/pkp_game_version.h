// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: which build of the game's main this library is compiled for, and the wrappers every main address in the game layer is
// written with. Source values are those of game version 3.0.0 (main build 24b7f279...), the version players are asked for.
//
//   M(off)        an offset in main (a function, an instruction, a global): base + M(off) is the address
//   A(addr)       an absolute address in main (0x71...; main is mapped at 0x7100000000)
//   V300(a, b)    a value that differs between the builds and is not a main address (a struct offset, an instruction word):
//                 a on 3.0.0, b on 2.0.1a
//
// The library is built once per supported build (PKP_GAME_BUILD: 300, the default, or 201). On 3.0.0 the wrappers return their
// argument. On 2.0.1a, M and A look the 3.0.0 value up in core/pkp_layout_v201.inc, which tools/version_map generates: each pair was
// recorded when the value was moved from 2.0.1a to 3.0.0, so the table is exact for everything that existed then. A value missing from
// it is a compile error in the 2.0.1a build: 2.0.1a is kept at the features of the move (owner call, 2026-12-10), and a newer feature
// that needs main addresses is left out of that build (kGameBuild) instead of guessed.
#pragma once
#include <cstddef>
#include <cstdint>

#ifndef PKP_GAME_BUILD
#define PKP_GAME_BUILD 300
#endif

namespace nxrt::games::pkp {

inline constexpr int kGameBuild = PKP_GAME_BUILD;
inline constexpr uint64_t kMainBase = 0x7100000000ull;

namespace version_detail {

struct Pair {
    uint64_t v300, v201;
};

#if PKP_GAME_BUILD == 201
inline constexpr Pair kV201[] = {
#include "core/pkp_layout_v201.inc"
};
#else
inline constexpr Pair kV201[] = {{0, 0}};
#endif
inline constexpr size_t kV201Count = sizeof(kV201) / sizeof(kV201[0]);

// Not constexpr on purpose: reaching it in a constant evaluation makes M()/A() fail to compile, naming the call.
uint64_t value_has_no_2_0_1a_counterpart(uint64_t v300);

consteval uint64_t to_201(uint64_t v300) {
    size_t lo = 0, hi = kV201Count;
    while (lo < hi) {
        const size_t mid = (lo + hi) / 2;
        if (kV201[mid].v300 < v300) lo = mid + 1;
        else hi = mid;
    }
    if (lo < kV201Count && kV201[lo].v300 == v300) return kV201[lo].v201;
    return value_has_no_2_0_1a_counterpart(v300);
}

}  // namespace version_detail

consteval uint64_t M(uint64_t off) {
    if constexpr (PKP_GAME_BUILD == 201) return version_detail::to_201(off);
    return off;
}

consteval uint64_t A(uint64_t addr) { return kMainBase + M(addr - kMainBase); }

template <class T>
consteval T V300(T v300, T v201) {
    if constexpr (PKP_GAME_BUILD == 201) return v201;
    return v300;
}

}  // namespace nxrt::games::pkp
