# Self-Hosted Cloud Islands & Link Play (LAN Only)

PKP2NX supports local multiplayer on Switch 1 using your own dumps and your own
local network hardware:

1. **Local Link Play (`ldn_mitm`):** Works over local Wi-Fi when `ldn_mitm` is
   enabled on Atmosphere and your game profile provides `local_comm_id`. PKP2NX
   automatically registers a Switch 1 socket buffer client (`bsd` `RegisterClient`)
   and replays `ldn` `Scan` before `Connect`.
2. **Self-hosted Cloud Islands (`pkp2nx-cloud-server`):** Connects to your own
   private LAN instance of `pkp2nx-cloud-server` (GPL-3.0-or-later, derived from
   `Raikaru/pokopia-cloud-server`) instead of any external server.

## Set It Up on Your Switch (PKP1.4.3 and Newer)

You need `pkp2nx-cloud-server` running on a computer or home server on the same
network. Its [setup guide](https://pkp2nx.com/cloud-server) covers Unraid, Linux
or Raspberry Pi, Windows or Mac, and Synology or other NAS. Then, on each Switch:

1. Open the PKP2NX app and go to **Extras → Cloud Islands → Your Island Server**.
2. Select **Find It for Me**. If it isn't found, select **Type Its Address** and
   enter the server's address, for example `192.168.1.50`.
3. Select **Use It**, then start the game.
4. In the game, go to the PC in your town and choose **Link Play → Play on a
   Cloud Island**.

There are no files to copy, and the Switch doesn't need a restart. The app takes
the server's public certificate, saves its address in the game's settings, and
turns on **Online Events**. While the game runs, PKP2NX leads only the game's
island addresses to your server. All other addresses are looked up as before, so
a hosts file that blocks Nintendo keeps doing that.

- **Your profile doesn't have to be linked to a Nintendo Account.** A linked
  profile is known to your server by its account ID, any other by an ID made from
  the profile. If you link the profile later, your server sees a new player.
- **"Update Your Server":** Your server is older and can't hand out its
  certificate. Update it, or set up the console by hand as below.
- **Turn it off:** **Your Island Server → Turn Off**.

## Set It Up by Hand (Older Versions)

If this already works for you, you don't need to change anything.

1. Copy `ca.der` (the public certificate only) from your server's certificate
   folder to `sdmc:/switch/pkp2nx/cloud_ca.der`. Never share `ca.key` or
   `server.key`.
2. Tell the console where your server is. Use one of these:
   - **PKP1.4.3 and newer:** Set `cloud_host = 192.0.2.10` (your server's IPv4
     address; a host name does not work) in the game's `settings.ini`.
   - **All versions:** Add these lines to the hosts file that your console uses,
     such as `/atmosphere/hosts/emummc.txt`, then restart the console:

```text
# Your own Cloud Islands server (put ABOVE a line that blocks *nintendo*)
192.0.2.10 npln.nintendo.net
192.0.2.10 *.npln.nintendo.net
192.0.2.10 *.npln.srv.nintendo.net
192.0.2.10 *.t.npln.srv.nintendo.net
192.0.2.10 *.lp1.t.npln.srv.nintendo.net
```

If the file has lines that block Nintendo, such as `127.0.0.1 *nintendo*`, keep
them.

With `cloud_ca.der` on the SD card, PKP2NX gives it to the game in place of the
console's own certificates, and gives your server an unsigned token with the
player's ID, so that it can tell players apart. Without the file, the account
answers that your console gives the game are never changed.

## Check the Connection

Switch **Testing** on in the game's Settings (game version 3.0.0). When the game
goes online, its log says `island time:` and the server's answer. The log also
says `Cloud Islands:` with each address that was led to your server.

## Legal & Safety Notes

- This feature is strictly for **private local-network play** using your own
  legally owned game dumps and your own self-hosted backend.
- Do **not** expose `pkp2nx-cloud-server` with `--insecure-no-auth` or plain HTTP
  ports to the public internet.
- PKP2NX ships zero certificates, keys, Nintendo code, or game data.
