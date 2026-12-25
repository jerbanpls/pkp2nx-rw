// SPDX-License-Identifier: GPL-3.0-or-later
// Ported to the Switch (Ounce2NX mod hooks) from upstream game-layer's ui/pkp_box_tabs_sort.cpp; changes marked "Switch port".
// Storage box tabs: the game's sort over the whole box (pkp_box_tabs_sort.h). Main 2.0.1a.
#include "ui/pkp_box_tabs_sort.h"
#include "core/pkp_game_version.h"
#include "core/pkp_guest.h"

#include <array>
#include <cstring>

#include "nxrt/log.h"

namespace nxrt::games::pkp::box_sort {
namespace {

constexpr const char* kTag = "pkp";
constexpr uint64_t kMerge = M(0x61c720);   // (-, Slot* first, count): tops equal stacks up from later ones
constexpr uint64_t kSort = M(0x61b8e0);    // (1 container, Slot* base, first, count <= 600): the game's order, empty slots last
constexpr uint32_t kMaxSlots = 600;

using guest::call;
using guest::rd;
using guest::wr;

// Switch port: no std::map (heap). Run buffers are fixed arrays; the totals are compared item by item (at most 600 slots, once per sort).
alignas(16) uint8_t g_run[kMaxSlots * items::kSlotSize];      // game thread; guest addresses are host addresses
alignas(16) uint8_t g_before[kMaxSlots * items::kSlotSize];

uint64_t payload_of(const uint8_t* slots, uint32_t i) {
    uint64_t p;
    std::memcpy(&p, slots + i * items::kSlotSize + items::kSlotPayload, sizeof(p));
    return p;
}
// How many of the item (packed bits 0..30) a run of slots holds.
uint32_t total_of(const uint8_t* slots, uint32_t count, uint32_t packed) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const uint64_t p = payload_of(slots, i);
        if (items::id_of(p) && (static_cast<uint32_t>(p) & 0x7fffffff) == packed) n += items::count_of(p);
    }
    return n;
}
// Both runs hold the same items in the same amounts.
bool same_totals(const uint8_t* a, const uint8_t* b, uint32_t count) {
    for (const uint8_t* run : {a, b})
        for (uint32_t i = 0; i < count; ++i) {
            const uint64_t p = payload_of(run, i);
            if (!items::id_of(p)) continue;
            const uint32_t packed = static_cast<uint32_t>(p) & 0x7fffffff;
            bool first = true;
            for (uint32_t j = 0; j < i && first; ++j) {
                const uint64_t q = payload_of(run, j);
                first = !(items::id_of(q) && (static_cast<uint32_t>(q) & 0x7fffffff) == packed);
            }
            if (first && total_of(a, count, packed) != total_of(b, count, packed)) return false;
        }
    return true;
}

}  // namespace

bool sort(::Ctx* c, uint64_t base, const box_tabs::BoxStorage& storage, const box_tabs::Tabs& tabs) {
    const uint32_t n = static_cast<uint32_t>(tabs.count) * storage.slots;
    if (!n) return false;
    if (n > kMaxSlots) {
        NXLOG_W(kTag, "storage box tabs: %d tabs of %u slots are more than the game sorts at once (%u): only the tab on screen is sorted",
                tabs.count, storage.slots, kMaxSlots);
        return false;
    }
    const auto slot = [&](uint32_t i) { return storage.payload(tabs.ids[i / storage.slots], i % storage.slots); };
    for (uint32_t i = 0; i < n; ++i)
        std::memcpy(g_run + i * items::kSlotSize, reinterpret_cast<const void*>(slot(i) - items::kSlotPayload), items::kSlotSize);
    std::memcpy(g_before, g_run, n * items::kSlotSize);
    const uint64_t at = reinterpret_cast<uint64_t>(g_run);
    call(c, base + kMerge, 1, at, n);
    call(c, base + kSort, 1, at, 0, n);
    // The sort clears an item it does not know and clamps a stack over the maximum: then every slot stays as it is.
    if (!same_totals(g_before, g_run, n)) {
        NXLOG_W(kTag, "storage box tabs: not sorted over the tabs: the game's sort would not keep every item");
        return false;
    }
    for (uint32_t i = 0; i < n; ++i) {
        wr<uint64_t>(slot(i), items::moved_into(rd<uint64_t>(slot(i)), payload_of(g_run, i)));
    }
    return true;
}

}  // namespace nxrt::games::pkp::box_sort
