# Testing PKP2NX

How to test a PKP2NX build so that your report is useful. Pick the test that
matches what you want to check, follow its steps, and send what it asks for.

You must own the game and use your own dump. Never send game files, saves,
keys or dumps.

## The Rule That Matters Most: No Log, No Useful Report

**Logs are off by default.** A report without a log tells us little, and the
log of a run you did not record cannot be made afterward. Before every test:

**Testing tab (T10):** while **Testing features** is on, the game writes a
Normal log by itself (PKP1.3.2 and newer). For every other test, turn the log
on yourself:

1. In the PKP2NX Settings app, open the game, then **Troubleshooting**.
2. Set **Log Detail** to **Normal**. (Not **Off**; it is slightly slower than
   Off, so switch it back when you are done testing.)
3. Start the game and run the test.

Every start of the game makes a new `last.log` and keeps the one before it as
`prev.log`. **Fetch the logs before you start the game again**, or the log of
your test is lost.

## Before Any Test

- **Back up your save** with JKSV (Pokopia, then a new backup).
- **Write down your setup:** PKP2NX version (PKP2NX app on the Switch, **App Settings**),
  console model, firmware and Atmosphère version, handheld or docked, and any
  overclock tool with its clocks.

## After Any Test: Get the Logs

1. Use the desktop app (**Console → Fetch Logs**), or copy the files from the
   SD card: `/switch/pkp2nx/games/pokopia/logs/`
   (`/switch/ounce2nx/...` on setups from before the rename).
2. Send `last.log` and `last-summary.txt`. After a crash, also send
   `prev.log`.
3. **Check the file before you send it:** `last.log` should not be empty. If it
   is empty or missing, Log detail was Off; set it to Normal and repeat the
   test.

Logs hold no game data, but they can hold your console's serial number. If you
do not want it public, say so in the report and we will arrange another way.

## How to Report

Use the **Test report** form: on the repository's **Issues** tab, choose **New
issue**, then **Test report**. It asks for the items below; for a plain bug
outside a test, use **Bug report** instead.

- the test number (for example T4), and the PKP2NX version
- your setup (see "Before any test")
- **Result:** worked, worked with a problem, or failed
- the steps you took, what you expected, and what happened (a photo of the
  screen helps)
- the logs: drag the files into the form to attach them

One problem per report. **A report of "worked, nothing odd" is just as useful**
as a failure: it is how a feature leaves testing. Send the logs for those too.

## Tests

Each test has the same parts: **Steps**, **Should happen**, **Send**. Every
test also needs the log steps above.

### T1. Install and First Start

- **Steps:** install the build as the release page says, start the game from the
  home screen, load your save, play for 5 minutes.
- **Should happen:** the game reaches your island, with no black screen and no
  crash.
- **Send:** the logs, and if it fails, the last screen you saw.

### T2. Update on the Console (from a Test Build)

- **Setup:** a console on the previous test build. In the PKP2NX app, go to
  This app → Updates and turn **Test Builds** on.
- **Steps:** check for updates, install, and start the game. Then try **Undo**,
  start the game again, and install once more. Last, press **Keep this
  update**.
- **Should happen:** each step ends with a clear message, and the game starts
  after each one. After **Keep This Update**, Undo says there is no update to go
  back to.
- **Send:** a photo of any error message, and the logs.

### T3. Rescue

- **Setup:** right after an update from T2.
- **Steps:** open the PKP2NX Rescue app from the Homebrew Menu, confirm, then
  open the Settings app's Updates page.
- **Should happen:** Rescue puts the previous version back. Updates says
  "Previous installation restored." and can update again.
- **Send:** photos of both screens if anything differs.

### T4. Time Travel and Events

- **Setup:** in the game's Settings, open the **Mods** menu and the **Time**
  tab. Set **Time zone** to your console's (for example UTC-5).
- **Steps:**
  1. Move an event to **Travel here**. It says **Picked**, and **Game clock**
     says "Travel to (date), 12:00".
  2. Close Settings and **stay on the pause menu**. The game saves, goes to the
     title and comes back on that date, with the event running.
  3. Pick another event, close Settings, then close the pause menu at once.
     Open the Time tab: **Game clock** says "Waiting: (date)". Open the pause
     menu: the trip happens then.
  4. Move **Back to real time** to **Use now**, close Settings and stay on the
     pause menu. The game comes back on today's date.
- **Should happen:** dates and times match your console's local time.
- **Send:** which step differed, a photo of the Time tab, and the logs.

### T5. Mods Menu

- **Steps:** in the Mods tab, turn each switch on and off and leave Settings,
  then check that the feature changes in play. Jump momentum and Camera aim are
  sliders: the far left is Off. In the **Cheats** tab, turn on **Cheats**; its
  rows show at once. Move an action to **Use now**: the row shows **Done** or
  **No change**.
- **Should happen:** every row's text says what moving it does, and it does that.
- **Send:** the row's name, what its text says, what happened instead, and the
  logs.

### T6. Saves and the Save Editor

- **Setup:** back up your save with JKSV as well, once. Close the game. Settings app → **Saves**.
- **Steps:**
  1. Choose **Back Up Now**. The backup appears in the list with today's date.
  2. Press A on it, then **Edit a Copy of It**. Change one thing, press X, then **Save**.
     Answer **Not Now**. The list now has an **Edited copy**.
  3. Restore the edited copy. Start the game, check the change, and close the game.
  4. Restore the backup marked **Before a restore**, and check that the change is gone.
  5. In the editor also try **Bag** (add an item by its name, then paint one), **Wheels** (swap two
     places), **Upgrades**, and a list of the **Catalog** (unlock one entry, then press Y to undo it).
- **Should happen:** each step says that it finished, and the game loads the save you restored.
  While the game is open the page offers to close it and changes nothing before that.
- **Send:** a photo of any odd screen or error, and the logs.

### T7. Performance

- **Setup:** handheld, the same clocks every time, **Log Detail** on **Normal**.
- **Steps:** load your save and stand in one busy spot of your island for
  10 minutes, then walk the same route for 5 minutes. Quit with Home and close
  the game.
- **Should happen:** you have nothing to judge yourself; the numbers are in the
  log. `last.log` and `last-summary.txt` include the 1% and 0.1% lows (the frame
  rate of the slowest 1% and 0.1% of frames).
- **Send:** `last.log`, `last-summary.txt`, your clocks, and what felt slow
  (where and when).

### T8. Link Play

- **Setup:** two consoles with PKP2NX and `ldn_mitm`, on the same Wi-Fi.
- **Steps:** host on one console, join from the other, and play together for
  10 minutes (build, interact, visit).
- **Should happen:** both can join, see each other and interact.
- **Send:** the logs of **both** consoles, and which one hosted.

### T9. A Crash or Freeze

- **Steps:** note what you were doing. Restart the console, then fetch the logs
  **before** starting the game again.
- **Send:** `last.log` and `prev.log`, and what you did just before it.

### T10. Testing Tab (PKP1.3-pre1 and Newer)

- **Setup:** **back up your save with JKSV first, every time**, above all the
  save you play every day: several rows change your save for good. In the game,
  open Settings → the **Testing** tab (the last one) and set **Testing
  features** to On. The tab has three pages (the **Page** row at the top). Use
  single player for the cheats: they do nothing in Link Play or at the title
  screen.
- **Steps:** try one row at a time and leave Settings after each:
  - **Finish crafting now:** start an item, then move the row to **Use now**.
    (**Building time skip** is in the **Cheats** tab since PKP1.4.)
  - **Auto-stack:** turn it on, then open the bag with two partial stacks of one
    item.
  - **Weather:** pick **Rain (3)**, then **Clear (1)**, then **Game's own**, and
    wait a while in the game.
  - **Add an Item:** pick an item you do not have, add a few, then use or place
    one.
  - **Faster walking** (pre2): try 150% and 200%, walk and run along walls and
    ledges, then set Game's own again.
  - **Text speed** (pre2): try Fast, Faster and Instant in a few talks, including
    long, multi-page ones and choice boxes.
  - **Time of day** (pre2): pick an hour, close Settings and stay on the pause
    menu (it saves and reloads), then check the sky and the clock.
  - **Longer days** (pre2): set 2x for a while with a building in progress, then
    Game's own. The sky must not jump and the building must not finish early.
  - **Complete item list**, **Learn all moves** (pre2): **Use now**, then look at
    the item list, the move wheel, Surf and Glide.
  - **Max friendship** (pre2): stand near creatures you have met, **Use now**, then
    talk to them. Go elsewhere and use it again.
  - **Unlock emotes and photo styles** (1.3.2): **Use now**, then open the emote
    wheel and try a few new emotes, and look through the photo mode's frames
    and filters.
  - **Learn all recipes**, **Complete the Pokedex**, **Complete the habitats**,
    **Complete the cooking list** (1.4; one row in 1.3.2): **Use now**, then look
    at that list. Save, restart and check it is still complete.
- **Should happen:** each row does what its text says. The rows answer at once,
  and the list does not flicker much.
- **Send:** the row's name, what happened, a photo if the screen looked odd, and
  **always the logs**: every Testing row writes what it did there.
