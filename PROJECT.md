# PROJECT.md: PKP2NX (`pkp2nx-rw`)

The working guide for this repository: what it is, where things live, how to add things, how to build and check.
For agents and for the owner. The owner's global rules come first; this file only adds what is
true for this project. Current state and decisions live in the owner's handoff, not here.

## 1. What the project is
PKP2NX runs Pokopia (3.0.0 and 2.0.1a) natively on a Switch 1 from the player's own dump. It began on
Ounce2NX (`upstream` remote, fetch only), has been written anew since, and adds Link Play over `ldn_mitm`, self-hosted LAN Cloud Islands, mods,
a save editor and updates on the console. Public repository, GPL-3.0-or-later. Releases go to this repository's
GitHub releases (`.github/workflows/release.yml`); the website is pkp2nx.com.

## 2. Where things live
| Folder | What | Notes |
|---|---|---|
| `src/runtime/` | The runtime loaded as the game's `main` (`build/pkp2nx-game.nso`): boot, NVN to deko3d, memory, movies, hooks | shared engine, no game values |
| `src/common/` | Portable code for title, settings app and runtime; builds on the PC too (see its README) | some files run on game threads |
| `src/game/` | `main.c` of every installed title | no title IDs here |
| `src/settings/` | The console settings app `PKP2NX.nro` and the Rescue app, incl. the console updater | |
| `src/gui/` | Desktop app (`make gui`, borealis + SDL2) | |
| `src/save_editor/`, `src/mtp/`, `src/borealis_notify/` | Save editor, MTP helper, notifications | |
| `include/o2n/` | Shared headers (`config.h`, `modhook.h`, `s2only.h`, ...) | |
| `mods/pokopia/` | Code mods built into the runtime (`pkp_mods.cpp`, `pkp_settings.cpp`, `core/`, `mods/`, `ui/`, `input/`) | game-only code lives here |
| `games/pokopia/` | Game profile: `profile.ini`, `patches/`, `versions/<n>/` asm and patches, `custom_shaders/` | `local.ini` is machine-local, git-ignored |
| `tools/engine/` | `o2n_fetch.py` and the desktop app's engine scripts | ships with the app |
| `tools/shaders/`, `tools/lsfg/`, `tools/host/`, `tools/logdrop/` | Shader tools, frame generation, host helpers and tests, private log receiver | |
| `android/` | Phone app that builds the shader pack (`docs/building.md`, "The phone app") | no permission to go online, no console keys |
| `scripts/` | Build, pack, release and check scripts (`build.sh`, `pack-game.py`, `sdftp.py`, `check-*`) | |
| `tests/` | Host tests (Python `unittest`; some build C/C++ sources under sanitizers) | |
| `third_party/` | Vendored code with licenses (`third_party/licenses/`) | listed in `THIRD_PARTY.md`, `docs/licences.md` |
| `docs/` | Player and developer guides | public |
| `build/`, `external/`, `.env`, `private/` | Build output, fetched tools, local settings, owner's private notes | git-ignored, never commit |

## 3. Shared helpers: use the one that exists
| Need | Use (file and function) |
|---|---|
| Read or write `settings.ini` / `game.ini` / `update.ini` | `src/common/config.c` (`include/o2n/config.h`; `o2n_update_load`, `o2n_update_save`) |
| Log from the runtime | `src/common/log.c` (lock-free ring); mods use `NXLOG_*` from `mods/pokopia/nxrt/log.h` |
| Read game memory from a mod | `mods/pokopia/core/pkp_guest.h`; known offsets in `core/pkp_layout.h` |
| A mod setting | `kRows` in `mods/pokopia/pkp_settings.cpp` + `Key` in `core/pkp_settings.h`; read with `settings::get_bool` |
| HTTP from a mod (island time) | `mods/pokopia/core/pkp_http.h` (the game's own sockets, one request at a time) |
| Console update download | `src/settings/update_http.cpp` (host allow list), `update.cpp`, `update_ui.cpp` |
| Desktop GitHub access | `tools/engine/o2n_fetch.py` (`updates`, `app-update`, `repo`, `source`, `toolkit`) |
| Strings and formatting on game threads | `src/common/util.c` |

## 4. How to add things
1. **A code mod (feature):** one file under `mods/pokopia/mods/` (or `ui/`, `input/`), listed in `pkp_mods.cpp`;
   follow `docs/modding.md` ("A feature", "Hooks", "What handlers must not do"). Build with `make app`.
2. **A mod setting:** a row in `kRows` (`pkp_settings.cpp`) and a `Key` in `core/pkp_settings.h` (name, type,
   default, range, opt-in, one-line note). It shows in the in-game Settings tab and is saved in `mods.ini`.
   Describe it in `docs/settings.md`.
3. **A runtime setting:** a field in `include/o2n/config.h`, its default, load and save in `src/common/config.c`,
   then the settings app row in `src/settings/`. Describe it in `docs/settings.md`.
4. **A new offset:** add it to `core/pkp_layout.h` with what it means; numbers only, never game code.
5. **A new network connection:** update `PRIVACY.md` in the same change.
6. **A README change:** update every `README.<lang>.md`; `scripts/check-readme-translations.py`
   checks them. It also fails when the README or the known issues in `docs/faq.md` still name an older version
   than `version.h`; a release cannot be
   built then.
7. **New third-party code:** license file kept, listed in `THIRD_PARTY.md`, `docs/licences.md` and
   `scripts/licences.ini`.

## 5. Project-only rules
- Line endings are LF everywhere (`.gitattributes` `* text=auto eol=lf`, `.editorconfig`). Indent 4; Markdown,
  JSON and YAML 2.
- The pre-commit hook (`.githooks/pre-commit`) runs `scripts/check-public-tree.sh`; CI (`public-check.yml`) runs it
  and `tests/test_public_messages.sh` on every push and pull request. Fix what it finds; do not weaken the check.
- Never commit build output (`*.nso`, `*.nro`, `*.nsp`, `*.npdm`, ...), keys, `.env`, `games/*/local.ini` or `private/`.
- `src/common/log.c`, `util.c`, `romfs.c`, `commit.c` and `nvn_cmd.c` run on game threads: no newlib, no floating point.
- Mods install only on the game build they check for (`pkp_mods.cpp`); see `docs/modding.md`.
- Release builds are made on Ubuntu 22.04 (glibc limit) by the release workflow, from a git checkout.
- The downloads carry of this repository what `git archive` gives: `.gitattributes` leaves out our tests, charts and
  release tools. A new script that no player needs gets a line there.
- After a full release, run `scripts/publish-testing-feed.sh` with its tag. Otherwise "Test builds: on" keeps offering
  the older test build.

## 6. Build and verify
From the repository root, after first setup (`./scripts/bootstrap.sh`, then `source scripts/env.sh`):

```bash
make                       # build/pkp2nx-game.nso and build/PKP2NX.nro
make gui                   # desktop app, build/gui/pkp2nx-gui
make check-public          # keys, game files, local paths
make check-cave            # cave code matches patch files
python3 -m unittest discover -s tests -p 'test_*.py'
./tests/test_public_messages.sh
python3 scripts/check-readme-translations.py
```

Release packaging and the AppImage test: `docs/building.md` ("Release builds"). Done here means: the build and the
checks above pass, and a person has run the change on a real console through the settings app and the game
(`docs/testing.md` lists the player tests T1 to T9). Logs are fetched with the desktop app (Console).

## 7. Document map
| File | For |
|---|---|
| `README.md` (+ `README.<lang>.md`) | Players: what it is, links to the website |
| `CONTRIBUTING.md` | Bug reports and pull requests |
| `CHANGELOG.md` | Release notes |
| `PRIVACY.md` | Every network connection |
| `THIRD_PARTY.md`, `docs/licences.md` | Third-party code and licenses |
| `docs/building.md` | Prerequisites, build targets, release builds, troubleshooting |
| `docs/modding.md` | Code mods, hooks, settings, file overlays |
| `docs/settings.md` | What each setting does |
| `docs/testing.md` | Player tests and how to report |
| `docs/cloud-islands.md` | LAN Cloud Islands and Link Play |
| `docs/gui.md`, `docs/usage.md`, `docs/profile.md` | Desktop app, use on the console, game profiles |
| `src/common/README.md`, `src/game/README.md`, `src/runtime/README.md`, `src/settings/README.md` | Per-folder notes |

## 8. Open questions
- Is `python3 -m unittest discover -s tests` the intended way to run all host tests? 3 of the 26 Python files in
  `tests/` do not import `unittest`, and no test runner script was found.
- `CONTRIBUTING.md` says `main` takes changes only through an approved pull request; whether the owner pushes
  directly is not stated in the code.
- Where this project's handoff lives (none in the tracked tree).
