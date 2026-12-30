# Privacy

What PKP2NX sends over the internet, to whom, and how to stop it. Written from the code in this repository
(checked against the code on 2026-12-21, not on a device).

In short:
- Accounts and sign-in: none. PKP2NX has no account of its own.
- Telemetry, analytics, crash upload: none. Logs are sent only when you press Send logs, and only to a receiver
  you set up yourself.
- Features that need a server: update checks (console and desktop app), Cloud Islands and island time (only with your
  own Cloud Islands server), log sending (only to your own receiver). None of them runs until you press its button or
  switch it on yourself.
- The game's own online play (Cloud Islands, Link Play) is the game's code, not PKP2NX's: where it goes is set by the
  island server you choose or by your console's hosts file (`docs/cloud-islands.md`). Link Play over `ldn_mitm` stays on your local Wi-Fi.
- The phone app cannot go online: it has no permission for it.
- Every connection shows your IP address to the server at the other end.

Questions about privacy: open an issue on this repository.

## Connections at a glance
| What | Goes to | When | Turn it off |
|---|---|---|---|
| Console update check and download | `github.com`, `objects.githubusercontent.com`, `release-assets.githubusercontent.com`, `github-releases.githubusercontent.com` | Only when you press Check for update or Download, with Updates on | Updates is off until you turn it on (System → Updates) |
| Desktop app update check | `api.github.com` | Only when you press **Check for Updates** in Settings, or at each start if you switched **Check at Start** on | **Check at Start** is off until you turn it on (Settings → Updates) |
| Desktop app update download | `github.com` release files | Only after you say Update now | Do not accept the offer |
| Cloud Islands setup | The addresses of your own home network, then your own Cloud Islands server | Only when you select **Find It for Me** or **Type Its Address** | Do not select it |
| Cloud Islands play | Your own Cloud Islands server (`cloud_host`) | When you go online in the game, after you set it up | **Your Island Server → Turn Off** (off until you set it up) |
| Island time | Your own Cloud Islands server (`cloud_host`) | When the game goes online, if `cloud_host` is set and Testing is on | Leave `cloud_host` empty (the default) |
| Send Logs | Your own log receiver (`logs.ini`) | Only when you press Send logs and confirm | Do not install `logs.ini` (absent by default) |
| Discord link | `discord.pkp2nx.com` in your browser | Only when you press Join the Discord | Do not press it |

## Console update check and download
- What it is for: finding and installing a newer PKP2NX on the console.
- When: only when you press **Check for Update** or **Download** in the settings app, and only while Updates is on.
- What is sent: ordinary HTTPS requests for this project's release files, with the header `User-Agent: PKP2NX`.
  No account, console ID or settings.
- Who runs it: GitHub (the release files of this repository). Hosts other than the four in the table are refused.
- What is kept, and for how long: whatever GitHub keeps of its own request logs; PKP2NX keeps nothing remote.
- Turn it off: Updates is off by default; leave it off (System → Updates).
- Source: `src/settings/update_ui.cpp`, `src/settings/update_http.cpp`, `src/settings/update.cpp`

## Desktop app update check and download
- What it is for: telling you that a newer desktop app exists, and installing it if you agree.
- When: when you press **Check for Updates** in Settings. With **Check at Start** on, also once at each start.
  The download runs only after you choose Update now.
- What is sent: requests to the GitHub API for this repository's release list, then the release files, with the
  generic header `User-Agent: Ounce2NX-desktop` (no user or machine details).
- Who runs it: GitHub.
- What is kept, and for how long: whatever GitHub keeps of its own request logs.
- Turn it off: **Check at Start** is off by default; leave it off (`auto_update = on` in `desktop.ini` is on).
- Source: `src/gui/selfupdate.cpp`, `src/gui/settings_tab.cpp`, `src/gui/engine.cpp`, `tools/engine/o2n_fetch.py`

## Cloud Islands setup and play
- What it is for: finding your own Cloud Islands server, and leading the game to it.
- When: the search runs only when you select **Extras → Cloud Islands → Your Island Server → Find It for Me** in the
  PKP2NX app. After that, the game goes to the server whenever you go online in it.
- What is sent: the search tries to connect to port 8080 of the 254 addresses around your console's own, and asks those
  that answer for `/pkp/ca.der` and `/pkp/island-time`. Nothing about you or the console is in it, and nothing leaves
  your home network. While you play, the game sends your server what Cloud Islands needs: your player's name, your
  islands, and an ID for the player. That ID is the linked account's, or one made from the console's profile.
- Who runs it: you, on your own server (`pkp2nx-cloud-server`).
- What is kept, and for how long: your islands and players, on your server, until you delete them.
- Turn it off: it is off until you set it up; then **Your Island Server → Turn Off**.
- Source: `src/settings/cloud_islands.cpp`, `src/settings/cloud_page.cpp`, `src/runtime/ipc_dns.c`,
  `src/runtime/ipc_net.c`

## Island time
- What it is for: checking that your own Cloud Islands server can be reached; its island time goes to the game's log.
- When: when the game goes online, if `cloud_host` is set in the game's `settings.ini` and **Testing** is on in the
  game's Settings.
- What is sent: `GET /pkp/island-time`, to the address you set (`cloud_host`, port `cloud_time_port`, default 8080). Plain HTTP on your own network.
- Who runs it: you, on your own server (`pkp2nx-cloud-server`).
- What is kept, and for how long: only what your server logs of its own requests.
- Turn it off: leave `cloud_host` empty (the default).
- Source: `mods/pokopia/core/pkp_http.cpp`, `src/common/config.c`, `src/runtime/modhook.c`

## Send logs
- What it is for: getting logs from a console to a receiver for a bug report.
- When: only when you press **Send Logs** on the console and confirm.
- What is sent: the recent PKP2NX logs of every game, the settings app version and the console's firmware
  version, with the upload token. Logs can contain addresses and serial numbers; the confirmation says so.
- Who runs it: you, with `tools/logdrop/logdrop.py serve` on your own network.
- What is kept, and for how long: the report, in the receiver's inbox folder, until you delete it.
- Turn it off: do not put `logs.ini` and `logs-ca.der` on the console (they are absent by default).
- Source: `src/settings/update_ui.cpp` (`sendLogs`), `src/settings/update_http.cpp`, `tools/logdrop/logdrop.py`

## Discord link
- What it is for: opening the project's Discord invite.
- When: only when you press **Join the Discord** in the desktop app; your browser opens the link.
- What is sent: what your browser sends to any web page.
- Who runs it: the PKP2NX project (the link), Discord (the server).
- Turn it off: do not press it.
- Source: `src/gui/settings_tab.cpp`

## Your own console and PC
The desktop app copies files to your console by FTP or USB, to the address you enter (`src/gui/console_tab.cpp`).
That stays between your PC and your console. Build and release scripts in `scripts/` download tools and post
release notes; they run only for people who build PKP2NX, not for players.

## The phone app
The app for Android (`android/`) makes no connection at all: it has no permission to go online, so Android refuses it
any. It has no accounts, no statistics and no crash reports.
- It reads only the folder you pick, and writes only to the folder or card you pick.
- It keeps a copy of your game files, the work files, the pack and a log in its own storage, which other apps cannot read
  and Android's backup leaves out. **Delete Everything** removes all of it, and so does uninstalling the app.
- It never asks for your console's keys.
- Source: `android/app/src/main/AndroidManifest.xml`, `android/app/src/main/java/com/pkp2nx/app/shaders/`

## Changing this page
A change that adds or alters a connection updates this page in the same change. A new connection that sends anything
about the user starts off until the user turns it on.
