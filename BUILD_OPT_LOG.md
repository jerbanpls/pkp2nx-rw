# Building faster on a small PC

What was measured, changed and left out to make PKP2NX build faster from source on
a PC with two to four processor cores and 4 to 8 GB of memory. This is about
building PKP2NX itself. Preparing a game (its shaders) is another matter and is
not measured here.

## How it was measured

A container held to two threads of one processor core (`taskset`) and 4 GB of
memory without swap, on a desktop PC with an NVMe drive, no network. Two builds
ran side by side, each on a core of its own, before and after alike. "Memory" is
the peak of all programs' own memory together, without the file cache; "biggest"
the largest single program. Times are the wall clock's, one run each; differences
under about 5% mean nothing. A slow drive was not imitated.

## Before

| Build | Time | Memory | Biggest |
|---|---|---|---|
| runtime, clean (`make -C app`) | 43.4 s | 0.3 GB | 329 MB |
| runtime, `gate.c` touched | 0.6 s | | |
| runtime, `o2n/config.h` touched | 16.1 s | | |
| settings app, clean | 106.5 s | 1.2 GB | 502 MB |
| settings app, `home.cpp` touched | 2.2 s | | |
| settings app, `kit.hpp` touched | 17.5 s | | |
| desktop app, clean | 85.7 s | 1.2 GB | 472 MB |
| desktop app, `games_tab.cpp` touched | 3.7 s | | |
| desktop app, `desk.hpp` touched | 22.4 s | 1.4 GB | |
| shader compiler (uam), clean | 38.3 s | 0.6 GB | 231 MB |
| shader compiler, `ir.h` touched | 19.5 s | | |

With nothing changed each of them ends within 0.2 s.

The slowest files, with four compilers on the two threads: borealis' `view.cpp`
16.4 s, `i18n.cpp` 12.3 s, `application.cpp` 10.6 s and `nanovg.c` 11.1 s; ours
`engine.cpp` 12.2 s, `save_tab.cpp` 11.8 s, `games_tab.cpp` 11.1 s,
`desk.cpp` 8.9 s, `update_ui.cpp` 8.7 s, `pick.cpp` 8.5 s.

## What holds it up

1. The runtime compiled one file at a time, whatever the PC has.
2. Every C++ file of the two apps reads `borealis.hpp` and much of the C++
   library anew: more than half of the work of a small file.
3. Ninja starts two compilers more than there are threads, and knows nothing of
   memory. On two threads that is twice the memory for no time won.
4. Nothing is kept between a clean build and the next: no compiler cache.

Not in the way: linking (about 0.1 s), files copied beside the apps, large
sources (none needs more than 0.5 GB), link-time optimization (never used).

## What was changed

1. **As many compilers at once as fit** (`scripts/ninja.sh`, `app/Makefile`): one
   to a thread, and one to each 768 MB of free memory; the largest needs 0.5 GB.
   The usual advice of 1.5 to 2 GB each would have left a 4 GB PC with one
   compiler and twice the time. Your own `-j` or `O2N_JOBS` goes first. One
   program is linked at a time.
2. **Precompiled header** for the two apps' own files: borealis and a few of the
   C++ library's. For borealis' own files it was tried and left out: it won
   nothing in the settings app.
3. **ccache**, used where it is installed (uam's build finds it by itself).
4. **`make fast-dev`, `make fast-dev-gui`**: `-O1`, no debug symbols, in folders of
   their own. The normal builds keep their options.

## Before and after

| Build | Before | After | fast-dev | After, with ccache filled |
|---|---|---|---|---|
| runtime, clean | 43.4 s | 33.0 s | 20.7 s | 0.9 s |
| runtime, `o2n/config.h` touched | 16.1 s | 12.3 s | 6.4 s | |
| settings app, clean | 106.5 s | 106.2 s | 61.6 s | 9.9 s |
| settings app, `home.cpp` touched | 2.2 s | 1.3 s | | |
| settings app, `kit.hpp` touched | 17.5 s | 14.1 s | 6.5 s | |
| desktop app, clean | 85.7 s | 80.5 s | 54.5 s | 3.5 s |
| desktop app, `games_tab.cpp` touched | 3.7 s | 3.6 s | 2.5 s | |
| desktop app, `desk.hpp` touched | 22.4 s | 18.0 s | 12.0 s | |
| shader compiler, clean | 38.3 s | 36.1 s | | |

| Peak memory | Before | After | fast-dev |
|---|---|---|---|
| runtime | 304 MB | 341 MB | 212 MB |
| settings app | 1230 MB | 737 MB | 559 MB |
| desktop app | 1368 MB | 689 MB | 665 MB |
| shader compiler | 575 MB | 297 MB | |

The column with ccache was measured while borealis had the precompiled header
too. The first build with ccache takes up to a tenth longer than without.

The runtime, `build/pkp2nx-game.nso`, is the same file to the byte before and
after, with and without ccache. The settings app's `.nro` differs from build to
build even with nothing changed, so it cannot be compared so.

## What was left out

- **Another linker:** linking takes about 0.1 s, and devkitPro has only its own.
- **Unity builds:** they save time with more memory, the wrong way round here.
- **Splitting large sources:** the largest needs 0.5 GB and 5 s; `gate.c` 0.6 s.
- **Fewer includes in our headers:** what costs time is `borealis.hpp`, which nearly
  every file needs. The precompiled header has it.
- **Link-time optimization:** no build here used it, nothing to turn off.

## On a small PC

```bash
sudo apt-get install ccache   # once
source scripts/env.sh
make                          # the Switch programs
make gui                      # the desktop app
make fast-dev                 # only to see whether a change compiles
```
