// SPDX-License-Identifier: GPL-3.0-or-later
// Ported to the Switch (Ounce2NX mod hooks) from upstream game-layer's input/pkp_aim.cpp; changes marked "Switch port".
// Switch port, what changed: the follow-camera path only (no mouse, touch pointer, debug drawing or host calls); the hooks are always
// installed and Key::CameraAim / Key::CameraAimReach are read live; the row helper's hook sits at main+0x77ab34 (the last pitch wrap
// instruction) because the instruction after it, where the PC build hooked (0x77ab38), is a cbz that the mod hooks cannot move; the maths
// is libm-free (game threads); the addresses named in the text below are the 2.0.1a ones the notes were written against.
// Camera aim: the highlighted cell or area of an ability or tool is aimed where the camera looks, not where the character faces.
// [pkp] camera_aim (on by default; 0 turns it off).
//
// The game's command target query 0x71002e19a0 (x1 = the character; every ability, tool and item preview and action asks it which
// cells are in front) reads the character's heading through the character's virtual +0x18 (the call returns at 0x71002e1a14 with s0 =
// the heading, radians, atan2(x, z) like player + 0x2404) and picks the forward cells from it. The mid hook at 0x71002e1a14, for the
// local player while the embedded follow camera is the active one, replaces s0 by the follow camera's yaw: atan2 of the horizontal part
// of (look-at + 0x50 - eye + 0x60). Nothing else changes: the character does not turn, the shapes, validity and the breaking and placing
// are the game's, and so is the reach without camera_aim_reach (below).
//
// The swing tools (the command-less actions 881..885: Rock Smash, Cut and their upgrades) do not ask that query. Their area is the
// attack's hit shape placed by the character's transform (virtual +0x38; +0x64 = the heading): the preview in 0x7100721e40 (ldr s9,
// [x0, #0x64] at 0x71007220d8; x22 = the character) and the live hit in 0x71006d9b40 (ldr s8, [x0, #0x64] at 0x71006d9d6c; x19 = the
// character), both feeding the shape constructor 0x71009db4c. Two more mid hooks right after those loads replace that heading by the
// same camera yaw, so the game still builds its own shape, reach and damage, only turned to the camera.
//
// The row (cell y) is chosen by the shared helper 0x71006f77b0 (called by the query, the swing shapes 0x7100721e40 / 0x71006d9b40 and
// the placement collectors): it reads the active camera's pitch (follow camera + 0xb0, negated, wrapped to +-pi/2) and sorts it into
// rows by five tuning angles (tuning1 + 0x414..0x424, degrees: up extreme, +2, +1, 0 lower bound, down extreme), giving the row offset
// -1 / 0 / +1 / +2 from the character's feet row, or the cell under the character for the down extreme. The mid hook at 0x71006f7918,
// right after the wrap (s5 = pitch; s4, s2, s1, s3, s0 = the five angles), walks the cell grid along the camera ray (eye + 0x60 ->
// look-at + 0x50); the first solid cell near the character gives the row, and s5 becomes the middle of the angle band
// that selects it (within 1 + camera_aim_reach cells, below). With no solid cell near, or a row out of the bands' range, the game's own
// band stays. The game keeps its shapes and validity.
//
// A floor cell the ray hits beside the character also gives the heading (the direction to that cell), so looking down picks that cell.
// When an ability's action really starts (0x710027e5d8 in StartAction, right before it records the action id: w28 = id, x19 = the
// action component) the character snaps to the same heading (its copy, the movement controller's and, in the save-data mode, the save's), so the animation plays toward the target. It does not turn otherwise.
//
// The aim is held for the action (#535): the view it was taken from (the camera ray's origin and direction) is kept at that start and every
// hook below reads the kept one while the action runs (the action component's id, layout::kActionId, still that ability's). The swing
// tools' live hit is built mid-animation (0x71006d9b40), and any query a command tool makes after its start reads the aim again, so with
// the live camera a turn after the press moved the hit to another cell. When the action ends (its id goes to 0, or another action starts) the live camera aims again.
//
// Reach, [pkp] camera_aim_reach (extra cells, default 0 = the game's own range). The game targets the forward cell next to the
// character: the query 0x71002e19a0 starts from the character's cell plus one cardinal step (kept at [x29 - 0xb8] x, y and
// [x29 - 0xb4] z) and the swing shapes sit about one cell ahead. With extra reach the ray accepts solid cells up to 1 + extra cells
// from the character's column (cells past the old two-cell box only in front of the character). When the first solid cell is outside
// the character's column, within 1 + extra cells (so one cell out without extra reach: the game's own cardinal step missed diagonal hits)
// and in a row the row hook can select, three more mid hooks move only the column to it: the query's start cell at
// 0x71002e1de8 (right after the game's own mouse-mode start cell, the only other writer; not for the nearby-object interaction
// 0x71002f7340, whose A-button target keeps the forward cell), the swing preview's shape position at 0x71007226bc (right before
// 0x710009db4c, x29 - 0x60) and the live hit's at 0x71006da610 (x29 - 0x80, tool path only: w22 set, x27 = the character). The shape
// moves by whole cells, so its size, rotation, row and in-cell offset stay the game's; the row, validity, breaking and placing too.
// The range holds up and down too (the developer's call: camera aim overrides the game's row limit): a hit past the bands the game can
// select, within 1 + extra rows (never fewer than the game's own), gets band 0 and its row moved in: the query's start row
// ([x29 - 0xb6]) and the swing shape's height (rows_down / rows_up / past_bands). The other row helper callers (the placement
// collectors and previews) have no row to move: past the bands they keep the game's band (band 0 there was the feet row, #663).
// Placing takes the cell in front of the hit, not the hit (#663: a held item went into the wall, or through a slot into the wall
// behind it): the query's callers that place (placing_query; the game's own screen-ray branches of the same callers take the cell
// beside the hit, player + 0x5a26) get the column of the empty cell the ray crossed last before the hit, within 1 + extra cells; the
// break collector and the tools keep the hit's.
// With no such hit, the query's start cell stays the game's (already a step along the camera's yaw, above). The swing shapes' position
// does not come from that heading: the live hit takes the character's stored attack position (+0x35c0), which lies in front of where the
// character faces, i.e. where it walks. So the two position hooks, with or without extra reach, turn that position around the character
// to the camera's yaw, keeping its distance (turn_shape): the selection follows the camera, never the walking direction.
//
// With the over-the-shoulder camera (pkp_shoulder_camera.cpp) the view is moved off the follow camera by an offset (pkp_view_offset.h): the
// ray of the row and reach hooks starts at the eye plus that offset, parallel to the camera's own, so it still goes through the crosshair.
// The yaw uses only the direction, which the offset does not change.
//
// The game's own Joy-Con 2 mouse mode (character + 0xaa81, the Mouse mode key: pkp_mouse_mode.cpp) aims with its pointer: while it is on,
// every hook here leaves the game alone (follow_camera answers 0).
#include "input/pkp_aim.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "core/pkp_view_offset.h"

#include <algorithm>
#include <cstring>

#include "nxrt/hooks.h"
#include "nxrt/log.h"
#include "nxrt/memory.h"

namespace nxrt::games::pkp {
namespace {

constexpr const char* kTag = "pkp";
constexpr uint64_t kHeadingRead = M(0x3101d4);      // mid: in the target query after the heading call (s0 = heading, kHeadingChar = character)
constexpr int kHeadingChar = V300(22, 28);          // the target query's character register at kHeadingRead (x22 on 3.0.0, x28 on 2.0.1a)
constexpr uint64_t kSwingPreview = M(0x7a6cbc);     // mid: in the swing preview shape after the heading load (s9 = heading, x22 = character)
constexpr uint64_t kSwingLive = M(0x75c4b0);        // mid: in the live hit shape after the heading load (s8 = heading, x19 = character)
// Switch port: the PC build hooked the row helper at 0x77ab38, a cbz (w21 = extremes allowed), which the mod hooks cannot move. The
// instruction before it is the helper's last pitch wrap, `fcsel s5, s5, s6, hi` (s6 = pi-ish wrap value, only read by this fcsel): a
// hook before it that sets s5 and s6 both to the new pitch makes the fcsel (whatever its condition) leave that pitch in s5, which is
// what the PC hook left. Nothing between the two instructions touches the other registers the hook reads (s0..s4, x22, x21, x29).
constexpr uint64_t kPitchRead = M(0x77ab34);        // mid: in the row helper at the last pitch wrap (s5 = pitch, x22 = character, w21 = extremes allowed)
using layout::kWorld;
constexpr uint64_t kCollisionMeta = M(0x36df706);   // u16[block id]: bit 0 = solid for the tool rays
constexpr uint64_t kActionStart = M(0x2a54f8);      // mid: StartAction, the action really starts (w28 = action id, x19 = action component)
constexpr uint64_t kActionOwner = 0x978;         // action component: the character
using layout::kAction;
using layout::kActionId;
constexpr uint32_t kFirstAbility = 878, kLastAbility = 885;  // the abilities' actions (Leafage, Rototiller, Water Gun, swing tools)
// character heading (layout::kHeading), save heading: both kPlayerMode and kPlayerModeByte 0 = the heading lives in the save data
using layout::kHeading;
using layout::kSaveRoot;
using layout::kSaveHeading;
using layout::kPlayerMode;
using layout::kPlayerModeByte;
constexpr uint64_t kMoveTable = M(0x36ee2a8);       // qword: + 0x58 + slot * 8 = the movement component of a local slot
using layout::kController;                       // movement component: the controller; + kControllerYaw its heading (what the model and attacks use)
constexpr uint64_t kControllerYaw = 0x64;
using layout::kPosition;
using layout::kPlayerManager;
constexpr uint64_t kCameraManager = M(0x36e3e90);   // qword: the camera manager
using layout::kManagerPlayer;
using layout::kMouseModeOn;
constexpr uint64_t kFollow = 0x10;               // camera manager + 0x10: the embedded follow camera of slot 0
constexpr uint64_t kActiveTable = V300(0xc98ull, 0xc58ull);        // + signed byte(manager + 0xcc8) * 8: the active camera pointer of slot 0
constexpr uint64_t kActiveIndex = V300(0xd08ull, 0xcc8ull);
constexpr uint64_t kLook = 0x50, kEye = 0x60;    // follow camera: look-at and eye (vec4)
constexpr uint64_t kSwingPreviewReturn = M(0x7a6fac), kSwingLiveReturn = M(0x75cb98);  // the row helper's return into the swing shapes
constexpr uint64_t kStepRows = V300(0x68b4ull, 0x5a84ull), kStepFlag = V300(0x68bcull, 0x5a8cull); // character: step count ahead (int) and its flag; the swing shapes raise by it
constexpr int kReach = 2;                          // cells from the character's column within which a hit is accepted without extra reach
constexpr uint64_t kQueryBase = M(0x3105f4);        // mid: in the target query after the start cell is final (kQueryChar = character, cell at x29 - 0xb8 / - 0xb4)
constexpr int kQueryChar = V300(26, 28);            // the target query's character register at kQueryBase (x26 on 3.0.0, x28 on 2.0.1a)
constexpr uint64_t kSwingPreviewPos = M(0x7a729c);  // mid: in the swing preview right before the shape constructor (x22 = character, position at x29 - 0x60)
constexpr uint64_t kSwingLivePos = M(0x75cd50);     // mid: in the live hit after the position is chosen (w22 = tool path, x27 = character, position at x29 - 0x80)
constexpr uint64_t kQueryRowReturn = M(0x310588);   // the row helper's return into the target query
constexpr uint64_t kInteractReturn = M(0x326588);   // the target query's return into the nearby-object interaction 0x2f7340
// The target query's returns into the callers that place: the placement collector 0x58aac0 (three calls), its validator 0x58b100 and
// the held item's target 0x40b9a0 (the preview cell; all three ask while a block is held), and the callers whose screen-ray branch
// takes the cell beside the hit (+0x5a26): 0x3e5c44, 0x598b14, 0x59bd4c, 0x5a0658.
constexpr uint64_t kPlacingReturns[] = {M(0x5f1f6c), M(0x5f1fc0), M(0x5f1ff4), M(0x5f3134), M(0x4538fc), M(0x429c94), M(0x600260), M(0x6033e0), M(0x607cf8)};
constexpr uint64_t kReachLogs = 8;               // reach column moves logged (on change)

using guest::rd;
using guest::wr;

// Switch port: libm-free maths for the game threads (inline instructions only).
inline float flr(float x) { return __builtin_floorf(x); }
inline float fabs_(float x) { return __builtin_fabsf(x); }
inline float sqrt_(float x) { return __builtin_sqrtf(x); }
inline bool finite_(float x) { return __builtin_isfinite(x); }
inline int iabs(int x) { return x < 0 ? -x : x; }
// atan2(y, x) in radians, error under 1e-5 (a minimax polynomial for atan on [0, 1], then the octant fold-out).
float atan2_(float y, float x) {
    const float ax = fabs_(x), ay = fabs_(y);
    const float mx = ax > ay ? ax : ay, mn = ax > ay ? ay : ax;
    if (!(mx > 0.f)) return 0.f;
    const float a = mn / mx, s = a * a;
    float r = a * (0.99997726f + s * (-0.33262347f + s * (0.19354346f + s * (-0.11643287f + s * (0.05265332f + s * -0.01172120f)))));
    if (ay > ax) r = 1.57079633f - r;
    if (x < 0.f) r = 3.14159265f - r;
    return y < 0.f ? -r : r;
}

// The camera an aim is taken from: the ray's origin (the follow camera's eye plus the view offset) and the camera's own look direction.
struct View {
    float eye[3] = {};
    float dir[3] = {};
};

// The aim of the ability action that started last (hook_action_start), held while that action runs.
struct Held {
    uint64_t ch = 0;   // 0: nothing held
    uint16_t action = 0;
    View view;
};

struct State {
    uint64_t base = 0;
    Held held;
    uint64_t logged = 0;
    uint64_t logged_pitch = 0;
    uint64_t logged_reach = 0;
    const char* last_what = nullptr;   // the last column move logged
    int last_cell[3] = {};
    int extra = 0;     // [pkp] camera_aim_reach
    int reach = kReach;
};
State g;

// Switch port: every hook starts here. False when camera aim is off (nothing is held then); else the reach is read live.
bool begin() {
    if (!settings::get_bool(settings::Key::CameraAim)) {
        g.held = {};
        return false;
    }
    const int extra = settings::get_int(settings::Key::CameraAimReach);
    g.extra = extra < 0 ? 0 : extra;
    g.reach = std::max(kReach, 1 + g.extra);
    return true;
}

// The follow camera of the local player's character ch while it is the active one, else 0.
uint64_t follow_camera(uint64_t ch) {
    const uint64_t mgr = rd<uint64_t>(g.base + kPlayerManager);
    if (!mgr || ch != rd<uint64_t>(mgr + kManagerPlayer)) return 0;
    if (rd<uint8_t>(ch + kMouseModeOn)) return 0;   // the game's mouse mode aims with its pointer
    const uint64_t cm = rd<uint64_t>(g.base + kCameraManager);
    if (!cm || !mem::is_mapped(cm, kActiveIndex + 1)) return 0;
    const int8_t slot = rd<int8_t>(cm + kActiveIndex);
    if (slot < 0 || rd<uint64_t>(cm + kActiveTable + static_cast<uint64_t>(slot) * 8) != cm + kFollow) return 0;
    return cm + kFollow;
}

// The follow camera cam's view now. The crosshair is the view's centre: with the over-the-shoulder camera (pkp_view_offset.h) the view is
// moved off the follow camera's eye and look-at by an offset, so the ray starts there and runs parallel (zero offset: the camera's own eye).
View live_view(uint64_t cam) {
    const view_offset::Offset vo = view_offset::get(0);   // the follow camera is the first player's
    const float fx = rd<float>(cam + kEye), fy = rd<float>(cam + kEye + 4), fz = rd<float>(cam + kEye + 8);
    View v;
    v.eye[0] = fx + vo.x, v.eye[1] = fy + vo.y, v.eye[2] = fz + vo.z;
    v.dir[0] = rd<float>(cam + kLook) - fx, v.dir[1] = rd<float>(cam + kLook + 4) - fy, v.dir[2] = rd<float>(cam + kLook + 8) - fz;
    return v;
}

uint16_t action_id(uint64_t ch) {
    const uint64_t act = rd<uint64_t>(ch + kAction);
    return act ? rd<uint16_t>(act + kActionId) : 0;
}

// The view the local player's character ch aims with: the one held for the ability action it runs, else the follow camera's. False when
// ch is not the local player or the follow camera is not the active one.
bool aim_view(uint64_t ch, View& v) {
    const uint64_t cam = follow_camera(ch);
    if (!cam) return false;
    if (g.held.ch) {
        if (g.held.ch == ch && action_id(ch) == g.held.action) {
            v = g.held.view;
            return true;
        }
        g.held = {};   // that action ended
    }
    v = live_view(cam);
    return true;
}

// True when cell (x, y, z) holds a block that is solid for the tool rays.
bool solid_cell(int x, int y, int z) {
    if (x < 0 || x > 2047 || z < 0 || z > 2047 || y < 0 || y > 127) return false;
    const uint64_t world = rd<uint64_t>(g.base + kWorld);
    if (!world) return false;
    const uint64_t map = rd<uint64_t>(world + layout::kWorldChunkMap), cells = rd<uint64_t>(world + layout::kWorldCells);
    if (!map || !cells) return false;
    const uint16_t chunk = rd<uint16_t>(map + static_cast<uint64_t>((x >> 5) + (z >> 5) * 64) * 2);
    if (chunk >= layout::kChunkSlots) return false;
    const uint16_t id = rd<uint16_t>(cells + chunk * layout::kChunkBytes +static_cast<uint64_t>((x & 31) | ((z & 31) << 5) | (y << 10)) * 3) & 0x7ff;
    return id != 0 && (rd<uint16_t>(g.base + kCollisionMeta + 2ull * id) & 1);
}

int feet_row(uint64_t ch) { return static_cast<int>(flr((rd<float>(ch + kPosition + 4) + 0.2f) / 100.f)); }

// h: cells from the character's column. bx, bz, bh: the column of the cell the ray crossed right before the hit, the side of the hit it
// came from, and its h; bh -1 when that cell was not tested empty (skipped as far or behind).
struct RayHit { int x = 0, y = 0, z = 0, h = 0, bx = 0, bz = 0, bh = 0; };

// Walk the cell grid along view v's ray from the eye; the first solid cell within reach cells of the character's column is the hit.
// Cells before the ray gets near the character are skipped; past the kReach box only cells in front of the character count.
bool camera_ray(const View& v, uint64_t ch, RayHit& r, int reach) {
    const float ex = v.eye[0], ey = v.eye[1], ez = v.eye[2];
    const float dx = v.dir[0], dy = v.dir[1], dz = v.dir[2];
    const float px = rd<float>(ch + kPosition), pz = rd<float>(ch + kPosition + 8);
    if (!(dx * dx + dz * dz > 1e-6f) || !finite_(ey) || !finite_(px) || !finite_(pz)) return false;
    const int cx = static_cast<int>(flr((px + 102400.f) / 100.f)), cz = static_cast<int>(flr((pz + 102400.f) / 100.f));
    int x = static_cast<int>(flr((ex + 102400.f) / 100.f)), y = static_cast<int>(flr(ey / 100.f)),
        z = static_cast<int>(flr((ez + 102400.f) / 100.f));
    const int sx = dx > 0.f ? 1 : -1, sy = dy > 0.f ? 1 : -1, sz = dz > 0.f ? 1 : -1;
    const float inf = 1e30f;
    const float tdx = fabs_(dx) > 1e-6f ? 100.f / fabs_(dx) : inf, tdy = fabs_(dy) > 1e-6f ? 100.f / fabs_(dy) : inf,
                tdz = fabs_(dz) > 1e-6f ? 100.f / fabs_(dz) : inf;
    float tx = tdx < inf ? ((dx > 0.f ? static_cast<float>(x + 1) * 100.f - 102400.f - ex : ex - (static_cast<float>(x) * 100.f - 102400.f)) / fabs_(dx)) : inf;
    float ty = tdy < inf ? ((dy > 0.f ? static_cast<float>(y + 1) * 100.f - ey : ey - static_cast<float>(y) * 100.f) / fabs_(dy)) : inf;
    float tz = tdz < inf ? ((dz > 0.f ? static_cast<float>(z + 1) * 100.f - 102400.f - ez : ez - (static_cast<float>(z) * 100.f - 102400.f)) / fabs_(dz)) : inf;
    bool near = false;
    int lx = 0, lz = 0, lh = -1;   // the last cell tested empty (lh -1: the cell before was not tested)
    for (int n = 0; n < 128; n++) {
        if (tx <= ty && tx <= tz) { x += sx; tx += tdx; }
        else if (ty <= tz) { y += sy; ty += tdy; }
        else { z += sz; tz += tdz; }
        const int h = std::max(iabs(x - cx), iabs(z - cz));
        if (h > reach) {
            if (near) break;
            lh = -1;
            continue;
        }
        near = true;
        if (h > kReach && (static_cast<float>(x) * 100.f - 102350.f - px) * dx + (static_cast<float>(z) * 100.f - 102350.f - pz) * dz <= 0.f) {
            lh = -1;
            continue;
        }
        if (solid_cell(x, y, z)) {
            r = {x, y, z, h, lx, lz, lh};
            return true;
        }
        lx = x, lz = z, lh = h;
    }
    return false;
}

// View v's yaw for character ch; a floor cell the ray hits beside the character gives the direction to that cell instead.
bool view_yaw(const View& v, uint64_t ch, float& yaw, int reach) {
    const float dx = v.dir[0], dz = v.dir[2];
    if (!(dx * dx + dz * dz > 1e-6f)) return false;
    yaw = atan2_(dx, dz);
    RayHit r;
    if (camera_ray(v, ch, r, reach) && r.h > 0 && r.y < feet_row(ch)) {
        yaw = atan2_(static_cast<float>(r.x) * 100.f - 102350.f - rd<float>(ch + kPosition),
                     static_cast<float>(r.z) * 100.f - 102350.f - rd<float>(ch + kPosition + 8));
    }
    return finite_(yaw);
}

// The aim's yaw for the local player's character ch, or false when ch is not the local player or the follow camera is not the active one.
bool camera_yaw(uint64_t ch, float& yaw, int reach) {
    View v;
    return aim_view(ch, v) && view_yaw(v, ch, yaw, reach);
}

void replace(::Ctx* c, unsigned reg, uint64_t ch, const char* what, int reach) {
    float yaw;
    if (!camera_yaw(ch, yaw, reach)) return;
    if (g.logged < 8) {
        g.logged++;
        const float old = c->v[reg].f[0];
        NXLOG_I(kTag, "camera aim: %s heading %ld.%02ld -> camera yaw %ld.%02ld", what, NXF2(old), NXF2(yaw));   // Switch port: no %f in the log
    }
    c->v[reg].f[0] = yaw;
}

// The target query whose frame pointer is fp was called by the nearby-object interaction: it keeps the old box (kReach).
bool interaction(uint64_t fp) { return rd<uint64_t>(fp + 8) - g.base == kInteractReturn; }

// The target query whose frame pointer is fp was called to place: it aims at the cell in front of the hit (kPlacingReturns).
bool placing_query(uint64_t fp) {
    const uint64_t ret = rd<uint64_t>(fp + 8) - g.base;
    for (const uint64_t r : kPlacingReturns)
        if (r == ret) return true;
    return false;
}

int hook_heading(::Ctx* c, uint64_t, void*) {
    if (!begin()) return 0;
    const bool ia = interaction(c->x[29]);
    replace(c, 0, c->x[kHeadingChar], "query", ia ? kReach : g.reach);
    return 0;
}
int hook_swing_preview(::Ctx* c, uint64_t, void*) {
    if (begin()) replace(c, 9, c->x[22], "swing preview", g.reach);
    return 0;
}
int hook_swing_live(::Ctx* c, uint64_t, void*) {
    if (begin()) replace(c, 8, c->x[19], "swing hit", g.reach);
    return 0;
}

// The row the swing shapes apply the band offset to: the feet row plus the step count when the step flag is set.
int swing_base_row(uint64_t ch) {
    const int steps = rd<uint8_t>(ch + kStepFlag) ? rd<int32_t>(ch + kStepRows) : 0;
    return feet_row(ch) + (steps >= -8 && steps <= 8 ? steps : 0);
}

// The camera ray's first solid cell outside the character's own column and within its range (1 + extra reach cells), in a row the row
// hook selects (lo..hi rows from base). One cell out counts too: the game's own pick is the character's cell plus a cardinal step of the
// heading, so a hit diagonal to the character (or at an angle that rounds to another side) was not the cell selected.
// placing: the column that counts is the one in front of the hit (r.bx, r.bz, r.bh), so a cell one out is reached through a slot too.
bool aim_hit(uint64_t ch, int base, int lo, int hi, RayHit& r, bool placing = false) {
    View v;
    const bool cam = aim_view(ch, v);
    const bool hit = cam && camera_ray(v, ch, r, g.reach);
    const int d = r.y - base;
    const int h = placing ? r.bh : r.h;
    return cam && hit && !(placing && h < 0) && h >= 1 && h <= 1 + g.extra && d >= lo && d <= hi;
}

// Vertical reach: camera aim's range is the same up and down as sideways (1 + extra cells), never less than the game's own rows (the
// query's bands reach -1..+2 rows from the feet, a swing's shape -1..+3 from its base). A hit past the bands (and inside that range)
// gets band 0 (hook_pitch) and its row moved in by whole cells: the query's start row, the swing shape's height.
int rows_down() { return -(1 + g.extra); }
int rows_up(bool swing) { return std::max(swing ? 3 : 2, 1 + g.extra); }
bool past_bands(int d, bool swing) { return swing ? d < -1 || d > 3 : d < -1 || d > 2; }

// A column move, logged when it differs from the last one logged.
void log_reach(const char* what, int ox, int oz, const RayHit& r) {
    if (g.logged_reach >= kReachLogs ||
        (what == g.last_what && r.x == g.last_cell[0] && r.y == g.last_cell[1] && r.z == g.last_cell[2]))
        return;
    g.logged_reach++;
    g.last_what = what, g.last_cell[0] = r.x, g.last_cell[1] = r.y, g.last_cell[2] = r.z;
    NXLOG_I(kTag, "camera aim: reach %s column %d,%d -> %d,%d (hit %d,%d,%d, %d cells out)", what, ox, oz, r.x, r.z, r.x, r.y, r.z, r.h);
}

// Target query: its start cell (the forward cell) moves to the column of the ray hit, or for a caller that places to the column in
// front of it; the row is still chosen after this (a hit past the bands: band 0 and the start row is the hit's). The nearby-object
// interaction keeps the game's forward cell.
int hook_query_base(::Ctx* c, uint64_t, void*) {
    if (!begin()) return 0;
    const uint64_t ch = c->x[kQueryChar], fp = c->x[29];
    if (interaction(fp)) return 0;
    const int ox = rd<int16_t>(fp - 0xb8), oz = rd<int16_t>(fp - 0xb4);
    RayHit r;
    const int feet = feet_row(ch);
    const bool placing = placing_query(fp);
    const bool move = aim_hit(ch, feet, rows_down(), rows_up(false), r, placing);
    const int nx = placing ? r.bx : r.x, nz = placing ? r.bz : r.z;
    const int oy = rd<int16_t>(fp - 0xb6);
    const int ny = move && past_bands(r.y - feet, false) ? r.y : oy;
    if (!move) return 0;
    if (ny != oy) wr<int16_t>(fp - 0xb6, static_cast<int16_t>(ny));
    wr<int16_t>(fp - 0xb8, static_cast<int16_t>(nx));
    wr<int16_t>(fp - 0xb4, static_cast<int16_t>(nz));
    log_reach("query", ox, oz, r);
    return 0;
}

// No ray hit to move to: the game's position (the character's stored one, +0x35c0, is placed in front of where the character faces, so
// while walking it is where the character walks) turned around the character to the camera's yaw, its distance kept. Without this the
// shape flipped between the aimed column and the walking direction each time a far hit came in and out of reach.
void turn_shape(uint64_t ch, uint64_t pos, float px, float pz) {
    View v;
    if (!aim_view(ch, v)) return;
    const float dx = v.dir[0], dz = v.dir[2];
    const float len = sqrt_(dx * dx + dz * dz);
    const float cx = rd<float>(ch + kPosition), cz = rd<float>(ch + kPosition + 8);
    const float ox = px - cx, oz = pz - cz, dist = sqrt_(ox * ox + oz * oz);
    if (!(len > 1e-3f) || !finite_(cx) || !finite_(cz) || !(dist > 1.f) || dist > 400.f) return;   // at the character, or not near it
    wr<float>(pos, cx + dx / len * dist);
    wr<float>(pos + 8, cz + dz / len * dist);
}

// Swing shape position (vec4 at pos): moved by whole cells into the column of the ray hit (and, past the bands, its height: the shape
// spans the band-0 row and the one above, moved to the hit's row and the one below), else turned to the camera.
void shift_shape(uint64_t ch, uint64_t pos, const char* what) {
    const float px = rd<float>(pos), pz = rd<float>(pos + 8);
    if (!finite_(px) || !finite_(pz)) return;
    RayHit r;
    // the swing asks for the band below the hit row (hook_pitch), bands -1..+2
    const int base = swing_base_row(ch);
    if (!aim_hit(ch, base, rows_down(), rows_up(true), r)) {
        turn_shape(ch, pos, px, pz);
        return;
    }
    const int cx = static_cast<int>(flr((px + 102400.f) / 100.f)), cz = static_cast<int>(flr((pz + 102400.f) / 100.f));
    if (past_bands(r.y - base, true)) {
        wr<float>(pos, px + static_cast<float>(r.x - cx) * 100.f);
        wr<float>(pos + 4, rd<float>(pos + 4) + static_cast<float>(r.y - 1 - base) * 100.f);
        wr<float>(pos + 8, pz + static_cast<float>(r.z - cz) * 100.f);
        log_reach(what, cx, cz, r);
    } else if (cx != r.x || cz != r.z) {
        wr<float>(pos, px + static_cast<float>(r.x - cx) * 100.f);
        wr<float>(pos + 8, pz + static_cast<float>(r.z - cz) * 100.f);
        log_reach(what, cx, cz, r);
    }
}

int hook_swing_preview_pos(::Ctx* c, uint64_t, void*) {
    if (begin()) shift_shape(c->x[22], c->x[29] - 0x60, "swing preview");
    return 0;
}

int hook_swing_live_pos(::Ctx* c, uint64_t, void*) {
    if (!begin()) return 0;
    const uint64_t ch = c->x[27];
    if ((c->x[22] & 0xff) == 0 || !ch) return 0;
    // the position is the character's stored one (+0x35c0, w = 1) or the transform's; the move to the hit column is the same for both
    shift_shape(ch, c->x[29] - 0x80, "swing hit");
    return 0;
}

// The row helper sorted the camera pitch (s5) into a row band; replace it by the middle of the band whose row holds the cell the
// camera ray hits. (Switch port: the hook runs before the helper's last wrap, so a new pitch goes into s6 too; see kPitchRead.)
int hook_pitch(::Ctx* c, uint64_t, void*) {
    if (!begin()) return 0;
    const uint64_t ch = c->x[22];
    View v;
    if (!aim_view(ch, v)) return 0;
    const int row = feet_row(ch);
    // the row the game applies the band offset to: the feet row; the swing shapes add the step count when the step flag is set
    const uint64_t ret = rd<uint64_t>(c->x[29] + 8) - g.base;
    const bool swing = ret == kSwingPreviewReturn || ret == kSwingLiveReturn;
    const int base = swing ? swing_base_row(ch) : row;
    const bool ia = ret == kQueryRowReturn && interaction(rd<uint64_t>(c->x[29]));
    // band 0 past the bands only where a hook moves the row to the hit (hook_query_base, shift_shape); for the others band 0 is the
    // feet row (#663), so they keep the game's band
    const bool moves_row = swing || (ret == kQueryRowReturn && !ia);
    RayHit r;
    const bool hit = camera_ray(v, ch, r, ia ? kReach : g.reach);
    const int d = r.y - base;
    // the cells out that hook_query_base judges the reach by: the cell in front of the hit for a query that places
    const int reach_h = ret == kQueryRowReturn && placing_query(rd<uint64_t>(c->x[29])) ? r.bh : r.h;
    // A swing's shape spans the band's row and the one above, and the game keeps only the upper one when it holds a block (0x7100409160):
    // ask for the row below the hit. The band of the lowest row keeps the floor in front when the row above it is empty.
    int band = swing ? std::max(d - 1, -1) : d;
    const float t0 = c->v[0].f[0], t1 = c->v[3].f[0], t2 = c->v[1].f[0], t3 = c->v[2].f[0], t4 = c->v[4].f[0];
    float pitch = __builtin_nanf("");                // not finite: the game's own band stays
    if (!hit) {}
    else if (r.h == 0 && r.y != row - 1) {}         // own column above the floor: the game's band
    else if (r.h == 0) pitch = t0 - 0.01f, band = -2;   // down extreme: the cell under the character
    else if (moves_row && reach_h >= 1 && reach_h <= 1 + g.extra && past_bands(d, swing) && d >= rows_down() && d <= rows_up(swing))
        pitch = (t1 + t2) * 0.5f, band = 0;          // past the bands: band 0, the row moved to the hit
    else if (band == -1) pitch = (t0 + t1) * 0.5f;
    else if (band == 0) pitch = (t1 + t2) * 0.5f;
    else if (band == 1) pitch = (t2 + t3) * 0.5f;
    else if (band == 2) pitch = t4 > t3 ? (t3 + t4) * 0.5f : t3;
    if (!finite_(pitch)) return 0;
    if (g.logged_pitch < 8) {
        g.logged_pitch++;
        const float before = c->v[5].f[0];
        NXLOG_I(kTag, "camera aim: row pitch %ld.%02ld -> %ld.%02ld (row %d of base %d, hit %d,%d,%d, extremes %u)", NXF2(before), NXF2(pitch), d, base,
                r.x, r.y, r.z, static_cast<unsigned>(c->x[21] & 0xffffffffu));
    }
    c->v[5].f[0] = pitch;
    c->v[6].f[0] = pitch;   // Switch port: the fcsel s5, s5, s6 that follows keeps this whichever way its condition goes
    return 0;
}

// An ability's action really starts: its aim is held until it ends (aim_view) and the character turns to it. The game stores the id at
// kActionId with the next instruction, so the held aim is taken from the live camera here, not through aim_view.
int hook_action_start(::Ctx* c, uint64_t, void*) {
    if (!begin()) return 0;
    const uint32_t id = static_cast<uint32_t>(c->x[28]) & 0xffff;
    if (id < kFirstAbility || id > kLastAbility) return 0;
    const uint64_t ch = rd<uint64_t>(c->x[19] + kActionOwner);
    if (!ch) return 0;
    const uint64_t cam = follow_camera(ch);
    if (!cam) return 0;
    g.held = {ch, static_cast<uint16_t>(id), live_view(cam)};
    float yaw;
    if (!view_yaw(g.held.view, ch, yaw, g.reach)) return 0;
    std::memcpy(reinterpret_cast<void*>(ch + kHeading), &yaw, sizeof yaw);
    const uint64_t moves = rd<uint64_t>(g.base + kMoveTable);
    const uint64_t move = moves ? rd<uint64_t>(moves + 0x58) : 0;  // ponytail: slot 0, the only player with a follow camera here
    if (move) std::memcpy(reinterpret_cast<void*>(move + kController + kControllerYaw), &yaw, sizeof yaw);
    const uint64_t save = rd<uint64_t>(g.base + kSaveRoot);
    const bool alt = rd<uint32_t>(ch + kPlayerMode) == 0 && rd<uint8_t>(ch + kPlayerModeByte) == 0;
    if (alt && save) std::memcpy(reinterpret_cast<void*>(save + kSaveHeading), &yaw, sizeof yaw);
    return 0;
}

// Switch port: the hooks are always installed (they can only be added at the game's start); camera_aim and camera_aim_reach are read
// live (begin), so the in-game Settings tab takes effect at once.
void install(const FeatureInstall& in) {
    const uint64_t base = in.base;
    g.base = base;
    in.hooks.add_mid(base + kSwingPreview, &hook_swing_preview);
    in.hooks.add_mid(base + kSwingLive, &hook_swing_live);
    in.hooks.add_mid(base + kActionStart, &hook_action_start);
    in.hooks.add_mid(base + kHeadingRead, &hook_heading);
    in.hooks.add_mid(base + kPitchRead, &hook_pitch);
    // the swing positions: the reach's column move, else turned to the camera (turn_shape), with or without extra reach
    in.hooks.add_mid(base + kSwingPreviewPos, &hook_swing_preview_pos);
    in.hooks.add_mid(base + kSwingLivePos, &hook_swing_live_pos);
    in.hooks.add_mid(base + kQueryBase, &hook_query_base);
    NXLOG_I(kTag, "camera aim: %s, reach +%d cells (hooks main+0x%llx, +0x%llx, +0x%llx, +0x%llx, +0x%llx)",
            settings::get_bool(settings::Key::CameraAim) ? "on" : "off", settings::get_int(settings::Key::CameraAimReach),
            static_cast<unsigned long long>(kHeadingRead), static_cast<unsigned long long>(kSwingPreview),
            static_cast<unsigned long long>(kSwingLive), static_cast<unsigned long long>(kPitchRead),
            static_cast<unsigned long long>(kActionStart));
}

}  // namespace

const Feature kAimFeature = {.name = "aim", .install = &install};

namespace aim {

uint64_t player() {
    const uint64_t mgr = g.base ? guest::deref(g.base + kPlayerManager) : 0;
    return mgr ? guest::deref(mgr + kManagerPlayer) : 0;
}

bool player_live() { return player() != 0; }

}  // namespace aim

}  // namespace nxrt::games::pkp
