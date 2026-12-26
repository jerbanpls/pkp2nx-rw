# The profile of a game

What PKP2NX knows about a game is written in the game's profile: which update
of the game it fits, how the title looks on the home screen, how the runtime
treats the game, and what to change in the game's code. Pokopia's is
`games/pokopia/`. A profile is a folder with these files; only the first one is
always there:

| File | Holds | In git |
|---|---|---|
| `profile.ini` | what the game is: names, IDs, save sizes, memory, defaults | yes |
| `patches/*.ini` | changes to the code, and the options that switch them | yes |
| `asm/*.s` | longer new code, as source for some of the patch files | yes |
| `custom_shaders/` | shaders to use in place of the game's: whole ones (`.glsl`), or edits of the game's own, made on your computer (`.edit`, see `tools/shaders/o2n_shb_edit.py`) | yes |
| `versions/<version>/` | what differs from update to update ([below](#several-updates)) | yes |
| `local.ini` | where things are on your computer | no |
| `copied.json` | what the desktop app has put on the SD card | no |

To the tools all the `.ini` files are one long text, in this order:
`profile.ini`, the patch files by name, `local.ini`. Each key has its file,
though. If one is somewhere else, the tools say in which file and line, and
stop.

## Starting one

```bash
python3 -I scripts/pack-game.py new <dump>/updates/<version>/exefs "<Name>" <folder>
```

You get `games/<folder>/` with a `profile.ini`, in which the title has an ID of
its own, and a `local.ini` that knows your dump. There are no patches in it, so
the game may or may not run. The desktop app cannot do this: it only lists
games that somebody has made patches for.

## Your paths: local.ini

`games/local.ini.template` explains every key. Copied to
`games/<folder>/local.ini`, with the lines you need filled in, it tells the
tools:

| Key | Value |
|---|---|
| `exefs` | the folder `exefs` of your dump. `romfs` is expected next to it |
| `shader_pack`, `movie_pack` | the packs you built for the game |
| `icon` | a picture for the home screen: JPEG (baseline, not progressive), 256x256, 128 KiB or less |
| `handheld_clocks` | `retail`, `memory_1600` or `system`. Without the key: `retail` |

`movie_size` and `movie_fps`, which older desktop apps wrote, have no effect
anymore.

A patch fits one build of the code only. So the tools look at the build IDs in
your dump, and refuse it if they are not those of the profile's `module_id`.

## Keys of the title

What these say is built into the NSP. If you change one, build the title and
install it again.

| Key | Value |
|---|---|
| `title_id` | 16 digits, `0100` first and `000` last. The console keeps save data by this ID, so never change it |
| `name`, `author`, `display_version` | what the console shows |
| `folder` | the game's folder on the card. Letters, digits, `.`, `_` and `-` |
| `version` | the number of the update that the patches fit; `0` is the game without one |
| `module_id` | `<module> <build ID>`, a line for each module with patches |
| `game_version` | what the game calls that update (`1.1.1`). The desktop app shows it |
| `experimental = 1` | not finished: the desktop app hides it if you ask for that |
| `overclocking = required` | plays well only on an overclocked console. The desktop app lists such games apart. Otherwise `not_required` |
| `save_size`, `save_journal_size` | how large the save and its journal are, in bytes |
| `save_size_max`, `save_journal_size_max` | how large the game may make them later (`ExtendSaveData`). Without these it cannot |
| `all_languages` | `on` (the default) or `off`. Experimental: with `on` the title names all 16 languages of the console. A console set to Korean or Chinese then passes that on; otherwise the game gets English. `off` leaves the 11 that nacptool writes |

The four save keys are only for dumps without a `control.nacp`. A dump that was
unpacked from a NUP has the game's own, next to its `exefs`, and that one
decides. Unpacked with an older version? This adds it:
`python3 tools/host/o2n_nup.py control <file.nup> <dump folder>`

## Keys of the game

All others are for the runtime. `sdftp.py push-ini` writes them to the card as
`game.ini`, and they take effect at the next start, with the title as it is.
A misspelled key does not get lost on the way: `sdftp.py` names it and writes
nothing.

They set how much memory the game gets and when (`memory = lazy` or `real`,
`lazy_heap_mib`, `lazy_chunk_kib`), what the settings app starts with
(`render`, `dynamic_floor`, `texture_size` and more, see
`config/settings.ini.example`), and the patches, options, scene sizes, shader
swaps and graphics switches. To see them at work, look in `games/pokopia/`;
there is a comment at each. These need more words than fit there:

| Key | Values | Effect |
|---|---|---|
| `gpu_render_condition` | `on` (default), `off` | the GPU gets the game's tests for what is hidden behind something else, and skips drawing it |
| `gpu_swapchain_images` | `game` (default), `2`, `3`, `4` | how many pictures circulate between the game and the screen. With fewer, a button press shows sooner, but a late picture means that the last one is shown twice |
| `present_pacing` | `off` (default), `on` | where a frame would only wait for the screen at its end, it waits at its start instead: a button press shows sooner |
| `nvn_command_min` | `512` (default), `1024`, `2048`, `4096`, `8192` | the least memory for GPU commands that the game asks for in one go |
| `frame_steps` | `<module>+0x<offset> 0x<word> x<n> [max<k>]` | for a frame limit below the game's own rate: `n` steps of play for each picture, instead of pictures that nobody sees. It hooks into the game's code and mixes up the order of its logic, which can break a part of the game. Pokopia's profile leaves it out |

## Changing code

```
patch = <module>+0x<offset> 0x<old word> 0x<new word> <remark, if you like>
```

replaces 4 bytes in a module's code or constants. `<module>` is one of `main`,
`rtld`, `sdk`, `subsdk0` ... `subsdk9`, or `nro<n>` for one that is loaded
while the game runs. If `<old word>` is not what is there, the game does not
start, and the log says where.

There is an empty module, `cave`, for code that needs more room. Jump to it
and write it there:

```
patch = main+0x<offset> 0x<old word> b:cave+0x0 <remark>
code = cave+0x0 0x<word> 0x<word> b:main+0x<offset to go on at>
```

More than a few lines are better written as assembly, in `asm/<name>.s`:

```bash
python3 -I scripts/o2n_cave.py games/<folder>/asm/<name>.s
```

makes `patches/<name>.ini` from it. Commit both; `make check-cave` tells you when
they are not the same anymore.

## Letting the player choose

An option gives the game a row of its own in the settings app. Patches with
`@` and its name are applied while it is on:

```
option = thin_fog off Thinner fog
patch = @thin_fog main+0x<offset> 0x<old word> 0x<new word>
```

`on` or `off` is what it is before the player chooses. For more than two
choices give several options the same first part, up to a `:`, in name and
label. They become one row, and at most one of them may be on:

```
option = fog:game on Fog: Game's choice
option = fog:thin off Fog: Thin
option = fog:none off Fog: None
```

Anti-aliasing is a special case. Many games leave it to DLSS. What the runtime
does in DLSS's place knows nothing about movement and cannot smooth edges, but
it can run FXAA over the picture before enlarging it. `scene_fxaa` says with
which choice:

```
option = aa:none off Anti-aliasing: None
option = aa:fxaa on Anti-aliasing: FXAA
scene_fxaa = @aa:fxaa on
```

If the game also has its own anti-aliasing, let the same choice patch that
away, or both will run.

## When threads climb

```
caller_priority = own
```

is for a game whose log shows threads at priorities that it never gave them,
usually after hours, and with frames getting late.

Here is why. A game thread that waits for the runtime's graphics thread is
raised by one step meanwhile, and then put back to where it was before. "Where
it was" can be wrong: a thread that holds a lock which a more important thread
wants is lent that thread's priority by the console. If the wait begins just
then, the loan becomes permanent, and one day the least important workers
compete with the threads that make the frames.

With the line, a thread goes back to what the game last gave it. In addition, a
less important thread is put just above the game's main thread for as long as
it occupies the graphics thread's mailbox, so that nobody has to wait for it.

## Several updates

One profile can fit more than one update of its game. What they share stays in
the profile; `version` and `module_id` leave `profile.ini`, and each update
gets `versions/<version>/` with

- `version.ini`, for its `module_id` lines and other keys of its own, and
- `patches/`.

Which one is used depends on the code in the dump and nothing else. The number
of the dump's folder does not matter; an update that was merged into the game
is in `base/`, for example. If an older release knew the update by another
number, `earlier_version` has that number, and folders with it, here and on the
card, go on being used.

## Not in a profile

It is public, so it must contain nothing of the game itself: no code, no data,
no icon or other picture, no log. Names, IDs, offsets, single patch words,
shader keys and short remarks are fine. `make check-public` finds pictures in
`games/`, a `local.ini` that was added to git, and paths from your computer.
