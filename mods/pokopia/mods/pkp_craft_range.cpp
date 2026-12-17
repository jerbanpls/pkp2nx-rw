// SPDX-License-Identifier: GPL-3.0-or-later
// Unlimited Crafting Storage Range. Original mod: "Unlimited Crafting Storage Range" by cycalo (Pokopia Editor, Modtopia code mod,
// GPL-3.0-or-later), from ~/GitHub/pokopia-sync-0253/mods/unlimited-crafting-storage-range/src/unlimited_crafting_storage_range.c.
// Ported to the Switch (Ounce2NX mod hooks) from that file, for game 3.0.0; changes marked "Switch port".
//
// Crafting stations use the boxes in a 9-entry list on the player (player + kList, 8 bytes each: u32 packed grid position, u16 storage
// index, u8 storage kind, u8 flags). The game fills it with a scan of the one-block ring around the station (at most 4 boxes). After
// that scan this mod turns the list into "whole kind" entries: index 0xFFFE = every placed box of that kind, index 0xFFFD = nothing
// (a second box of a kind already covered), and adds one box of a kind when none stands next to the station. The two slot-range
// functions the craft code uses (count, and check / take) are taught those two indexes: the caller gets the slot range of all boxes
// of the kind. Kinds 1 (20-slot boxes, chests, crates) and 2 (the big storage box) are the storage boxes.
//
// Hook sites (3.0.0 main offsets; the Modtopia mod's 2.0.1 sites mapped as the task gave them, see the report):
//   scan_local   main+0x7d8190 (2.0.1 +0x7504f0), the bl right after the station's own scan: station x19. A mid hook that continues.
//   scan_shared  main+0x7d8288 (2.0.1 +0x7505e8), right after the scan for a station in use by a player: station x20, flag w21, who w19.
//   range_count  main+0x61a9c4 (2.0.1 +0x5b1c84), entry: (x0 pool, w1 kind, w2 index, w3, x4 *start, x5 *count) -> slot array
//   range_take   main+0x31d290 (2.0.1 +0x2ee4bc), entry: (w0 kind, w1 index, x2 *start, x3 *count) -> 1 for a known kind
//
// Switch port: the hooks are always installed (hooks can only be added at the game's start); Key::CraftRange is read live in the two
// scan hooks, which are the only ones that write the list. The range hooks answer only the two index values this mod writes (0xFFFE,
// 0xFFFD, never real indexes), so a list left from before the switch went off still reads right until the game's next scan.
// Game-side struct offsets that moved from 2.0.1 to 3.0.0 (read in the game's own scan 0x7d9180 and add-box 0x7da360, same code as
// 2.0.1's 0x7514e0 / 0x7526c0): the player holder's local / guest player +0x38 / +0x40 (layout::kManagerPlayer), the box list
// player + 0xb94c (2.0.1 0xaabc), the placed-object manager's map +0x4720 (2.0.1 0x46d0). The container tables, the registry record
// layout and the three game functions are upstream game-layer's layout.h values (kContainerSlotCounts etc., kCabinetRecords).
#include "mods/pkp_craft_range.h"

#include <atomic>
#include <cstdint>

#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "nxrt/log.h"

namespace nxrt::games::pkp {
namespace {

constexpr const char* kTag = "craft_range";

// ---- hook sites and game functions (main offsets, 3.0.0) ----
constexpr uint64_t kScanLocal = M(0x7d8190);
constexpr uint64_t kScanShared = M(0x7d8288);
constexpr uint64_t kRangeCount = M(0x61a9c4);
constexpr uint64_t kRangeTake = M(0x31d290);
constexpr uint64_t kIsGuest = M(0x20f34);       // (station, flag, who) -> bit 0 (2.0.1 0x207d4)
constexpr uint64_t kPlayerByIdx = M(0x2a85e0);  // (holder, int8 who) -> that player's object (2.0.1 0x2815c4)
constexpr uint64_t kAddBox = M(0x7da360);       // (station, gimmick, w2 flag, w3 who): adds one storage gimmick to the list (2.0.1 0x7526c0)

// ---- struct offsets (3.0.0) ----
constexpr uint64_t kList = 0xb94c;       // player + : the station's box list (2.0.1 0xaabc)
constexpr uint64_t kGimmickMap = 0x4720; // placed-object manager + : std::map position -> gimmick (2.0.1 0x46d0)
constexpr int kListN = 9;
constexpr uint32_t kAll = 0xFFFE, kNone = 0xFFFD;

uint64_t g_base = 0;
uint16_t g_extent[3];   // per kind: highest placed instance + 1 (written by the scan hooks, read by the range hooks, on game threads)
// Switch port: the game's own range functions write their answer here instead of into the caller's variables (the mod's SCRATCH bss
// word in the game); four u32: count's start and count, take's start and count.
alignas(16) uint32_t g_scratch[4];

// ---------------------------------------------------------------- guest memory (checked reads)
uint64_t r64(uint64_t a) { uint64_t v = 0; return a && guest::read(a, v) ? v : 0; }
uint16_t r16(uint64_t a) { uint16_t v = 0; return a && guest::read(a, v) ? v : 0; }
uint8_t r8(uint64_t a) { uint8_t v = 0; return a && guest::read(a, v) ? v : 0; }
void w16(uint64_t a, uint16_t v) { if (guest::ok(a, 2)) guest::wr<uint16_t>(a, v); }
void w32(uint64_t a, uint32_t v) { if (guest::ok(a, 4)) guest::wr<uint32_t>(a, v); }

bool enabled() { return settings::get_bool(settings::Key::CraftRange); }

// Off in Link Play (owner, 2026-12-16): the box lists are shared and a visitor's box access goes through the host, so each console
// would build its own list. Host and visitor alike (layout::kIsOnline).
std::atomic<uint32_t> g_online_logs{0};
bool online(::Ctx* c) {
    if (!(guest::call(c, g_base + layout::kIsOnline, 0) & 1)) return false;
    if (g_online_logs.fetch_add(1, std::memory_order_relaxed) < 3) NXLOG_I(kTag, "craft range: off during Link Play (the game's own range)");
    return true;
}

// The player whose list the station fills: the local one (flag bit 0), or a remote player by index.
uint64_t list_owner(::Ctx* c, uint64_t station, uint32_t flag, uint32_t who) {
    const uint64_t holder = r64(g_base + layout::kPlayerManager);
    if (!holder) return 0;
    if (!(flag & 1))
        return guest::call(c, g_base + kPlayerByIdx, holder, static_cast<uint64_t>(static_cast<int64_t>(static_cast<int8_t>(who))));
    if ((r16(station + 10) & 0x2000) && (guest::call(c, g_base + kIsGuest, station, flag, who) & 1))
        return r64(holder + layout::kManagerPlayer + 8);   // the guest player (2.0.1: holder + 0x38)
    return r64(holder + layout::kManagerPlayer);
}

// The gimmick standing at a grid position (the game's std::map of gimmicks by position), 0 if none.
uint64_t gimmick_at(uint64_t key) {
    const uint64_t mgr = r64(g_base + layout::kPlacedObjects);
    if (!mgr) return 0;
    const uint64_t header = mgr + kGimmickMap;
    uint64_t node = r64(header), best = header;
    for (int depth = 0; node && depth < 64; depth++) {   // lower_bound
        if (r64(node + 0x20) >= key) best = node, node = r64(node);
        else node = r64(node + 8);
    }
    if (best == header || r64(best + 0x20) != key) return 0;
    return r64(best + 0x28);
}

// ---------------------------------------------------------------- after the station's scan
void post(::Ctx* c, uint64_t station, uint32_t flag, uint32_t who) {
    flag &= 1;
    const uint64_t P = list_owner(c, station, flag, who);
    if (!P) return;
    const uint64_t list = P + kList;
    for (uint32_t kind = 1; kind <= 2; kind++) {
        const uint32_t first = r16(g_base + layout::kCabinetBases + 2 * kind), n = r16(g_base + layout::kCabinetCounts + 2 * kind);
        const uint64_t root = r64(g_base + layout::kSaveRoot);
        if (!root) return;
        const uint64_t reg = root + layout::kCabinetRecords;

        uint32_t extent = 0;   // highest placed instance + 1
        for (uint32_t i = 0; i < n; i++)
            if (r8(reg + layout::kCabinetRecordSize * (first + i) + layout::kCabinetFlags) & layout::kCabinetOccupied) extent = i + 1;
        __atomic_store_n(&g_extent[kind], static_cast<uint16_t>(extent), __ATOMIC_RELAXED);

        int covered = 0;   // entries of this kind: the first -> every box, the others -> nothing
        for (int i = 0; i < kListN; i++) {
            const uint64_t e = list + 8ull * i;
            if (r8(e + 6) != kind) continue;
            w16(e + 4, covered ? kNone : kAll);
            covered = 1;
        }
        if (covered) continue;

        // no box of this kind next to the station: add the first placed one the game accepts
        for (uint32_t i = 0; i < n && !covered; i++) {
            const uint64_t r = reg + layout::kCabinetRecordSize * (first + i);
            if (!(r8(r + layout::kCabinetFlags) & layout::kCabinetOccupied)) continue;
            const uint64_t key = r16(r + layout::kCabinetCellX) | static_cast<uint64_t>(r16(r + layout::kCabinetCellY)) << 16 |
                                 static_cast<uint64_t>(r16(r + layout::kCabinetCellZ)) << 32;
            const uint64_t g = gimmick_at(key);
            if (!g) continue;
            guest::call(c, g_base + kAddBox, station, g, flag, who);
            for (int j = 0; j < kListN; j++) {
                const uint64_t e = list + 8ull * j;
                if (r8(e + 6) != kind) continue;
                w16(e + 4, kAll);
                covered = 1;
                break;
            }
        }
    }
}

int h_scan_local(::Ctx* c, uint64_t, void*) {
    if (!enabled() || online(c)) return 0;
    post(c, c->x[19], 1, 0xFF);
    return 0;
}
int h_scan_shared(::Ctx* c, uint64_t, void*) {
    if (!enabled() || online(c)) return 0;
    post(c, c->x[20], static_cast<uint32_t>(c->x[21]), static_cast<uint32_t>(c->x[19]));
    return 0;
}

// ---------------------------------------------------------------- the slot ranges
// For an entry of ours the caller gets the range of every box of the kind (or none), written here. The game's own function still runs,
// for index 0, for its result and anything else it does, but writes its range to g_scratch.
bool ours(uint32_t kind, uint32_t index) { return (kind == 1 || kind == 2) && (index == kAll || index == kNone); }
void give_range(uint32_t kind, uint32_t index, uint64_t start, uint64_t count) {
    const uint32_t size = r16(g_base + layout::kContainerSlotCounts + 2 * kind);
    w32(start, r16(g_base + layout::kContainerSlotBases + 2 * kind));
    w32(count, index == kAll ? size * __atomic_load_n(&g_extent[kind], __ATOMIC_RELAXED) : 0);
}
int h_range_count(::Ctx* c, uint64_t, void*) {
    const uint32_t kind = static_cast<uint32_t>(c->x[1]) & 0xFF, index = static_cast<uint32_t>(c->x[2]) & 0xFFFF;
    if (static_cast<uint32_t>(c->x[2]) > 0xFFFF || !ours(kind, index)) return 0;
    give_range(kind, index, c->x[4], c->x[5]);
    c->x[2] = 0;
    c->x[4] = reinterpret_cast<uint64_t>(&g_scratch[0]);
    c->x[5] = reinterpret_cast<uint64_t>(&g_scratch[1]);
    return 0;
}
int h_range_take(::Ctx* c, uint64_t, void*) {
    const uint32_t kind = static_cast<uint32_t>(c->x[0]) & 0xFF, index = static_cast<uint32_t>(c->x[1]) & 0xFFFF;
    if (static_cast<uint32_t>(c->x[1]) > 0xFFFF || !ours(kind, index)) return 0;
    give_range(kind, index, c->x[2], c->x[3]);
    c->x[1] = 0;
    c->x[2] = reinterpret_cast<uint64_t>(&g_scratch[2]);
    c->x[3] = reinterpret_cast<uint64_t>(&g_scratch[3]);
    return 0;
}

void install(const FeatureInstall& in) {
    g_base = in.base;
    in.hooks.add_mid(in.base + kScanLocal, &h_scan_local);
    in.hooks.add_mid(in.base + kScanShared, &h_scan_shared);
    in.hooks.add_entry(in.base + kRangeCount, &h_range_count);
    in.hooks.add_entry(in.base + kRangeTake, &h_range_take);
    NXLOG_I(kTag, "crafting stations use every storage box at any distance: %s (hooks main+0x%llx, +0x%llx, +0x%llx, +0x%llx)",
            enabled() ? "on" : "off", static_cast<unsigned long long>(kScanLocal), static_cast<unsigned long long>(kScanShared),
            static_cast<unsigned long long>(kRangeCount), static_cast<unsigned long long>(kRangeTake));
}

}  // namespace

const Feature kCraftRangeFeature = {.name = "craft_range", .install = &install};

}  // namespace nxrt::games::pkp
