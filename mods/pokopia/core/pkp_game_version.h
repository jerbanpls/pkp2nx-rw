// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: which build of the game's main this library is compiled for, and the wrappers every main address in the game layer is
// written with. Source values are those of game version 3.0.0 (main build 24b7f279...), the version players are asked for.
//
//   M(off)        an offset in main (a function, an instruction, a global): base + M(off) is the address
//   A(addr)       an absolute address in main (0x71...; main is mapped at 0x7100000000)
//   V300(a, b)    a value that differs between the builds and is not a main address (a struct offset, an instruction word):
//                 a on 3.0.0, b on 2.0.1a (kept in the source as a record)
//
// This port is built for 3.0.0 only: the wrappers return their (first) argument.
#pragma once
#include <cstdint>

#define PKP_GAME_BUILD 300

namespace nxrt::games::pkp {

inline constexpr int kGameBuild = PKP_GAME_BUILD;
inline constexpr uint64_t kMainBase = 0x7100000000ull;

consteval uint64_t M(uint64_t off) { return off; }

consteval uint64_t A(uint64_t addr) { return kMainBase + M(addr - kMainBase); }

template <class T>
consteval T V300(T v300, T /*v201*/) {
    return v300;
}

}  // namespace nxrt::games::pkp
