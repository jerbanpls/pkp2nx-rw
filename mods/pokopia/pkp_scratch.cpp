// SPDX-License-Identifier: GPL-3.0-or-later
// Switch port: the scratch stack of guest::scratch (core/pkp_guest.h) is the game thread's own stack, 16 KiB below the point of the
// call. The hook's frames (the runtime's context and the handler's C frames) sit right below the game's sp; the gap keeps the handler's
// further calls clear of the scratch, and a game function called with this sp runs on the game thread's stack, which the game sized
// for its own calls of those same functions (an overflow there meets the thread's guard page and crashes cleanly).
//
// It used to be eight 32 KiB regions in .bss: the game's Settings screen functions needed more than 32 KiB and ran over the mods'
// hook table below them (2026-12-16, V1: a null handler call when the extra Settings tabs opened).
#include <cstdint>

namespace nxrt::games::pkp::guest {

uint64_t scratch_top() {
    uint64_t sp;
    __asm__ volatile("mov %0, sp" : "=r"(sp));
    return (sp - 0x4000) & ~uint64_t{0xf};
}

}  // namespace nxrt::games::pkp::guest
