# Build the Shader Pack on Your Phone (Beta)

The PKP2NX phone app does the long step on an Android phone: it builds Pokopia's shader pack from your own
dump. You must own the game and supply that dump. The app has no game files and cannot get them for you.

**You still need a computer once:** the PKP2NX desktop app packs the game's title with your console's keys, makes
the movie pack, and copies the game to your Switch. The phone app never asks for those keys.

## What You Need

- A phone with Android 11 or newer, a 64-bit ARM chip, and about 22 GB of free space while it works
- Its charger, and a whole night. You can use the phone meanwhile, turn the screen off, or stop and go on later
- Your own dump of Pokopia 2.0.1a or 3.0.0, extracted: a folder with `exefs` and `romfs` in it. A `.nup` file does not
  work here
- PKP1.5 or newer on your Switch. Older versions cannot read the pack that the phone makes. That includes an older
  version that you bring back with **PKP2NX Rescue**

## On the Computer, Once

Do not select **Prepare Pokopia**: it builds the shader pack too. Instead:

1. Choose your dump when the app asks for it. Then select **Open Setup**, and **Choose Keyset…** for your keys.
2. Select **Set Up the Connection** and connect your Switch or its SD card.
3. Open **See Every Step**. Skip the **Shader Pack** step, also when it is the highlighted one.
4. **Title (NSP):** Select **Build the Title**.
5. **Movie Pack:** Select **Re-encode Movies**.
6. **Copy to the Console:** Select **Copy to the Console**. Then open the PKP2NX app on your Switch and select
   **Install**.

Afterward, the app still says that the shader pack is missing on the computer. That is right: it comes from your
phone.

## On the Phone

1. Download `PKP2NX-android-arm64.apk` from the [latest release](../../../releases/latest) on your phone, and
   open it. Android asks whether your browser may install apps: allow it for this one time.
2. Open the app. Select **Choose Folder** and pick the folder with your dump.
3. Select **Build**, and plug the phone in. The app pauses by itself when the phone gets too warm or the battery
   is low, and goes on by itself afterward.
4. Put your Switch's SD card in the phone or in a card reader. Select **Save the Pack** and pick the card. If
   Android does not allow that, pick the folder named `switch` on it.
5. Eject the card in Android's settings, put it back in your Switch, and start the game.

The pack goes to `/switch/pkp2nx/games/pokopia/` on the SD card. You can also save it to a folder on the phone and
copy it to the card later.

When a newer version of the app has new shaders, open it and select **Add New Shaders**. That takes minutes,
not hours. **Delete Everything** removes the app's copy of your game files, its work, and the pack. Your own dump and
what you saved stay.

## Privacy

The app has no permission to go online. It reads only the folder you pick and writes only to the folder you
pick. See [PRIVACY.md](../PRIVACY.md).

[How to build the app yourself](building.md#the-phone-app).
