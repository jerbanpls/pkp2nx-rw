# Common

Code without hardware dependencies: the runtime, the game title and the
settings app all build from it, and so do the tests on the PC.

| Area | File | What it does |
|---|---|---|
| Files of a game | `config.c` | reads and writes `settings.ini`, reads `game.ini` (`include/o2n/config.h`) |
| | `wholefile.c` | replaces a small file whole or not at all, and finishes that after a cut |
| | `dump.c` | finds the ExeFS and RomFS of a dump under `sdmc:/switch/pkp2nx/games` |
| | `romfs.c` | the RomFS image the game sees, made from the dump's `romfs` folder |
| | `remove.c` | the Remove card's rules: what goes, what is protected, the delete walk |
| Code of the game | `nso.c` | checks NSO0 headers and hashes, unpacks segments |
| | `npdm.c` | reads META, ACI0 and ACID: threads, allowed system calls, both console layouts |
| | `patch.c` | the profile's word patches: parse, compare with the code, apply |
| | `peek.c` | the expressions of `stall_dump` and probes |
| Graphics | `nvn_cmd.c` | command buffer records: written by game threads, walked at submit |
| | `nvn_fmt.c` | what each NVN format is in deko3d |
| | `codemark.c` | which shader code has its key and is still the same, so that its memory can go back |
| | `donespans.c` | which parts of a texture's data are converted, so that none is twice |
| | `nvn_vmap.c` | rules of NVN virtual pools: checking requests, mapped runs, storage classes |
| | `slab.c` | a small allocator over one fixed block, for deko3d |
| | `textdraw.c` | letters into a pixel buffer, for the status strip |
| | `fpsblock.c` | the block that NX-FPS overlays read, updated at each present |
| Video | `movie_core.c` | the movie decoder's queues, slots and delayed events, without locks or clocks |
| | `yuv.c` | frame size of VP8 and VP9 key frames; I420, NV12 and RGBA conversion (NEON on the console) |
| Basics | `commit.c` | which chunks of the lazy heap have memory, their holes and zero scans |
| | `codec.c` | LZ4 blocks and SHA-256 (in hardware on the console) |
| | `smallpack.c` | shaders of a small pack, unpacked with zstd |
| | `log.c` | a log ring without locks: all threads write, one empties it |
| | `util.c` | strings and formatting without a C library, and the yield of spinlocks |

Some of these run on the game's own threads: `log.c`, `util.c`, `romfs.c`,
`commit.c` and `nvn_cmd.c` (the list is `GAME_THREAD_OBJS` in `app/Makefile`).
Keep newlib calls and floating point out of them.
