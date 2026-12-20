// SPDX-License-Identifier: GPL-3.0-or-later
// Switch-only. "Finish all buildings now" (Settings > Mods, an action row; issue #4): every building under construction is finished in
// place. Owner, 2026-12-20: this replaces the Y-Y skip (press Y twice at a building's timer), which was opt-in and buggy; its hooks and
// probes are gone, and the old skip_build switch does nothing any more.
//
// What it relies on (main 3.0.0, SKIPBUILD.md section 6, options A+B; core/pkp_layout.h "building kits and construction"):
//  * The stage data's 16 build records, **(main + kCharaStatusRoot) + kBuildRecords + slot * kBuildRecordSize: +0 the building's 6-byte
//    key, +6 bit 0 active, +0x10 f32 start (seconds of the day), +0x20 a builder at work.
//  * kPlacedObjectByKey(&key) -> the building (the game's own lookup, called the same way at 0x4e2ac4). Before anything is written the
//    building must point back: its slot byte is this slot and its key bytes (+0x18 u32, +0x1c u16) are the record's.
//  * The building's vt+0x5c8 returns its build length in seconds (s0); +0x38 is the seconds built so far, a float the frame ticks raise
//    and stop at the length. Writing the length there (and moving the record's start back by it) lets the game's own ticks run the
//    scaffold steps and the normal completion (done notice, state 0xc, record cleared). No state byte is written, no tick is called.
//  * Only on game 3.0.0 (the length's vtable slot is the 3.0.0 one), only with a builder at work (the tick that finishes a building waits
//    for one), and during Link Play only on the host (a visitor's buildings are the host's).
#include "mods/pkp_skip_build.h"

#include <cmath>

#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "nxrt/log.h"

namespace nxrt::games::pkp::skip_build {
namespace {

constexpr const char* kTag = "pkp";
constexpr uint64_t kVtLength = 0x5c8;        // building vt (3.0.0): () -> s0 build length, seconds
constexpr uint8_t kStateDone = 0xc;          // building +kBuildState when finished
constexpr float kMaxLength = 86400.0f;       // a length is under a day (the timer wraps once at most)

using guest::ok;
using guest::rd;

uint64_t g_base = 0;

enum class Skip { Done, NoBuilder, NotFound, AlreadyDone, BadLength };

// One record: finish its building in place (SKIPBUILD.md section 6 A+B). rec is mapped (checked by the caller).
Skip finish_one(::Ctx* c, uint64_t root, uint32_t slot, uint64_t rec) {
    if (!rd<uint8_t>(rec + layout::kBuildRecordWorking)) return Skip::NoBuilder;
    const uint64_t obj = guest::call(c, g_base + layout::kPlacedObjectByKey, rec);
    // The building must point back at this record before anything is written.
    if (!ok(obj, layout::kBuildObjElapsed + 4) || !ok(obj + layout::kBuildObjKey, 6) || !ok(obj + layout::kBuildSlot, 1) ||
        !ok(obj + layout::kBuildState, 1) || rd<uint8_t>(obj + layout::kBuildSlot) != slot ||
        rd<uint32_t>(obj + layout::kBuildObjKey) != rd<uint32_t>(rec) || rd<uint16_t>(obj + layout::kBuildObjKey + 4) != rd<uint16_t>(rec + 4))
        return Skip::NotFound;
    if (rd<uint8_t>(obj + layout::kBuildState) == kStateDone) return Skip::AlreadyDone;
    const uint64_t vt = rd<uint64_t>(obj);
    if (!ok(vt + kVtLength, 8)) return Skip::BadLength;
    ::Ctx after;
    guest::call_nf<1, 0>(c, rd<uint64_t>(vt + kVtLength), {obj}, {}, &after);
    const float length = after.v[0].f[0];
    const float built = rd<float>(obj + layout::kBuildObjElapsed);
    if (!(length > 0.0f && length < kMaxLength) || !(built >= 0.0f)) return Skip::BadLength;
    if (built >= length) return Skip::AlreadyDone;   // the ticks finish it by themselves
    const float now = rd<float>(root + layout::kDaytime);
    float start = std::fmod(now - length + 86400.0f, 86400.0f);
    if (!(start >= 0.0f)) start = 0.0f;
    guest::wr<float>(rec + layout::kBuildRecordStart, start);
    guest::wr<float>(obj + layout::kBuildObjElapsed, length);
    NXLOG_I(kTag, "finish all buildings: slot %u finished (length %d s, %d s built before, start now %d s of the day)", slot,
            static_cast<int>(length), static_cast<int>(built), static_cast<int>(start));
    return Skip::Done;
}

void install(const FeatureInstall& in) { g_base = in.base; }

}  // namespace

bool finish_all(::Ctx* c) {
#if PKP_GAME_BUILD != 300
    (void)c;
    NXLOG_I(kTag, "finish all buildings: only on game 3.0.0, nothing changed");
    return false;
#else
    if (!g_base || !c) return false;
    if ((guest::call(c, g_base + layout::kIsOnline, 0) & 1) && !(guest::call(c, g_base + layout::kIsHost, 0) & 1)) {
        NXLOG_I(kTag, "finish all buildings: refused, Link Play and this console is not the host");
        return false;
    }
    const uint64_t root = guest::deref(guest::deref(g_base + layout::kCharaStatusRoot));
    if (!root || !ok(root + layout::kDaytime, 4) ||
        !ok(root + layout::kBuildRecords, layout::kBuildRecordCount * layout::kBuildRecordSize)) {
        NXLOG_I(kTag, "finish all buildings: no stage loaded, nothing changed");
        return false;
    }
    int done = 0, no_builder = 0, not_found = 0, bad = 0;
    for (uint32_t slot = 0; slot < layout::kBuildRecordCount; ++slot) {
        const uint64_t rec = root + layout::kBuildRecords + slot * layout::kBuildRecordSize;
        if (!(rd<uint8_t>(rec + layout::kBuildRecordActive) & 1)) continue;
        switch (finish_one(c, root, slot, rec)) {
            case Skip::Done: ++done; break;
            case Skip::NoBuilder: ++no_builder; break;
            case Skip::NotFound: ++not_found; break;
            case Skip::BadLength: ++bad; break;
            case Skip::AlreadyDone: break;
        }
    }
    NXLOG_I(kTag, "finish all buildings: %d finished, %d waiting for a builder, %d not found, %d not read", done, no_builder, not_found, bad);
    return done > 0;
#endif
}

extern const Feature kSkipBuildFeature;
const Feature kSkipBuildFeature = {.name = "skip_build", .install = &install};

}  // namespace nxrt::games::pkp::skip_build
