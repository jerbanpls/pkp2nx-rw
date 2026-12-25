# Building faster on a small PC

What was measured, changed and left out to make PKP2NX build faster from source on
a PC with two to four processor cores and 4 to 8 GB of memory. This is about
building PKP2NX itself. Preparing a game (its shaders) is another matter and is
not measured here.

## How it was measured

A container held to two cores (`taskset`) and 4 GB of memory without swap, on a
desktop PC (Ryzen class cores, NVMe drive), no network. "Memory" is the peak of
all programs' own memory together, without the file cache; "biggest" the largest
single program. Times are the wall clock's. A real old laptop is slower, in about
the same proportions.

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

The slowest files, with four compilers on the two cores: borealis' `view.cpp`
16.4 s, `i18n.cpp` 12.3 s, `application.cpp` 10.6 s and `nanovg.c` 11.1 s; ours
`engine.cpp` 12.2 s, `save_tab.cpp` 11.8 s, `games_tab.cpp` 11.1 s,
`desk.cpp` 8.9 s, `update_ui.cpp` 8.7 s, `pick.cpp` 8.5 s.

## What holds it up

1. The runtime compiled one file at a time, whatever the PC has.
2. Every C++ file of the two apps reads `borealis.hpp` and much of the C++
   library anew: more than half of the work of a small file.
3. Ninja starts two compilers more than there are cores, and knows nothing of
   memory. On two cores that is twice the memory for no time won.
4. Nothing is kept between a clean build and the next: no compiler cache.

Not in the way: linking (about 0.1 s), files copied beside the apps, large
sources (none needs more than 0.5 GB), link-time optimization (never used).
