# src/runtime

The part of PKP2NX that is in the game's process: it loads the game, starts it, and stands in for
what the Switch 1 does not have. `src/common/` has the parts that are also built for the PC.

## Where to look

**Start and end**

- `boot.c` runs the whole of it: the order of the start, how a failed start is undone, the watch
  while the game runs, and the final report. The steps are in the other `boot_*.c` files.
- `loader.c` has the kernel calls for it (the process's own handle, the heap's size, code memory),
  `layout.c` says where each module goes, `ro.c` loads further modules for the game.
- `selftest.c` tries rewriting, mapping and the gate on a bit of code of its own first.
- `logfile.c` and `diagfile.c` write the log and diagnostic files.

**The game's code**

- `rewrite.c` changes instructions that a Cortex-A57 does not have, in place or by a stub.
- `hook.c` and `hook_asm.s` lead functions of the game to the runtime; `modhook.c` and
  `modhook_asm.s` do it for mods. `s2only.c` answers for SDK features only a Switch 2 has.
- `gamelog.c` logs what the game prints, and the probes.

**Kernel and services**

- `gate.c` and `gate_asm.s`: every supervisor call of the game comes here. `gate_threads.h` is the
  list of the game's threads that the gate keeps, `gate_share3.h` lets its workers use core 3.
- `ipc*.c` and `iface.c`: its requests to services, and which commands a Switch 1 knows.
- `crash.c` reports a crash on any thread; `stall*.c` a game that stopped presenting.

**Memory**

- `commit_*.c` and `commit_asm.s`: lazy memory, mapped when it is first touched. `pinfault.c` is for
  threads that may not wait then, `heapalias.c` for a heap at two addresses.
- `reclaim.c` takes back what is all zero, `zram.c` compresses what is not, and `zerofill.c` keeps
  the game's own zero fills from touching memory for nothing.

**Files**

- `romfs_boot.c` puts the game's RomFS together from the SD card, out of the files that
  `romfs_list.c` finds there; `romfs_io.c` serves reads of it on
  the game's threads. `romfs_start.c` has the reads of the start ready early: it keeps the list of
  them, the memory and the thread, and `romfs_ring.c` is what that thread and the game's run.

**Pictures and movies**

- `gfx_hooks.c` has the hooks for display and GPU services, `gfx_service.c` the thread that owns
  them, `gfx.c` the mailbox between the two, and `word_lock.h` the lock both sides of it sleep on.
  `caller_prio.h` raises a game thread while it waits for that one, and lowers it again.
- `nvn.c` is NVN as the game calls it, `nvn_dk.c` the same on deko3d, on the service thread.
  `nvn_vpool.c` has virtual memory pools, `nvn_upscale.c` the upscalers with their `shaders/`,
  `nvn_lsfg.cpp` frame generation, and `nvn_selftest.c` the test of it all before the game starts.
- `movie.c` and `movie_vpx.c` play movies of the SDK's player, `vdec*.c` those of nn::codec.
- `saltynx.c` tells SaltyNX overlays the frame rate and the resolutions.

## What to keep to

- Game threads: a file that runs on them (`GAME_THREAD_OBJS` in `app/Makefile`, and the notes there
  on NVN and movies) stays away from newlib, from libnx's thread state and from locks that block.
- Nothing here knows a particular game: no title ID, fixed address or value for one.
- What is not implemented says so in the log, one time, and gives the game an error of the right kind.
