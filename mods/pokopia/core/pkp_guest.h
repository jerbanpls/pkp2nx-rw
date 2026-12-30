// SPDX-License-Identifier: GPL-3.0-or-later
// Ported to the Switch from upstream game-layer's core/pkp_guest.h; changes marked "Switch port".
// Game layer: guest memory and guest-call helpers shared by the game hooks (raw reads and writes, the address check, calls into
// lifted game code, the data-table row lookup). Header only; every helper is the exact code the hook files carried before.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "nxrt/dispatch.h"
#include "nxrt/memory.h"

namespace nxrt::games::pkp::guest {

// Raw guest reads and writes (guest addresses are host addresses). No check: the caller knows the range is mapped.
template <class T> T rd(uint64_t a) { T v; std::memcpy(&v, reinterpret_cast<const void*>(a), sizeof(T)); return v; }
template <class T> void wr(uint64_t a, T v) { std::memcpy(reinterpret_cast<void*>(a), &v, sizeof(T)); }

// The range is above the low 128 MiB (no null-based or small garbage pointer) and mapped.
// Switch port (2026-12-16): the PC's floor was 64 GiB. On the Switch the address space starts at 0x8000000 and the game's heap is placed
// at random: a V1 run had it at 0x707c00000, every read was refused and all the mods that read memory stood still (no Save prompt, no bag).
inline bool ok(uint64_t a, uint64_t n) { return a >= 0x8000000ull && mem::is_mapped(a, n); }

// Checked reads: false (out untouched) when the range is not ok().
inline bool read(uint64_t a, void* out, size_t n) {
    if (!ok(a, n)) return false;
    std::memcpy(out, reinterpret_cast<const void*>(a), n);
    return true;
}
template <class T> bool read(uint64_t a, T& out) { return read(a, &out, sizeof(T)); }
// The u64 at a when that range is ok(); 0 otherwise (deref(deref(x)) for a two-step pointer).
inline uint64_t deref(uint64_t a) {
    uint64_t p = 0;
    return read(a, p) ? p : 0;
}

// The text at a (0: none) into out, cut to len - 1 bytes, always 0 ended.
inline void read_text(uint64_t a, char* out, size_t len) {
    size_t n = 0;
    for (; a && n + 1 < len && ok(a + n, 1) && rd<char>(a + n); ++n) out[n] = rd<char>(a + n);
    out[n] = 0;
}

// Scratch below the game thread's stack, for a call's small by-pointer arguments (free at the frame tick and inside a hook, where
// the game's frame is above it): the value to pass as a call's sp, with the arguments from + 0x10 up (`room` bytes below the stack).
// Switch port: the game runs natively and the hook's own frames sit right below the game's sp, so the scratch is a separate stack
// (pkp_native_call.s): a call given this sp runs on it. One region per thread (pkp_scratch.cpp).
uint64_t scratch_top();
inline uint64_t scratch(::Ctx*, uint64_t room = 0x100) { return (scratch_top() - room) & ~uint64_t{0xf}; }

// Runs the guest function at `fn` (absolute) on `c` with x0..x(N-1) = args (missing ones 0) and, when sp is nonzero, that stack pointer.
// Registers past x(N-1) keep the caller's values. The whole context is restored afterwards; returns x0.
template <size_t N>
uint64_t call_n(::Ctx* c, uint64_t fn, const std::array<uint64_t, N>& args, uint64_t sp = 0) {
    const ::Ctx saved = *c;
    for (size_t i = 0; i < N; ++i) c->x[i] = args[i];
    dispatch_call(c, fn, sp);   // Switch port: sp 0 = this thread's stack
    const uint64_t r = c->x[0];
    *c = saved;
    return r;
}
// As call_n, with s0..s(M-1) = fargs too (the rest of v0..v(M-1) zero), for a function that takes floats. When `after` is given it
// gets the context as the call left it, for a result past x0 (a float in s0, a 16-byte struct in x0:x1).
template <size_t N, size_t M>
uint64_t call_nf(::Ctx* c, uint64_t fn, const std::array<uint64_t, N>& args, const std::array<float, M>& fargs, ::Ctx* after = nullptr,
                 uint64_t sp = 0) {
    const ::Ctx saved = *c;
    for (size_t i = 0; i < N; ++i) c->x[i] = args[i];
    for (size_t i = 0; i < M; ++i) {
        std::memset(&c->v[i], 0, sizeof c->v[i]);
        c->v[i].f[0] = fargs[i];
    }
    dispatch_call(c, fn, sp);   // Switch port: sp 0 = this thread's stack
    const uint64_t r = c->x[0];
    if (after) *after = *c;
    *c = saved;
    return r;
}
// The common form: x0..x4.
inline uint64_t call(::Ctx* c, uint64_t fn, uint64_t a0, uint64_t a1 = 0, uint64_t a2 = 0, uint64_t a3 = 0, uint64_t a4 = 0, uint64_t sp = 0) {
    return call_n<5>(c, fn, {a0, a1, a2, a3, a4}, sp);
}

// A row of one of the data-table manager's tables ([0x35618f0] + 0x10 + table offset), as the game looks it up:
// table->vtable[0x38](0)->vtable[0x30](id); 0 if none. N = the argument registers each of the two calls sets (see call_n).
template <size_t N>
uint64_t table_lookup(::Ctx* c, uint64_t table, uint32_t id) {
    const uint64_t rows = table ? call_n<N>(c, rd<uint64_t>(rd<uint64_t>(table) + 0x38), {table, 0}) : 0;
    return rows ? call_n<N>(c, rd<uint64_t>(rd<uint64_t>(rows) + 0x30), {rows, id}) : 0;
}

}  // namespace nxrt::games::pkp::guest
