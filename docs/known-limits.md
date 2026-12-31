# Known Limits

What PKP2NX does not do yet, and what we have and have not tested.

- **Pokopia only**, updates 3.0.0 and 2.0.1a. No other game is supported.
- **Game version 2.0.1a** has the game, Link Play, the picture settings and the
  save editor. It has no mods, no extra tabs in the game's Settings and no
  updates on the console: those need 3.0.0.
- **Tested on firmware 22.5.0**, on three consoles: a Switch V1 (Erista), a
  Switch V2 and a Switch Lite (both Mariko), all with Atmosphère 1.12.3 on
  emuMMC, in handheld and docked mode. OLED and other firmware are untested.
- **Firmware 19.0.1:** PKP1.3.2 stopped at startup on the one Switch V2 we
  tried, twice out of two. The same console started it after its update to
  22.5.0. Before you update, make sure your Atmosphère supports that firmware.
- **Firmware 20.5.0** works offline, but it cannot connect to a console on
  22.5.0 for Link Play or Cloud Islands: 22.5.0 changed the network protocol
  (it added what Switch 2 compatibility needs).
- **Link Play** is tested only through `ldn_mitm` over home Wi-Fi, with two
  consoles. Local wireless without `ldn_mitm` and more than two players are
  untested.
- **Cloud Islands** works only with your own `pkp2nx-cloud-server` on your
  home network. There is no internet play and no connection to official
  servers; never expose the server to the internet.
- **Performance:** aims for 30 fps at 720p; dynamic resolution lowers the
  picture in busy scenes. Overclocking (Horizon OC) helps but is optional.
  Measured numbers: [Performance data](performance.md).
- **Computers:** Windows (64-bit), Linux, or a Mac with Apple silicon. The Mac download can arrive
  a little after the others, and nobody has reported on a real Mac yet. If the Windows app gives
  you trouble, the Linux app also runs in WSL2.
- **Save editor:** Experimental. We have used it on one Switch V2 with game version 3.0.0.
- **Console language:** Experimental and not yet tested on a console.
- **4th CPU core sharing:** Not yet tested with Link Play.
- **Consoles modified with 8 GB of memory:** Not tested. **Extra memory** is off by default.
- **You build your own title:** releases contain the tools, never the game.
  The first shader pack build takes a while and a good amount of RAM.
