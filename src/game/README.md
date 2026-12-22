# Game title

Each game gets its own title on the HOME menu, and all of them run the same
program: `main.c` here, built as `build/pkp2nx-game.nso` and installed as the
ExeFS `main`.

How it knows which game it is: it asks for its own program ID
(`svcGetInfo(ProgramId)`) and takes the folder under
`sdmc:/switch/pkp2nx/games/` whose `game.ini` names that ID. It reads the
player's `settings.ini` from the same folder (`include/o2n/config.h`) and hands
both to `o2n_boot` (`src/runtime/boot.c`).

There is no menu. A text screen appears only when the game cannot start; it
gives the reason and where the log is, and closing it ends the title normally.

Nothing game-specific belongs in this folder. Title IDs and the like come from
the private game profile by way of `scripts/pack-game.py` and
`scripts/sdftp.py push-game`.
