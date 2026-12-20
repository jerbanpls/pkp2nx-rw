# Testing PKP2NX

How to test a PKP2NX build so that your report helps. Pick the test that
matches what you want to check, follow its steps, and send what it asks for.
You must own the game and use your own dump. Never send game files, saves,
keys or dumps.

## Before any test

1. **Back up your save** with JKSV (Pokopia, then a new backup).
2. **Note your setup:** PKP2NX version (Settings app, **System** page),
   console model, firmware and Atmosphère version, handheld or docked, and any
   overclock tool and its clocks.
3. **Turn on the log:** in the PKP2NX Settings app, open the game, then
   **Troubleshooting**, and set **Log detail** to **Normal**. It slows the game
   a little; turn it off when you are done.
4. **After the test, fetch the logs before starting the game again.** Every
   start makes a new `last.log` and keeps one older log as `prev.log`. Fetch them
   with the desktop app (**Console → Fetch logs**) or copy them from the SD card:
   `/switch/pkp2nx/games/pokopia/logs/` (`/switch/ounce2nx/...` on setups from
   before the rename). Send `last.log` and `last-summary.txt`, plus `prev.log`
   for a crash.

Logs hold no game data, but they can hold your console's serial number. If you
do not want it public, say so in the issue and we will arrange another way.

## Report

Open an issue on GitHub (the **Issues** tab, then **Bug report**)
with: the test number, your setup, the steps you took, what you expected,
what happened (a photo of the screen helps), and the logs. One problem per
report.

## Tests

### T1. Install and first start

- **Steps:** install the build as the release page says, start the game from the
  home screen, load your save, play 5 minutes.
- **Expect:** the game reaches your island; no black screen, no crash.
- **Send:** if it fails, the logs and the last screen you saw.

### T2. Update on the console (from a test build)

- **Setup:** a console on the previous test build. Settings app → System →
  Updates, **Test builds** on.
- **Steps:** check for updates, install, start the game. Then try **Undo**, start
  the game again, and install once more. Last, press **Keep this update**.
- **Expect:** each step finishes with a clear message; the game starts after each
  one; after Keep this update, Undo says there is no update to go back to.
- **Send:** a photo of any error message, and the logs.

### T3. Rescue

- **Setup:** right after an update from T2.
- **Steps:** open the PKP2NX Rescue app from the Homebrew Menu, confirm, then
  open the Settings app's Updates page.
- **Expect:** Rescue puts the previous version back; Updates says
  "Previous installation restored." and can update again.
- **Send:** photos of both screens if anything differs.

### T4. Time travel and events

- **Setup:** the game's Settings, **Mods** menu, **Time** tab. Set **Time
  zone** to your console's (for example UTC-5).
- **Steps:**
  1. Move an event to **Travel here**: it says **Picked**, and **Game clock** says
     "Travel to (date), 12:00".
  2. Close Settings and **stay on the pause menu**: the game saves, goes to the
     title and comes back on that date. The event should be running.
  3. Pick another event, close Settings, then close the pause menu at once.
     Open the Time tab: **Game clock** says "Waiting: (date)". Open the pause
     menu: the trip happens then.
  4. Move **Back to real time** to **Use now**, close Settings, stay on the pause menu: the
     game comes back on today's date.
- **Expect:** dates and times match your console's local time.
- **Send:** which step differed, a photo of the Time tab, and the logs.

### T5. Mods menu

- **Steps:** in the Mods tab, turn each switch on and off and leave Settings;
  check that the feature changes in play. Jump momentum and Camera aim are
  sliders: the far left is Off. In the **Cheats** tab, turn on **Cheats**: its
  rows show at once. Move an action to **Use now**: the row shows **Done** or
  **No change**.
- **Expect:** every row's text says what moving it does, and it does that.
- **Send:** the row's name, what its text says, what happened instead.

### T6. Save editor

- **Setup:** Settings app → **Save editor**.
- **Steps:** with no JKSV backup, open it: a "No backups found" card with
  **Check again**, nothing floating on the screen. Make a backup with JKSV,
  press Check again, open it, change one thing, save. Also try **Wheels, Dive
  and food boosts** (swap two wheel slots, unlock Dive) and a list's
  **choose single entries** (unlock one entry, then Take back last unlock).
- **Expect:** a new backup appears next to the old one; your game save and the
  chosen backup are not changed. Restore the new one with JKSV to use it.
- **Send:** a photo of any odd screen or error, and the logs.

### T7. Performance

- **Setup:** handheld, same clocks every time, Log detail **Normal**.
- **Steps:** load your save, stand in one busy spot of your island for
  10 minutes, then walk the same route for 5 minutes. Quit with Home, close the
  game.
- **Expect:** nothing to judge yourself: the numbers are in the log. The log and
  `last-summary.txt` now include the 1% and 0.1% lows (frame rate of the slowest
  1% and 0.1% of frames).
- **Send:** `last.log`, `last-summary.txt`, your clocks, and what felt slow
  (where and when).

### T8. Link Play

- **Setup:** two consoles with PKP2NX and `ldn_mitm`, on the same Wi-Fi.
- **Steps:** host on one, join from the other, play 10 minutes together
  (build, interact, visit).
- **Expect:** both can join, see each other and interact.
- **Send:** the logs of **both** consoles and which one hosted.

### T9. A crash or freeze

- **Steps:** note what you were doing. Restart the console, then fetch the logs
  **before** starting the game again.
- **Send:** `last.log` and `prev.log`, and what you did just before it.

### T10. Testing tab (PKP1.3-pre1 and newer)

- **Setup:** **back up your save with JKSV first, every time**, above all the
  save you play every day: several rows change your save for good. In the game:
  Settings → the **Testing** tab (the last one) → **Testing features** On. The
  tab has two pages (the **Page** row at the top). Single player for the cheats:
  they do nothing in Link Play or at the title screen.
- **Steps:** try one row at a time and leave Settings after each:
  - **Building time skip** / **Finish crafting now**: start a building or an
    item, then move the row to **Use now**.
  - **Auto-stack**: turn it on, open the bag with two part stacks of one item.
  - **Unlock all recipes**: **Use now**, then look through the recipe list.
  - **Weather**: pick **Rain (3)**, then **Clear (1)**, then **Game's own**,
    and wait a while in game.
  - **Add an item**: pick an item you do not have, add a few, then use or
    place one.
  - **Faster walking** (pre2): try 150% and 200%, walk and run along walls
    and ledges, then set Game's own again.
  - **Text speed** (pre2): Fast, Faster and Instant in a few talks, also long
    and multi-page ones and choice boxes.
  - **Time of day** (pre2): pick an hour, close Settings and stay on the pause
    menu (it saves and reloads); check the sky and the clock.
  - **Longer days** (pre2): 2x for a while with a building in progress; then
    Game's own. The sky must not jump and the building must not finish early.
  - **Complete item list**, **Learn all moves** (pre2): Use now, then look at
    the item list, the move wheel, Surf and Glide.
  - **Max friendship** (pre2): stand near Pokemon you have met, Use now, then
    talk to them; go elsewhere and use it again.
- **Expect:** each row does what its text says; the rows answer at once and the
  list does not flicker much.
- **Send:** the row's name, what happened, a photo if the screen looked odd,
  and **always the logs** (`/switch/pkp2nx/games/pokopia/logs/last.log`, and
  `prev.log` after a crash): every Testing row writes what it did there. Saying
  "worked, nothing odd" helps too: that is how these rows leave Testing.
