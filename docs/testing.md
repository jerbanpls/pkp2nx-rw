# Testing PKP2NX

This page has two parts: [how we test a release](#how-we-test-a-release), and how you can test one
yourself.

How to test a PKP2NX build so that your report is useful. Pick the test that
matches what you want to check, follow its steps, and send what it asks for.

You must own the game and use your own dump. Never send game files, saves,
keys or dumps.

## How We Test a Release

These are the rules we follow before we call something tested. You can use them for your own
comparisons, too.

- **Real consoles:** We use a Switch V1, a Switch V2, and a Switch Lite, in handheld mode, on
  firmware 22.5.0 with game version 3.0.0. The last checks before a release
  use the same Switch files that you download.
- **A large save:** We play on a copy of a save with many built-up areas, never on the save itself.
  For PKP1.4.1, we also made a heavier copy with about 45% more objects and 118 more residents in
  the three towns below. It shows how the game holds up far into a playthrough.
- **Three busy towns:** We go to Bleak Beach, Withered Wasteland, and the main town of Bubbly Basin,
  always outside. In each, we stand still and turn the camera all the way around for about two
  minutes. Then we run, and open the bag and the menu. Traveling between the towns shows whether
  memory is given back.
- **The same spot:** We compare each arrival with a reference picture. If the spot is wrong, we
  repeat the run or mark it as not valid.
- **Fair speed comparisons:** Both versions run on the same console, with the same clock speeds and
  no FPS limit, and take turns. In longer runs, the first round only warms up. Work on speed needs
  at least three pairs of runs. If the difference is smaller than the normal spread between runs, we
  call it equal.
- **What we always check:** Start time, average frame rate, the slowest 1% of frames, memory, errors
  in the log, and crash files. We also check that a change in the game is still there after saving
  and restarting.
- **Honest words:** "Tested" means on a real console with the release files. Anything else is called
  "test build only" or "not tested".

### What We Tested for PKP1.5

These rows were seen on real devices with late test builds, on game version 3.0.0.

| What | How | Result |
| --- | --- | --- |
| Mods and cheats | Each one used on a Switch V1, V2, or Lite. Then all of them on together on the V1, with a save and a restart | Worked |
| Vanilla Mode | Switch V1 and Lite: on, off, save, and restart. Also set from the Windows app over Wi-Fi | Worked |
| Link Play | Switch V1 and V2: visits both ways, with Vanilla Mode on, and with the mods on. Then saving and restarting | Worked, and no items were lost |
| Small shader pack and Lighter Shaders | Switch V2, as a new player and as someone who updates | Worked |
| Updating the Windows app | Windows laptop: from PKP1.4.4, and from PKP1.5 to a newer test version | Worked |
| Connection message kept off the screen | Switch V1 and V2: we could not make the message appear, even without the fix | Not proven |
| Docked mode, OLED models, and Cloud Islands in this version | | Not tested |

### What We Tested for PKP1.4.1

| What | How | Result |
| --- | --- | --- |
| Snowflake party cooking pot | Switch V2, release files: from placing it to the finished cake in Withered Wasteland, then a restart. A finished cake in Bleak Beach also loaded, and we could take a slice | Worked |
| Professor's headpiece | Switch V1 and V2, release files, in saves where we got him stuck on purpose. His accessory came off and went back in the bag. On the V2, it stayed off after saving and restarting | Worked |
| 100,000-point photo challenge text | Switch V2, release files, in a save where we unlocked the challenge on purpose. English title and description | Worked |
| Upscaling choices | Switch V2, late test build: five runs in a busy town | Worked |
| Frame generation | Switch V1 and V2, late test build: camera turns in a busy town | Worked, still experimental |
| Fan | Switch V2, late test build, handheld: every choice, and 15 minutes of play. Sleep and restart were not tested | Removed in PKP1.4.2 |
| USB mouse | Tried with one mouse. The aiming fix in PKP1.4.4 came after that | A player confirmed that it works. Other mice are not tested |
| Docked mode | Played docked by us and by a Discord member | No issues |
| OLED models | Same chip and memory as the Switch V2 | Should run the same. Not tried by us |
| Link Play in this version | | Not tested |

**About the three game fixes:** We checked all three on a real Switch V2 with the PKP1.4.1 files you
download, on game version 3.0.0. They are our own fixes, not Nintendo's 3.0.1 update. Not tested yet:
Link Play with these fixes, and playing "Time to Party!" to the end after cooking early. If something
still goes wrong, please send a report with your log.

You can help most with the rows that say "not tested": see tests T8 and T16 to T20.

## The Rule That Matters Most: No Log, No Useful Report

**Logs are off by default.** A report without a log tells us little, and the
log of a run you did not record cannot be made afterward. Before every test:

**Testing tab (T10):** while **Testing Features** is on, the game writes a
Normal log by itself (PKP1.3.2 and newer). For every other test, turn the log
on yourself:

1. In the PKP2NX app, open **Something Wrong?**, then **Troubleshooting**.
2. Set **Log Detail** to **Normal**. (Not **Off**; it is slightly slower than
   Off, so switch it back when you are done testing.)
3. Start the game and run the test.

Every start of the game makes a new `last.log` and keeps the one before it as
`prev.log`. **Fetch the logs before you start the game again**, or the log of
your test is lost.

## Before Any Test

- **Back up your save** with JKSV (Pokopia, then a new backup).
- **Write down your setup:** PKP2NX version (top right in the PKP2NX app),
  console model, firmware and Atmosphère version, handheld or docked, and any
  overclock tool with its clocks.

## After Any Test: Get the Logs

1. Use the desktop app (**Something Wrong? → Fetch Logs**), or copy the files from the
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
  **App Settings → Updates** and turn **Test Builds** on.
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
  open the PKP2NX app's **Updates** page.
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

- **Setup:** if the tabs are missing, turn on **Extras → Mods and Cheats Tabs** in the PKP2NX app and
  start the game again.
- **Steps:** in the Mods tab, turn each switch on and off and leave Settings,
  then check that the feature changes in play. For a new player, every mod starts
  off. Jump momentum and Camera aim are sliders: the far left is Off. In the **Cheats** tab, turn on **Cheats**; its
  rows show at once. Move an action to **Use now**: the row shows **Done** or
  **No change**.
- **Should happen:** every row's text says what moving it does, and it does that.
- **Send:** the row's name, what its text says, what happened instead, and the
  logs.

### T6. Saves and the Save Editor

- **Setup:** back up your save with JKSV as well, once. Close the game. In the PKP2NX app, open **Saves**.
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
  features** to On. The tab has several pages (the **Page** row at the top). Use
  single player for the cheats: they do nothing in Link Play or at the title
  screen. If the tab is missing, turn on **Extras → Mods and Cheats Tabs** in the
  PKP2NX app and start the game again.
- **Steps:** try one row at a time and leave Settings after each:
  - **Finish crafting now:** start an item, then move the row to **Use now**.
    (**Building Time Skip** is in the **Cheats** tab since PKP1.4.)
  - **Free Crafting** (PKP1.5): turn it on and craft something you have no materials for.
    Turn it off: it is gray again.
  - **Auto-Stack:** turn it on, then open the bag with two partial stacks of one
    item.
  - **Weather:** pick **Rain (3)**, then **Clear (1)**, then **Game's own**, and
    wait a while in the game.
  - **Add an Item:** pick an item you do not have, add a few, then use or place
    one.
  - **Cheaters Chest** (PKP1.5): buy the extra Storage Box for 500 Life Coins in the
    shop, place it, and put items on all six pages. Pick it up, place it in another town,
    and look: the same items are in it. Save, restart, and look again.
  - **Bigger Portal Pod** (PKP1.5): put different items on pages 5, 6, and 7, move some between pages,
    then save and restart. Turn it off and open the pod: four pages. Turn it on again: every item is back.
  - **Go Home When Stuck** (PKP1.5): hold L + R + ZL + ZR for 3 seconds, also with a
    menu open. You arrive at home in the same town.
  - **Pokedex Teleport** (PKP1.5): open a resident's Pokedex entry, press Minus, and close
    the menus. You stand beside it. Try one that is indoors and one that is not in this
    town: the prompt says why you stay where you are.
  - **Resident Finder** (PKP1.5): open a resident's Pokedex entry and go back to the pause menu.
    Its picture on the map is twice as large as the others. Walk there: the resident is at that place.
  - **Gathering Boost** (PKP1.5): set 5x, then break tall grass, a natural rock, and a
    tree, and pick up sticks by hand. Place a block yourself and break it: you get one back.
  - **Longer Food Power-Ups** (PKP1.5): with the row off, eat a meal that powers up a move and note the
    number of uses. Use them up, set 5x, and eat the same meal: the number is five times as large.
  - **Legendary Tracker** (PKP1.5): in a town, before today's trip, turn it on and read the row's
    description. Take the trip with a doll it names, or with any doll when it says none. Tell us
    what it said and who was there.
  - **Free Building** (PKP1.5): put a kit down with no materials in your bag, bring its
    builder, and start it. Save and restart with the row off: the building still finishes.
  - **Your Own Music** (PKP1.5): put two WAV files in the `music` folder and walk around in a town.
    Change the music volume, put the console to sleep and wake it, and start an event or a music
    player: the game's own music comes back for it. Is yours too loud or too quiet?
  - **Undo Last Block** (PKP1.5): place three blocks and break one, then press **Use now** four
    times. The town and your bag are as before. Try it with a full bag, and after you change a block.
  - **Resident Battle** (PKP1.5): stand near two residents who are awake, choose Use now, and close
    the menus. They face each other, trade three hits, and one celebrates. Then both go on with their day.
  - **Color Presets** and **Colorblind Assist** (PKP1.5): try each value outdoors by day, at night,
    and indoors. Only the world changes, not the menus. Set both back: the picture is as before.
  - **Bigger Stacks** (PKP1.5): use a copy of your save. Put two stacks of 99 together, sort, move the
    stack to a box and back, save, and restart. Turn it off: it splits into free slots, and no item is lost.
  - **Faster Walking** (pre2): try 150% and 200%, walk and run along walls and
    ledges, then set Game's own again.
  - **Text Speed** (pre2): try Fast, Faster and Instant in a few talks, including
    long, multi-page ones and choice boxes.
  - **Time of Day** (pre2): pick an hour, close Settings and stay on the pause
    menu (it saves and reloads), then check the sky and the clock.
  - **Longer Days** (pre2): set 2x for a while with a building in progress, then
    Game's own. The sky must not jump and the building must not finish early.
  - **Complete Item List**, **Learn All Moves** (pre2): **Use now**, then look at
    the item list, the move wheel, Surf and Glide.
  - **Max Friendship** (pre2): stand near creatures you have met, **Use now**, then
    talk to them. Go elsewhere and use it again.
  - **Unlock Emotes and Photo Styles** (1.3.2): **Use now**, then open the emote
    wheel and try a few new emotes, and look through the photo mode's frames
    and filters.
  - **Learn All Recipes**, **Complete the Pokedex**, **Complete the Habitats**,
    **Complete the Cooking List** (1.4; one row in 1.3.2): **Use now**, then look
    at that list. Save, restart and check it is still complete.
- **Should happen:** each row does what its text says. The rows answer at once,
  and the list does not flicker much.
- **Send:** the row's name, what happened, a photo if the screen looked odd, and
  **always the logs**: every Testing row writes what it did there.

### T11. Language Pack (PKP1.3.2 and Newer)

- **Setup:** a community fan translation made as a RomFS mod, for the game version you play. PKP2NX
  ships no translations.
- **Steps:** copy its files to `/switch/pkp2nx/games/pokopia/langpack/`, start the game, and read a
  few menus and talks. Then remove the folder and start again.
- **Should happen:** the pack's text shows. Without the folder, the game's own text is back. A pack
  for another game version is refused, and the game's settings (**Details**) say why.
- **Send:** which pack, a photo of a screen, and the logs.

### T12. Mystery Gift from Your Own Gift Files (PKP1.3.2 and Newer)

- **Setup:** gift files you obtained yourself. PKP2NX contains no gifts. Turn on **Online Events**
  in the PKP2NX app.
- **Steps:** with the game closed, copy the files to `/switch/pkp2nx/games/pokopia/gifts/normal/`.
  Start the game and open its Mystery Gift screen.
- **Should happen:** the game lists the gifts, and you can receive them.
- **Send:** what the screen showed, and the logs.

### T13. Loading Screen and Shorter Start (PKP1.4)

- **Setup:** PKP1.4 or newer, save backed up.
- **Steps:** start the game three times, closing it fully in between. Then try **Dark** and **Off**
  under **Extras → Loading Screen**.
- **Should happen:** the picture shows from the start to the title. From the second start on,
  loading is clearly shorter.
- **Send:** your console model, the seconds of each start, and the logs.

### T14. Everyday Play with the Rewritten Version (PKP1.4)

- **Setup:** save backed up. Docked mode is tested only a little, so it helps most.
- **Steps:** play as usual for an hour or more: new areas, a movie from start to end and one you
  skip, sleep and wake, and docked if you can.
- **Should happen:** it plays as PKP1.3.2 did. Anything that does not is a bug.
- **Send:** what you did just before, and the logs.

### T15. Link Play with PKPal (PKP1.4 and Newer)

- **Setup:** a Switch 1 and a PC or phone on the same home network, each with its own save, both
  backed up. Build the title again once with the PKP1.4 desktop app or newer.
- **Steps:** host on one side and visit from the other, then the other way around. Walk about, pick
  something up, and leave.
- **Should happen:** both find each other, and both saves are fine afterward.
- **Send:** which side hosted, what the screens said, and the logs of **both** sides.

### T16. Upscaling (PKP1.4.1)

- **Setup:** a shader pack built again with PKP1.4.1 and copied to the Switch. In the PKP2NX app,
  open **Graphics Settings → Custom → Graphics**. Set **3D Resolution** to 960x540.
- **Steps:** stand in one spot. Take a screenshot with **FSR 1**, **Bilinear + Sharpening**,
  **Catmull-Rom**, and **SGSR 1**. Close the game before each change.
- **Should happen:** the edges get clearer, most of all with **SGSR 1**. If all pictures look the
  same, the new shaders are not on the console.
- **Send:** the screenshots, which one you like best, and the logs.

### T17. Frame Generation (PKP1.4.1)

- **Setup:** frame generation set up and turned on in the PKP2NX app. Write down your clock speeds.
- **Steps:** walk through a busy town and turn the camera for 5 minutes. Turn frame generation off
  and repeat the same route.
- **Should happen:** movement looks smoother with it on. Buttons react a little later. The picture
  does not flicker or tear.
- **Send:** what looked better or worse, a short video if you can, and the logs of both runs.

### T18. USB Mouse (PKP1.4.1)

- **Setup:** the console in its dock, a USB mouse in the dock, and both Joy-Con detached.
- **Steps:** move the pointer, click on things, place an item, and open the menus. Unplug the mouse
  and plug it in again.
- **Should happen:** the mouse works as the game's pointer, also after you plug it in again.
- **Send:** the brand and model of the mouse, what worked, and the logs. A "worked" report helps a
  lot here.

### T20. The Three Game Bug Fixes (PKP1.4.1)

- **Setup:** save backed up, game version 3.0.0. Any one of these helps.
- **Steps:**
  1. Place the snowflake party cooking pot before you finish "Time to Party!" and cook at it.
  2. If Professor Tangrowth is stuck with his headpiece in your save, stand next to him and press
     **Y**.
  3. With the game in English, open the 100,000-point photo challenge and read its text.
- **Should happen:** the pot opens, the headpiece comes off, and the text says 100,000.
- **Send:** which one you tried, a photo, and the logs.
