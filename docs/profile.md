# Game profiles

A game profile holds everything specific to one game: its name, title ID,
the update it is made for, and its patches and settings rows. Each is a
folder in `games/`:

```
games/<folder>/
├─ profile.ini        name, title ID, version, memory, settings defaults
├─ patches/*.ini      patches and option sets, read in name order
├─ asm/*.s            cave code, turned into patches/*.ini (optional)
├─ custom_shaders/    replacement shaders (optional)
├─ local.ini          your paths (git-ignored)
└─ copied.json        what the desktop app copied (git-ignored)
```

The files read as one: `profile.ini`, then `patches/*.ini` in name order,
then `local.ini`. A key in the wrong file stops the tools with the file and
line.

## A new profile

The desktop app makes no profiles: a game needs patches made for it. By
hand:

```bash
python3 -I scripts/pack-game.py new <dump>/updates/<version>/exefs "<Name>" <folder>
```

This writes `profile.ini` with a new title ID and `local.ini` with the dump
path. A new profile has no patches: whether the game runs is up to the
runtime.

## local.ini

Your own paths, never committed. Copy `games/local.ini.template` to
`games/<folder>/local.ini` and fill in what you need:

| Key | Meaning |
|---|---|
| `exefs` | the dump's `exefs` folder; the `romfs` folder beside it is used too |
| `icon` | the home-screen icon: a 256x256 baseline JPEG, at most 128 KiB |
| `shader_pack` | the game's shader pack |
| `movie_pack` | the game's movie pack |
| `handheld_clocks` | `retail` (default), `memory_1600` or `system` |
| `movie_size`, `movie_fps` | from older desktop apps, no longer read |

The dump must be the update the profile is made for. Its modules are
compared with the profile's `module_id` lines, and another update is
refused.

## Title keys

These go into the title (NSP). After a change, build and install it again.

| Key | Meaning |
|---|---|
| `name` | the home-screen name |
| `folder` | the game's folder on the SD card (letters, digits, `._-`) |
| `title_id` | the title's ID, `0100xxxxxxxxx000`. Keep it: save data follows it |
| `version` | the update the patches are made for (`0` for the base game) |
| `module_id` | `<module> <build ID>`: the code the patches are made for |
| `author`, `display_version` | shown in the title's details |
| `game_version` | the game's own name of that update (`1.1.1`), shown in the desktop app |
| `experimental = 1` | a profile still being made: the desktop app lists it only when asked |
| `overclocking = required` | the game needs the console overclocked to play well; the desktop app lists it apart (default `not_required`) |
| `save_size`, `save_journal_size` | save data sizes in bytes |
| `save_size_max`, `save_journal_size_max` | the most the game may grow its save and journal to (`ExtendSaveData`); unset, the save never grows. The four save keys are used only when the dump has no `control.nacp` beside it: a dump unpacked from a NUP keeps the game's own control data there, and its sizes win. For a dump unpacked earlier: `python3 tools/host/o2n_nup.py control <file.nup> <dump folder>` |
| `all_languages` | `on` (default) or `off`. Experimental: the title lists all 16 console languages, so a console set to Korean or Chinese hands the game its own language instead of falling back to English. `off` keeps nacptool's 11. Changes the NSP: rebuild and reinstall the title. |

## Game keys

Everything else goes to the console in `game.ini` (`sdftp.py push-ini`, no
new title needed). A key `sdftp.py` does not know stops the write, so none
is left out:

- memory: `memory = lazy | real`, `lazy_heap_mib`, `lazy_chunk_kib`;
- settings defaults: `render`, `dynamic_floor`, `texture_size` and the
  like, as in `config/settings.ini.example`;
- patches, options, scene sizes, shader swaps and GPU switches.

The profiles in `games/` show them in use, each with a comment. Some of
the GPU and timing keys:

| Key | What it does |
|---|---|
| `gpu_render_condition = on \| off` | the game's occlusion tests reach the GPU, so hidden objects are not drawn (default `on`) |
| `present_pacing = on \| off` | the game starts its next frame later when it would only wait for the screen, so input shows up sooner (default `off`) |
| `gpu_swapchain_images = game \| 2 \| 3 \| 4` | how many screen images the game gets (default `game`, its own count). Fewer means less input lag, and a late frame shows the last picture once more |
| `nvn_command_min = 512 \| 1024 \| 2048 \| 4096 \| 8192` | the smallest piece of command memory the game asks for at a time (default `512`) |
| `frame_steps = <module>+0x<offset> 0x<word> x<n> [max<k>]` | at a frame limit below the game's own rate, the game runs several steps of play in each frame instead of drawing frames nobody sees. It needs a hook in the game's code and changes the order of the game's logic, so it can stop a game mode; the Pokopia profile does not use it |

## Patches

A patch replaces one 32-bit word in the game's code or read-only data. The
old word is checked first; a mismatch stops the boot with the reason.

```
patch = <module>+0x<offset> 0x<old word> 0x<new word> [note]
```

`<module>` is `main`, `rtld`, `sdk`, `subsdk0` to `subsdk9`, or `nro<n>` for
a module the game loads later. Code that does not fit in place goes into the
code cave, module `cave`:

```
patch = main+0x<offset> 0x<old word> b:cave+0x<offset> [note]
patch = cave+0x<offset> 0x0 0x<new word> [note]
```

Longer cave code is written as `asm/<name>.s` and turned into
`patches/<name>.ini` with `scripts/o2n_cave.py`. `make check-cave` checks
that the two match.

```bash
python3 -I scripts/o2n_cave.py games/<folder>/asm/<name>.s
```

## Options

An option is a row in the settings app that turns patches on or off:

```
option = <name> <on|off> <Label>
patch = @<name> main+0x<offset> 0x<old word> 0x<new word> [note]
```

A name `<group>:<value>` makes the option one choice of a row, and a label
`<Row>: <Choice>` names both. At most one choice of a group is on:

```
option = shadow:full off Shadow map: 2048 (the game's)
option = shadow:half off Shadow map: 1024
option = shadow:off on Shadow map: Off
```

A choice can also turn on the runtime's FXAA. A game that anti-aliases
with DLSS gets none on the Switch 1, because the runtime's DLSS stand-in
reads no motion vectors. With this line the stand-in runs FXAA on the scene
before it upscales it, while that choice is on:

```
option = aa:fxaa on Anti-aliasing: Forced FXAA
option = aa:off off Anti-aliasing: Off
scene_fxaa = @aa:fxaa on
```

If the game also has an anti-aliasing pass of its own, patch it off in the
same choice, so the two don't both run.

## Thread priorities after a graphics wait

A game thread that waits for the runtime's graphics service thread runs one
priority step higher while it waits, and gets its priority back after. By
default that is the priority it ran at when the wait began. While a thread
holds a mutex a higher thread waits for, the kernel lends it that higher
priority, and a wait that began then keeps the lent one for good. Over a
long session low workers can climb to the priority of the game's frame jobs
and take their cores. If a game's log shows threads at priorities the game
never gave them, this line puts back the one the game gave each thread:

```
caller_priority = own
```

The runtime then also raises a low thread one step above the game's main
thread while it holds the service's mailbox, so it does not hold it back
for others at a low priority.

## Several updates

A profile can cover more than one update of a game. Each update gets a
folder `versions/<version>/` with its own `version.ini` (its `module_id`
lines) and `patches/`; `profile.ini` then has no `version` and no
`module_id`. The update in use is the one of the chosen dump: the one whose
`module_id` its code matches, whatever number the dump carries (an update
merged into its base game is in `base/`). `earlier_version` in `version.ini`
is the number an older release called the update by: folders made under it,
on the card and on the PC, stay in use.

## What a profile may hold

Names, title IDs, offsets, patch words, shader keys, option labels and short
comments. Never the game's code or data, its icon or other art, or logs.
`make check-public` refuses images under `games/`, a committed `local.ini`
and local paths.
