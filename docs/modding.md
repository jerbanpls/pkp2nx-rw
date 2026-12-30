# Making mods

A short guide for people who want to change how the game plays on PKP2NX.
You need your own copy of the game, dumped from your own console, and a
build of PKP2NX from source ([building.md](building.md)).

## The rules

- **No game data in a mod.** Never put game files, text, pictures, sounds,
  models, saves or code taken from the game in what you share. A mod holds
  only your own code and your own words; anything it needs from the game is
  read from the player's own dump.
- **Share source.** Code mods are built into the runtime, which is
  GPL-3.0-or-later where it includes `mods/pokopia`; share your mod's source
  under a compatible license.
- **Pokopia 3.0.0 only.** The mod folder checks the game's main module and
  installs nothing on any other build.

## What a player has to redo

| Kind of mod | What changes on the SD card | Title rebuild | Shader pack |
|---|---|---|---|
| Setting (`settings.ini`, `mods.ini`) | one text line | no | no |
| Code mod | the runtime (`atmosphere/contents/<title id>/exefs/main`) | no | no |
| File overlay (`movies.pack` style) | one pack file in the game's folder | no | no |

Aim for these three. Nothing in this guide needs the player to rebuild the
title or the shader pack.

## Code mods

Code mods are C or C++ that runs at points (hooks) inside the game's code,
with the game's registers in a context it can read and change.

### Where they live

```
mods/pokopia/
  pkp_mods.cpp        the entry point: checks the game build, lists the features
  pkp_settings.cpp    the rows of mods.ini (and of the in-game Settings tab)
  core/               shared helpers: memory reads (pkp_guest.h), offsets (pkp_layout.h)
  mods/, ui/, input/  one feature per file
```

`make app` builds this folder into the runtime. `make app MODS=<folder>`
builds another folder instead (its path relative to `app/`).

### A feature

```cpp
// mods/pokopia/mods/pkp_hello.cpp
#include "core/pkp_feature.h"
#include "nxrt/log.h"

namespace nxrt::games::pkp {
namespace {

constexpr uint64_t kSomeFunction = 0x123456; // a main offset in 3.0.0 (example)

int on_entry(::Ctx* c, uint64_t, void*) {
    NXLOG_I("hello", "called with x0=0x%lx", static_cast<unsigned long>(c->x[0]));
    return 0; // 0: let the game's function run as usual
}

void install(const FeatureInstall& in) { in.hooks.add_entry(in.base + kSomeFunction, &on_entry); }

}  // namespace
const Feature kHelloFeature = {.name = "hello", .install = &install};
}  // namespace nxrt::games::pkp
```

Then, in `pkp_mods.cpp`, declare it with `PKP_FEATURE(kHelloFeature)` and
add `&kHelloFeature` to `kFeatures`.

In **Vanilla Mode** (`vanilla = on` in `mods.ini`) no feature is installed, except one with
`.in_vanilla = true`. That is only for repairs: a bug of the game, or of the game on this console.

### Hooks

| Call | Runs | Return 0 | Return nonzero |
|---|---|---|---|
| `add_entry(addr, fn)` | at a function's first instruction | the function runs | the function returns at once with the context's `x0` / `v0` |
| `add_mid(addr, fn)` | at any instruction | the game goes on | the game returns with the context's `sp` and `x30` |
| `add_inline(addr, fn)` | at any instruction | the game always goes on | |

- Hooks can only be added in `install`, at the game's start. A feature that
  is switched off keeps its hooks; its handlers check the setting and
  return 0.
- The handler gets every register: `c->x[0..30]`, `c->x[31]` (sp), `c->v[]`.
  Changes are written back.
- `game_frame` and `frame` in `Feature` run once a frame on the game thread.

### What handlers must not do

Handlers run on the game's threads.

- No file access, `malloc`, `printf` or libnx calls. `memcpy`, `memset` and
  the log (`NXLOG_I`, `NXLOG_W`, `NXLOG_E`) are fine.
- Read game memory only through `core/pkp_guest.h` (`guest::ok` before
  `guest::rd`), so a bad pointer is skipped instead of crashing.
- File writes (saving settings) belong in `o2n_mods_background`, which a
  low-priority thread calls about once a second.

### A setting for your mod

Add a row to `kRows` in `pkp_settings.cpp` and a matching `Key` in
`core/pkp_settings.h`: name, on/off or number, default, range, opt-in, and
a one-line note. It is saved in `mods.ini` in the game's folder and shown
in the in-game Settings tab. Read it with `settings::get_bool(Key::...)`.

### Finding offsets

Offsets are into the game's main module of 3.0.0. Find them in your own
dump with your own tools; share only the numbers and what they mean
(`core/pkp_layout.h` holds the known ones). Before you rely on one, look at
the existing features that use nearby code.

### Build and try

1. `make app`.
2. Copy `build/pkp2nx-game.nso` to
   `sdmc:/atmosphere/contents/<title id>/exefs/main`, where the title ID is
   `title_id` in `games/pokopia/profile.ini` without the `0x` (by FTP, USB, or
   with the SD card in your PC). Keep the file that was there.
3. Turn on Log detail in the game's Troubleshooting settings, play, and
   fetch the log with the desktop app (Console). Your `NXLOG` lines are in it.

To go back, copy the kept file (or the release's `pkp2nx-game.nso`) back
to the same place.

## File overlays

The runtime can serve parts of a game file from a pack in the game's
folder instead of the dump: `movies.pack` (made by `tools/host/o2n_movies.py`)
does this for movies. A range keeps the file's size, and is used only when
the file's original bytes match the hash in the pack, so a pack made for
another game version is ignored. The format is in `include/o2n/romfs.h`
(`O2nRovlEntry`).

Whole files can be replaced by a language pack in the game's `langpack`
folder, at any size: [language-packs.md](language-packs.md).

## Checks before you share

- `make check-public` on your tree: no keys, game files or local paths.
- Your mod's source, its license, and what it changes, in plain words.
- Tested on which console, firmware and game version.
