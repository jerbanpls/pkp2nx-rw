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

## Keeping Nintendo Servers Blocked on emuMMC

Never remove `127.0.0.1 *nintendo*` from `/atmosphere/hosts/emummc.txt`.
To route only private Cloud Islands traffic to your own server on your LAN
(replace `192.0.2.10` with your own server's LAN IP):

```text
# Private Cloud Islands server on your LAN (put ABOVE the wildcard block)
192.0.2.10 npln.nintendo.net
192.0.2.10 *.npln.nintendo.net
192.0.2.10 *.npln.srv.nintendo.net
192.0.2.10 *.t.npln.srv.nintendo.net
192.0.2.10 *.lp1.t.npln.srv.nintendo.net

# Keep all other Nintendo domains blocked
127.0.0.1 *nintendo*
127.0.0.1 *nintendowifi*
127.0.0.1 *nintendoswitch*
```

## Trusting Your Server's CA

1. Start `pkp2nx-cloud-server` (`Docker` / `Unraid` / Python). Step-by-step
   instructions for Unraid, Linux or Raspberry Pi, Windows or Mac, and Synology or
   other NAS are in its [setup guide](https://pkp2nx.com/cloud-server).
   On first boot it
   generates its own private CA and server certificate in `/certs` and outputs
   `/certs/ca.der`. Never share your `ca.key` or `server.key`.
2. Copy `ca.der` (the public certificate only) to your Switch SD card at:
   `sdmc:/switch/pkp2nx/cloud_ca.der`
3. When `cloud_ca.der` is present, PKP2NX provides it to `ssl` contexts and uses
   your console's own account ID in an unsigned local token so different consoles
   on your LAN remain distinct players on your private server. Without the file,
   the account answers your console gives the game are never changed.
   The profile you play with must be linked to a Nintendo Account (System
   Settings, Users): only a linked profile has an account ID. For any other,
   PKP2NX leaves the console's answers as they are, and the log says so.
4. To check that the console reaches your server, set `cloud_host = 192.0.2.10`
   (your server's IPv4 address; a host name does not work) and
   `cloud_time_port = 8080` in the game's `settings.ini`, and switch **Testing**
   on in the game's Settings. When the game goes online, its log then says
   `island time:` and the server's answer. This check needs game version 3.0.0:
   2.0.1a has no **Testing** switch.

## Legal & Safety Notes

- This feature is strictly for **private local-network play** using your own
  legally owned game dumps and your own self-hosted backend.
- Do **not** expose `pkp2nx-cloud-server` with `--insecure-no-auth` or plain HTTP
  ports to the public internet.
- PKP2NX ships zero certificates, keys, Nintendo code, or game data.
