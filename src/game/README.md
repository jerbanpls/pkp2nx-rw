# Game title

`main.c` is the main of every game's installed title (the ExeFS `main`, built as
`build/pkp2nx-game.nso`). It finds its game files and boots the game directly, as
the game's own title would.

- The title's program ID comes from `svcGetInfo(ProgramId)`. The folder under
  `sdmc:/switch/ounce2nx/games/` whose `game.ini` names that ID is the game.
- Settings come from that folder's `settings.ini` (`include/o2n/config.h`).
- The boot is `o2n_boot` in `src/runtime/boot.c`. The screen is used only when
  the game cannot start: the reason and the log path, then a normal exit.
- No title IDs or game-specific values here. They come from the private game
  profile through `scripts/pack-game.py` and `scripts/sdftp.py push-game`.
