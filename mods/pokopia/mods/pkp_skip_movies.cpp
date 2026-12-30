// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Skip Movies (Testing tab, off): the game's movies end about a second after they are called for, before their player is made.
//
// How game 3.0.0 plays a movie (main offsets). [main + kMovies] is the movie manager, read with one load (0x9e1f98, 0xf851d8). A movie that is
// called for (0xeb14c, 0xeb1b8) starts its load time at 0, and the manager's update (0x24c9d0, once a frame) takes it from state 1 to
// state 2. In state 2:
//  * 0xeacc0 adds the frame's seconds to the load time while no picture has come (+0x4d, cleared by the first one at 0xebb68). Past 8
//    seconds (0xeacf4) it gives the movie up, with the same steps as at a movie's end (0xeae54): it lets go of player and sound
//    (0xeb8a0, 0xeae90), clears the number, and goes to state 3, 0, and the next movie in line (0xeb080).
//  * 0xeaf84 makes the player, but not while the frames to wait (+0x6c8, one less an update, 8 after each movie) are above 0.
// So this sets both when a movie starts: a load time of 7 seconds, and more frames to wait than the last second has. No player, no decoder
// and no sound is started, and the game itself ends the movie.
//
// Why not at once: the scene with both movies first looks for number 1 in state 1 or 2 (0xf84f84, then 2 at 0xf84fec), one step a
// frame. A movie that is over before that look leaves it waiting forever. A story event only waits until none plays (0x495cd0).
#include "mods/pkp_skip_movies.h"

#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "nxrt/log.h"

namespace nxrt::games::pkp {
namespace {

constexpr float kLoadTime = 7.0f;       // of the game's 8 seconds
constexpr int32_t kFramesToWait = 120;  // two seconds at 60 a second

uint64_t g_base;

void frame(::Ctx* c) {
    if (!settings::get_bool(settings::Key::Testing) || !settings::get_bool(settings::Key::SkipMovies)) return;
    const uint64_t movies = guest::deref(g_base + layout::kMovies);
    if (!movies || !guest::ok(movies, layout::kMovieFramesToWait + 4)) return;
    const uint32_t state = guest::rd<uint32_t>(movies + layout::kMovieState);
    if ((state != layout::kMovieCalled && state != layout::kMoviePlays) || !guest::rd<uint8_t>(movies + layout::kMovieNoPicture) ||
        guest::rd<float>(movies + layout::kMovieLoadTime) >= kLoadTime)
        return;
    if (guest::call(c, g_base + layout::kIsOnline, 0) & 1) return;
    guest::wr(movies + layout::kMovieFramesToWait, kFramesToWait);
    guest::wr(movies + layout::kMovieLoadTime, kLoadTime);
    NXLOG_I("movies", "movie %u skipped", guest::rd<uint8_t>(movies + layout::kMovieNumber));
}

void install(const FeatureInstall& in) { g_base = in.base; }

}  // namespace

const Feature kSkipMoviesFeature = {.name = "skip_movies", .install = &install, .game_frame = &frame};

}  // namespace nxrt::games::pkp
