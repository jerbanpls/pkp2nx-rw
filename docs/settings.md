# PKP2NX settings: what each one does and does not do

Open the **PKP2NX** settings app on the Switch, pick the game's tab and change
a row. Changes are saved at once and apply the **next time the game starts**:
close the game from the HOME menu first. Each row also shows a short note
under it. Everything here is per game, in `settings.ini` in the game's folder
([usage guide](usage.md) lists the file keys).

The game's tab is ordered the way you will use it: **Graphics**, **Memory and
CPU**, **Game options**, **Events**, **Extras**, **Experimental**,
**Troubleshooting**, then **Reset**, **Details** and **Remove**.

Screenshots below are of the app's desktop build, not photos of a console.

![The top of a game's page (title ID blurred)](img/settings-top.png)

![Graphics rows](img/settings-graphics.png)

## Graphics

| Setting | Does | Does not |
|---|---|---|
| Render resolution | Sets the size the game draws at (1280x720 at most). Smaller is lighter for the GPU. | Make the picture sharper than 720p. |
| Upscaling | Chooses how a picture smaller than 1280x720 is brought up to 720p. | Do anything at 1280x720: it only matters below 720p. |
| FPS limit | Sets the highest frame rate (default 30). | Make a slow scene faster: it is a ceiling, not a boost. |
| Dynamic resolution | Lets PKP2NX lower the resolution when the game cannot hold the limit. | Go below **Lowest resolution**. Pokopia also has its own resolution control, so the effect may be small. |
| Lowest resolution | Sets how far dynamic resolution may drop. | Do anything while dynamic resolution is off. |
| Texture size | Sets the largest texture size. Smaller leaves more free memory. | Change models or lighting. Low sizes look blurrier. |

Rows that do nothing under your current choices show their note in orange.

## Memory and CPU

| Setting | Does | Does not |
|---|---|---|
| RAM compression | When memory runs short, packs away memory the game is not using, with short pauses. | Add memory, or change anything while memory is not short. |
| 4th CPU core | Lets part of the game use the console's 4th core, which a Switch 1 game normally cannot. *Runtime*: the graphics helper only. *Runtime + game*: also game threads that ask for it. | Change clock speeds. |

## Game options, Events, Extras

- **Game options:** the game's own swaps, listed by the game's profile. Each
  row's note says what it changes.
- **Events:** **Online events** tells the game a network and a checked clock
  exist so dated events unlock. It does not send anything over the network
  unless you set up a self-hosted Cloud server ([guide](cloud-islands.md)).
- **Status overlay** shows FPS, memory and log lines on the screen. It does
  not change how the game runs, apart from the small cost of drawing it.
- **Video recording** lets you hold Capture to record. It sets 96 MiB of
  memory aside, so it can leave less for the game.

## Experimental (off by default)

Both are ported from another Ounce2NX fork (P4rfa1t/Ounce2NX, MIT). They are
**unproven**: one play session with both on ran on a Switch Lite without a
crash or a visible problem, and no speed gain has been measured. Leave them
off unless you want to help test. If loading or the picture breaks, turn them
off.

| Setting | Does | Does not |
|---|---|---|
| Read ahead | Serves small game file reads from a 256 KiB buffer while loading. | Make loading measurably faster in our tests so far. |
| Prepare small GPU pools early | Sets up small graphics memory pools before the game asks for them. Uses a little more memory. | Change the picture, or show a measurable gain yet. |

![Memory and CPU rows](img/settings-memory-cpu.png)

![Experimental section](img/settings-experimental.png)

## Troubleshooting (for bug reports; slows the game)

![Troubleshooting rows](img/settings-troubleshooting.png)

Leave these off to play. They exist so a log can show what went wrong:
**Diagnostics**, **Per-draw GPU timing**, **Glitch capture**, **Log detail**,
**System call log**, **Service call log**, **Start mode** and **Stop on
repeated errors**. None of them improves the game; most slow it down.

## Recommended clocks

PKP2NX raises a handheld Switch to the retail maximum (CPU 1020 MHz, GPU 460.8
MHz, memory 1331.2 MHz) when the game starts. It does **not** overclock:
anything above that comes from a clock tool you run yourself.

Our [published performance data](performance.md) was measured on this setup,
handheld, with Horizon OC 2.6.2:

| | Switch V1 | Switch Lite |
|---|---|---|
| CPU | stock | stock |
| GPU | governor on | governor on |
| Memory | about 1866 MHz | 2000 MHz |

This is a **starting point, not a proven best**: we did not compare it with
other clock settings. Stock clocks work. Overclocking is at your own risk, and
how far memory goes differs per console. If the game crashes or the picture
glitches, go back to stock. The same card is in the app's **System** tab.

![System tab with the Recommended clocks card](img/settings-system-clocks.png)
