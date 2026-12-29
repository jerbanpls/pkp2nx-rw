# Settings app

The app on the console's HOME menu side of PKP2NX, built as
`build/PKP2NX.nro`. For each game folder in `sdmc:/switch/pkp2nx/games/` it
edits `settings.ini`; beyond that it installs the title that the PC app copied,
backs up and restores the game's save, shows how the last run went, closes a game
that was left running, and clears the HOME menu's icon cache. Starting games is
not its job, and the runtime is not linked into it. For users:
[`docs/usage.md`](../../docs/usage.md#settings-app).

## Building

It is a C++17 program on xfangfang's fork of
[borealis](https://github.com/xfangfang/borealis) (Apache 2.0).
`scripts/bootstrap.sh` puts a pinned commit of it in `external/borealis`.
`scripts/build-settings.sh switch` makes the console build (deko3d),
`scripts/build-settings.sh desktop` one for the PC (SDL2, with
AddressSanitizer on Linux and macOS), to look at the pages without a console.

## Files

- `main.cpp`: starts borealis with the system font and our style.
- `exit_switch.c`: the last step of this app and of Rescue, before the loader goes on.
- `kit.*`: the look and the building blocks (palette, cards, setting rows with
  their note, buttons, dialogs) and `Page`, which keeps scrolling with Up and
  Down below the last button.
- `drawings.*`, `tiles.*`: the console and the marks that both apps draw, and the
  tiles of this app's pages. `home.cpp`: the first page and the picture choice.
- `games.*`: which games there are, their paths, and what is running.
- `game_tab.cpp`: the settings of one game in sections, with the Reset card
  (`o2n_config_reset`).
- `langpack.*`: the Details line about a language pack; the runtime's own
  `src/runtime/romfs_list.c` decides.
- `saves_page.cpp`: the Saves page. `saves.*`, `saves_restore.cpp`: what it does, without
  borealis; how a restore stays safe is at the top of `saves_restore.cpp`. `save_tab.cpp`: the
  save editor on one backup.
  Its pages: `editor_pages.cpp` (the start, the player, the changes), `editor_bag.cpp`,
  `editor_villagers.cpp`, `editor_moves.cpp`, `editor_upgrades.cpp`, `editor_catalog.cpp`;
  `editor_rows.*` is what they share.
- `remove_page.cpp`: the Remove card, with Remove files and Uninstall game. What
  may go is decided by `o2n/remove.h`.
- `console_tab.cpp`: the System and About tabs and the tab frame.
- `update*.cpp`, `rescue*.cpp`: updates on the console, and the Rescue app.
  `installed_game.cpp`: which title and game version is on the card.
  `version_check.cpp` notices when the app and the runtime are two versions.
- `install.*`: installs the title in `install/` that has the PC app's receipt, and
  nothing else. The order of the steps, and what a cut in each leaves, is at the
  top of `install.cpp`. `install_page.cpp`: its tile, card and screen.
- `titles.h`: the console's side of that, one call a step. `titles_switch.c` asks
  ncm and ns; `titles_desktop.c` is a made-up console in a folder that can fail at
  any step (`O2N_UI_TITLES`, `O2N_UI_FAULT`), for `tests/test_install_title.py` and
  screenshots.
- `platform.h`: everything else the app asks of the console.
  `platform_switch.c` answers with pm:dmnt, pm:shell and ns;
  `platform_desktop.c` answers from environment variables, for screenshots.
  `platform_*_saves.c`: the game's save; the one for the PC has a journal, too, and
  `tests/test_saves_app.py` lets it fail at every step.
- `script.cpp`: PC only, plays button presses and takes screenshots.
- `res/`: the app's romfs files. `icon.jpg` is the icon of the NRO.

## Adding or wording a setting

The screens draw, they do not decide. Which rows and choices a game has, the
notes under them and when a row counts as inactive live in
`src/common/settings_model.c`, plain C with tests. A new setting touches
`include/o2n/config.h`, `game_tab.cpp` and `config/settings.ini.example`
together.

Write as little as will do: a title of a few words, and one sentence of note
about what the choice changes. Do not repeat what the value shows.
