# Switch 1 audit: what is not needed

2026-12-24. The goal: only what a Switch 1 needs to build and run is compiled, linked or run.
The game itself is a Switch 2 game, so code is not removed because it says "Switch 2".

How to read the tables

- **Status**: REWRITTEN (our own new code), LEGACY (code from Ounce2NX), ORPHANED (superseded, nothing uses it), MODS, VENDORED (third party).
- **Bucket**: 1 shim (the game needs it, keep), 2 stub (smallest valid answer, keep), 3 bloat (can go), - (not a Switch 2 matter).
- **Risk**: LOW is provably unused or build only. MED needs the owner's yes and a console test. HIGH needs numbers from a console first.
- **Payoff**: "0 B" means that the linker already threw the code away; the removal only tidies the source.
- Sizes come from the link map and the built files. **Nothing here was run or measured on a console.**

## Result

| File | Before | After | Change |
|---|---|---|---|
| `build/pkp2nx-game.nso` | 1,800,572 | 1,799,920 | -652 |
| `build/PKP2NX.nro` | 4,313,114 | 4,274,190 | -38,924 |
| `build/PKP2NX-Rescue.nro` | 811,118 | 811,118 | 0 |

In the runtime, `.text` is 704 bytes smaller and `.bss` 96 bytes. The cuts are mostly a tidier source: the large savings
are in the MED items below.

## Runtime, common code and mods: LOW

| Item | Status | Bucket | Risk | Payoff | Done in commit / deferred |
|---|---|---|---|---|---|
| `core/pkp_site_check.h`, `core/pkp_text.h` | ORPHANED | 3 | LOW | 0 B | done, 5aa36de |
| `core/pkp_view_offset.{h,cpp}` and its use in the aim | MODS | 3 | LOW | about 100 B code, 48 B RAM | done, 5aa36de |
| `mods/pkp_pause_trace.cpp` | MODS | 3 | LOW | 0 B | done, 5aa36de; its notes are kept outside this tree |
| Game version 2.0.1a branch in `core/pkp_game_version.h` | ORPHANED | 3 | LOW | 0 B | done, 5aa36de; the `V300(a, b)` lines and the `PKP_GAME_BUILD` guards stay |
| `aim::player`, `aim::player_live`, `layout_of`, `put_island_time`, `save_now::request` | MODS | 3 | LOW | 0 B | done, 5aa36de; the PUT path inside `begin()` stays for a second look |
| `o2n_summary_read` | REWRITTEN | 3 | LOW | 0 B | done, 2e593cb |
| `o2n_sd_cstest_dir`, `O2N_CSTEST_DIR`, `g_cstest` | ORPHANED | 3 | LOW | 96 B RAM | done, 2e593cb |
| Unused macros: `O2N_ALIGN_DOWN`, `O2N_ISLAND_PATH`, `O2N_ISLAND_PORT`, `NXLOG_D`, `O2N_COMMIT_REPEAT_MAX`, `O2N_FPS_OFF_MAGIC`, `O2N_MV_SENT_FIRST` | LEGACY, REWRITTEN | 3 | LOW | 0 B | done, 2e593cb |
| `IpcCall.arg_changed` and its six writes | LEGACY | 3 | LOW | a few stores a call | done, b41660b |
| `o2n_game_log_count` | REWRITTEN | 3 | LOW | 0 B | deferred: a comparison test outside this tree calls it |
| `o2n_hook_encode`, `o2n_probe_encode` | REWRITTEN | 3 | LOW | 0 B | deferred: same reason |
| `o2n_rewrite_stub_words`, `o2n_site_kind_name` | REWRITTEN | 3 | LOW | 0 B | deferred: same reason |
| `o2n_zram_commit_live` | REWRITTEN | 3 | LOW | 0 B | deferred: same reason |

## Runtime, common code and mods: MED and HIGH, all deferred

| Item | Status | Bucket | Risk | Payoff | Done in commit / deferred |
|---|---|---|---|---|---|
| Log ring of 8192 lines (`log.c`), 2048 instead | LEGACY | 3 | MED | about 1.6 MB RAM | deferred: check the burst of lines at start first |
| `g_freeze_hits`, `g_play_hits` (`stall_prof.c`), only with Diagnostics | LEGACY | 3 | MED | 384 KB RAM | deferred |
| `g_window` (`romfs_io.c`), only with the read-ahead setting | REWRITTEN | 3 | MED | 256 KB RAM when off | deferred |
| `g_recent` (`romfs_io.c`), only for dump keys | REWRITTEN | 3 | MED | up to 384 KB RAM | deferred |
| `g_probation` (`zram.c`), only with RAM compression | REWRITTEN | 3 | MED | 128 KB RAM | deferred |
| `g_keys` (`ipc_table.c`), 1024 entries | LEGACY | 3 | MED | about 192 KB RAM | deferred |
| Status round every 5 s (`boot_run.c`) holds the request lock | REWRITTEN | 3 | MED | possible short hitches | deferred |
| Bookkeeping of each request (`ipc.c`) | LEGACY | 3 | MED | one hash and one lock a request | deferred |
| Counters of each system call (`gate.c`) | LEGACY | 3 | MED | two shared atomic adds a call | deferred |
| Two loading pictures, one used a start | LEGACY | 3 | MED | up to 131 KB file and RAM | deferred: a setting picks the picture |
| `log_raw`, `keep_raw` (`ipc.c`) | LEGACY | 3 | MED | small | deferred |
| Removal of old screenshots at each log start (`logfile.c`) | REWRITTEN | 3 | MED | up to 32 card calls a start | deferred |
| `o2n_selftest` at start | REWRITTEN | 3 | MED | start time, not measured | deferred: a safety check, measure first |
| `time_faults` (`commit_test.c`) | REWRITTEN | 3 | MED | start time | deferred |
| Dead profile keys `gpu_bind_cache`, `gpu_tiled_cache`, `gpu_passthrough_test`, `zalias_probe`, `gpu_gs_fold` | LEGACY | 3 | MED | about 1 KB | deferred: players' files have them; never add them to `k_gone_keys`, that stops the start |
| About 50 profile keys that no shipped profile sets | LEGACY | 3 | MED | part of about 35 KB code | deferred: in groups, later |
| `mods/pkp_vib_trace.cpp` | MODS | 3 | MED | 0 B | deferred: kept until rumble is done |
| 819 unused offsets in `core/pkp_layout.h` | MODS | 3 | MED | 0 B | deferred: they are finds and should be kept somewhere |
| Loading of extra modules (`ro.c`, `nro.c`) | REWRITTEN | 1 or 3 | HIGH | about 10 KB code, 59 KB RAM | deferred: not known whether the game loads any |
| Add-on content (`ipc_aoc_command`, `o2n_aoc_start`) | LEGACY | 1 | HIGH | small | keep |

## Graphics

| Item | Status | Bucket | Risk | Payoff | Done in commit / deferred |
|---|---|---|---|---|---|
| `pe_resources`, `spirv_module` in the runtime build | VENDORED | 3 | LOW | build time | done, 0c715ed; the sources stay for the PC tool |
| `o2n_movie_wake_worker` only used in `movie.c` | REWRITTEN | 3 | LOW | 0 B | done, f16a764 |
| `vd_enter`, `vd_leave`, `vd_wake_worker` only used in `vdec.c` | REWRITTEN | 3 | LOW | 0 B | deferred: a comparison test outside this tree calls them |
| 16 libvpx files that are never linked | VENDORED | 3 | LOW | build time | deferred: the folder is an unchanged subset of upstream, advice is to leave it |
| `g_fr`, flight recorder | REWRITTEN | 3 | MED | 2 MB RAM | deferred |
| `g_nvn_reg_img`, image registrations for reports | REWRITTEN | 3 | MED | 655 KB RAM | deferred |
| `g_wlog`, write log | REWRITTEN | 3 | MED | 256 KB RAM, a record for each target, clear and copy | deferred |
| `g_seen_key`, `g_seen_tick`, `g_gap` | REWRITTEN | 3 | MED | 256 KB RAM | deferred |
| Set in `note_missing` | REWRITTEN | 3 | MED | 128 KB RAM | deferred |
| `g_trial` | REWRITTEN | 3 | MED | 106 KB RAM | deferred |
| `g_own_buf` | REWRITTEN | 3 | MED | 64 KB RAM | deferred |
| `bar`, pixels of the loading bar | REWRITTEN | 3 | MED | 122 KB RAM after the start | deferred |
| Tables of the frame timestamps (`g_fp` and others) | REWRITTEN | 3 | MED | about 200 KB RAM | deferred |
| `fp_note_present`: thread times at each present | REWRITTEN | 3 | MED | up to 8 system calls a frame | deferred |
| Runtime upscalers and their 11 shaders | LEGACY | 3 | MED | about 14 KB code, 41 KB shaders | deferred: a player's own profile can use them |
| Present gate, frame steps, unshown frames | LEGACY | 3 | MED | about 8.8 KB code, 49 KB RAM | deferred: planned for later use |
| Test switches (`gpu_bisect`, `gpu_skip`, `gpu_marks` and others) | LEGACY | 3 | MED | about 5 KB code | deferred until the speed work is done |
| `gpu_bind_cache`, `gpu_tiled_cache` lines in `profile.ini` | LEGACY | 3 | MED | tidy | deferred, with the dead keys above |
| `o2n_nvn_implemented` | REWRITTEN | 3 | MED | 0 B | deferred: the file is being rewritten |
| `o2n_nvn_dk_kind`, `o2n_nvn_set_api_minor` | REWRITTEN | 3 | MED | 0 B | deferred: tests call them |
| `g_keys` (`nvn.c`), size | REWRITTEN | 1 | HIGH | up to 1.5 MB RAM | deferred: read its use after a long session |
| `g_nvn_reg_tex`, size | REWRITTEN | 1 | HIGH | up to 1.9 MB RAM | deferred: log its use first |
| `NVN_MAX_POOLS`, `NVN_MAX_SYNCS` in `g_nvn` | REWRITTEN | 1 | HIGH | up to about 2 MB RAM | deferred: log its use first |

All items above in `nvn.c`, `nvn_dk.c` and `nvn_priv.h` also wait because those files are being rewritten.

## Build, apps and tools

| Item | Status | Bucket | Risk | Payoff | Done in commit / deferred |
|---|---|---|---|---|---|
| Demo texts of borealis in the apps' files | VENDORED | 3 | LOW | 38,924 B of PKP2NX.nro, less to read at start | done, 9beacfb; an old build folder keeps `demo.json` and `scroll.json` until they are deleted there |
| `remove.c`, `settings_model.c` in the runtime build | REWRITTEN | 3 | LOW | build time | done, 0c715ed; the settings app still has them |
| `sum_word` in `tools/shaders/o2n_cra.py` | LEGACY | 3 | LOW | tidy | done, f96ec0c |
| Save editor getters without a caller | REWRITTEN | 3 | LOW | 0 to few bytes | deferred: may get rows in the editor |
| Link map for the settings app | REWRITTEN | - | LOW | makes the 3 MB program measurable | deferred: an addition, not a cut |
| One `std::istringstream` in `rescue.cpp` | REWRITTEN | - | MED | estimate 300 to 400 KB in the rescue app, and again in PKP2NX.nro | deferred: update and rescue code |
| Material font in PKP2NX.nro | VENDORED | 3 | MED | 139,537 B | deferred: a console must show that no sign is missing |
| Unwind tables in the runtime | - | - | MED | about 148 KB RAM | deferred: never in the settings app, it uses exceptions |
| `shaders.gsfold` tools and push | ORPHANED | 3 | MED | about 650 lines, one step less a shader build | deferred: keep the name in the removal lists |
| Readers of other games' archives in `tools/shaders/shaderfind` | LEGACY | 3 | MED | PC only | deferred: owner's choice |
| Comments in `nvn_dk.c` that name files which do not exist | LEGACY | 3 | MED | none | deferred: the file is being rewritten |
| `-Os` for the rescue app | REWRITTEN | - | MED | small | deferred: the `istringstream` item does more |
| `-mcpu` instead of `-march` and `-mtune`, `--gc-sections` by hand | REWRITTEN | - | - | none | no change needed |
| Link-time optimisation | REWRITTEN | - | HIGH | unknown | not recommended: flags for single files and assembler hooks could break unseen |

## Looks like bloat, but the game needs it

Keep: the answers for GameShare, Joy-Con 2 mouse, DLSS, HDR, VRR and 4K; the Switch 2 command tables; the applet, audio, font
and screenshot translation; the conversion of the texture order; the folding of the CPU cores; lazy memory; and the part of the
graphics self-test that decides how the runtime works.

## The heaviest legacy hotspots

1. **Call gate and service bridge** (`gate.c`, `ipc*.c`, `iface.c`): about 48 KB code and 0.34 MB RAM, work on each system call and request. The bookkeeping is the part that can go.
2. **Lazy memory for the Switch 2 heap** (`reclaim.c`, `zram.c`, `commit*`, `heapalias.c`, `pinfault.c`): about 45 KB code, 0.55 MB RAM, repeated passes. Needed; only `zram.c` is optional.
3. **Reports inside `nvn_dk.c`**: about 50 KB code, 80 KB of texts and about 3.5 MB of buffers that sit idle while the log is off.
4. **Fixed tables sized for any Switch 2 game** (`g_keys`, `g_nvn_reg_tex`, `g_nvn`): 8.3 MB RAM together. Their real use must be measured first.
5. **Logs, stall reports and profile keys** (`log.c`, `stall*`, `config.c`, `boot_check.c`, `boot_apply.c`): about 2.7 MB RAM and 35 KB code. The most memory for the least risk.
