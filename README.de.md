<!-- i18n source: 3ad0a0e883eeca9bff7334d652aeec227331785895409fccfb1410a126e381b8 -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/badge/release-latest-2ea44f)](../../releases/latest)
[![Downloads](https://img.shields.io/badge/downloads-all%20releases-blue)](../../releases)
[![Star this project](https://img.shields.io/badge/%E2%98%86-star%20this%20project-gold)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> Dies ist eine Übersetzung der Teile der [englischen README](README.md), die sich an Spieler richten. Bei Abweichungen gilt der englische Text. Die technischen Teile (Bauen, Mods, technische Details, Danksagungen, Lizenz) gibt es nur in der [englischen README](README.md).

PKP2NX lässt **Pokopia** nativ auf einer Switch 1 laufen, aus deinem
eigenen Dump des Spiels. Es ist auf der Grundlage von
[Ounce2NX](https://github.com/traumzip/Ounce2NX) von traumzip entstanden,
nur für Pokopia gemacht (3.0.0 und 2.0.1a), und bringt Link Play auf der
Switch 1 (`ldn_mitm`), selbst gehostete Cloud Islands im lokalen Netz, Mods (3.0.0),
einen Spielstand-Editor und Updates direkt auf der Konsole. Auch die Events im
Spiel funktionieren, und die Zeitreise im eigenen Settings-Menü des Spiels (3.0.0) bringt dich
sogar zu vergangenen Events. Du musst das Spiel besitzen und deinen eigenen
Dump mitbringen; es sind keine Spieldaten enthalten.

**Neueste Version: [PKP1.3.2](../../releases/latest)** ·
**Website: [pkp2nx.com](https://pkp2nx.com/)** ·
**[Fehler melden](../../issues)**

Wenn PKP2NX bei dir funktioniert, **gib dem Projekt einen Stern** (der
☆ Star-Knopf oben rechts auf dieser Seite). Das kostet nichts und hilft
anderen Pokopia-Spielern, PKP2NX zu finden.


## Website

| Seite | Was dort steht |
|---|---|
| [Installationsanleitung](https://pkp2nx.com/install) | Schritt für Schritt, und die Downloads jeder Version |
| [Voraussetzungen](https://pkp2nx.com/requirements) | Was du auf der Konsole und am PC brauchst |
| [Funktionen](https://pkp2nx.com/features) | Was PKP2NX hinzufügt, mit Bildern der Einstellungs-App |
| [Pokopia-Spielguide](https://pkp2nx.com/guide) | Ein kostenloser Guide: Fähigkeiten, Lebensräume, Herstellen, Essen, Events |
| [Hilfe und FAQ](https://pkp2nx.com/help) | Antworten auf häufige Fragen und Probleme |
| [Leistung](https://pkp2nx.com/performance) | Alle Messungen, mit Diagrammen und den genutzten Einstellungen |
| [Tests](https://pkp2nx.com/testing) | Tests zum Nachmachen auf deiner Konsole, und wie du sie meldest |


<a id="whats-new-in-pkp131"></a>
## Community

Tritt dem NX2NX1-Discord unter [discord.pkp2nx.com](https://discord.pkp2nx.com) bei: ein Server zum Lernen und Forschen rund um das Portieren von NX2-Spielen (Switch 2) auf die NX1 (Switch 1), vor allem für Ounce2NX-Forks wie diesen. Fehlerberichte, Testergebnisse und Fork-Vorstellungen sind willkommen. Du brauchst deine eigene, legal erworbene Kopie des Spiels. Spieldateien, Schlüssel, Dumps und Piraterie-Anfragen sind dort nicht erlaubt.

### PKP2NX beim Wachsen helfen

- **Tritt dem Discord bei:** Hilfe bei der Installation, Ankündigungen neuer Versionen und andere Spieler zum Reden.
- **Gib dem Projekt einen Stern** auf GitHub (der ☆ Star-Knopf oben rechts auf dieser Seite).
- **Erzähl es einem Freund,** der Pokopia auf einer Switch 1 spielt: schick ihm [pkp2nx.com](https://pkp2nx.com/).
- **Zeig, was du gemacht hast:** ein Screenshot oder Clip deiner Insel unter PKP2NX, im Discord.
- **Schick ein Testergebnis oder einen Fehlerbericht** ([so geht's](https://pkp2nx.com/testing)). Jeder Bericht macht die nächste Version besser.

## Neu in PKP1.3.2

PKP1.3.2 installiert sich auf der Switch (PKP2NX-App, **System → Updates**)
oder mit der Desktop-App, ohne etwas neu zu bauen. Noch auf PKP1.2.3 oder
älter? Mach zuerst einmal die [Schritte für PKP1.3](#updating-to-pkp13) mit der
Desktop-App, damit dein Spielstand wachsen kann.

- **Sprachpakete der Community:** Eine Fan-Übersetzung als RomFS-Mod kann in
  den Ordner `langpack` des Spiels kopiert werden. PKP2NX liefert keine
  Übersetzungen mit. Siehe [docs/language-packs.md](docs/language-packs.md).
- **Mystery Gift aus deinen eigenen Geschenkdateien**, mit Online events an.
  PKP2NX enthält keine Geschenke.
- **Copy to the console prüft zuerst den Dump** und lehnt einen ab, dessen
  Kopie nie fertig wurde ([#2](../../issues/2)).
- **Testing-Tab** ([#4](../../issues/4)): Learn all moves schaltet auch Jump,
  Dive und die Essens-Boosts frei; neue Zeilen **Unlock emotes and photo
  styles** und **Complete the catalog** (Rezepte, Pokédex, Lebensräume,
  Kochen). Sichere vorher deinen Spielstand.
- **Community-Link** zum Discord-Server in beiden Apps.

Nichts davon wurde von den PKP2NX-Entwicklern schon auf einer Konsole
ausprobiert: Spieler testen es. Wenn etwas schiefgeht, schick bitte dein Log.

Vollständige Liste (auf Englisch): [CHANGELOG.md](CHANGELOG.md#pkp132).

<a id="updating-to-pkp13"></a>
## Update auf PKP1.3

Mit PKP1.3 kann dein Spielstand so weit wachsen, wie das Spiel es braucht,
statt bei 64 MiB stehen zu bleiben. Genau das ließ volle Spielstände beim
Speichern scheitern ([#5](../../issues/5)). Die neuen Größen gehören zum
installierten Titel, darum **baue den Titel einmal neu und installiere ihn
erneut**. Dein Spielstand bleibt erhalten. Sichere ihn trotzdem vorher mit
**JKSV**.

| Du nutzt | So geht's |
|---|---|
| **Desktop-App 1.2.3 oder neuer** (Windows, Linux, Mac) | Starte die App und nimm das Update an. Öffne **Games → Pokopia** (**Dump** ab PKP1.4-pre2), baue den **title** (er wird als nicht erledigt angezeigt), drücke **Copy the title only** und installiere dann `/switch/pkp2nx/install/Pokopia.nsp` auf der Switch mit deinem NSP-Installer. |
| **Desktop-App älter als 1.2.3** | Lade die App unter [Releases](../../releases/latest) herunter, starte sie, dann dieselben Schritte. |
| **Nur die Switch** (System → Updates) | Sie meldet, dass dieses Update den PC braucht: mach die Schritte der Desktop-App einmal. Spätere Updates installieren sich wieder auf der Switch. |
| **Kommandozeile** | `git pull`, `make game PROFILE=games/pokopia`, `sdftp.py push-settings` und `push-game games/pokopia`, dann den Titel installieren. |
| **Neu bei PKP2NX** | Nichts extra: der [Schnellstart](#quick-start) baut den Titel bereits mit dem Fix. |


## Neu in PKP1.3

- **Dein Spielstand kann wachsen**, wie das Spiel es braucht (siehe oben), und
  beim Laden und Speichern wird weniger Speicher verwendet.
- **Der Testing-Tab** in den eigenen **Settings** des Spiels bleibt,
  **standardmäßig aus**: schalte **Testing features** ein, um ihn zu sehen.
  Building time skip, Finish crafting now, Auto-stack, Weather, Text speed, Time of day, Faster walking, Complete item list, Learn
  all moves, Max friendship, Unlock emotes and photo styles, Complete the catalog, Longer days und Add an item. Sichere vor der
  Nutzung mit JKSV und schick dein Log
  (`/switch/pkp2nx/games/pokopia/logs/last.log`) mit deinen Berichten.
- **Spielstand-Editor:** Attacken- und Reaktionsräder, Dive und Essens-Boosts,
  und das Freischalten einzelner Katalogeinträge.
- Fehlerbehebungen: Text speed, Faster walking und Longer days werden jetzt
  richtig gebaut und eingeschaltet; ffmpeg-Erkennung auf dem Mac
  ([#3](../../issues/3)); FTP-Kopien brechen nicht mehr bei "File exists" ab.

Vollständige Liste (auf Englisch): [CHANGELOG.md](CHANGELOG.md#pkp13).


### Was du brauchst

- Eine Switch 1 mit Atmosphère, Signatur-Patches und einem NSP-Installer
- Firmware: PKP2NX ist auf 22.5.0 getestet. Auf der einen Konsole, die wir
  mit 19.0.1 ausprobiert haben, startete das Spiel nicht
- Deinen eigenen Dump des Spiels: die Ordner `exefs` und `romfs`, oder eine
  `.nup`-Datei. Nimm wenn möglich Version 3.0.0: Mit 2.0.1a gibt es keine Mods,
  keine zusätzlichen Tabs in den Settings des Spiels und keine Updates auf der
  Konsole
- Die Schlüssel deiner Konsole (`prod.keys`)
- Einen PC mit Windows x64 (Linux unter WSL2 als Ausweichlösung), Linux, oder einen Mac mit Apple-Chip
- Einen Weg, Dateien auf die SD-Karte zu kopieren: eine FTP-App auf der
  Switch, USB oder ein Kartenleser
- ffmpeg, ein kostenloses Programm, mit dem die App Pokopias Videos
  verkleinert: siehe die [Video-Anleitung](docs/movies.md) (etwa 5 Minuten).
  Unter Windows bringen PKP1.2.2 und neuer ihr eigenes ffmpeg mit: dort
  überspringen.


<a id="quick-start"></a>
### Schnellstart

1. Lade die Desktop-App unter [Releases](../../releases/latest) oder in der
   [Installationsanleitung](https://pkp2nx.com/install) herunter:
   `PKP2NX-windows-x86_64.zip` (Windows), `PKP2NX-x86_64.AppImage` (Linux)
   oder `PKP2NX-macos-arm64.zip` (Mac mit Apple-Chip). Starte sie (Hinweise
   für jedes System unten).
2. Wähle unter **Setup** deine Schlüsseldatei.
3. Wähle unter **Console**, wie die SD-Karte erreicht wird (FTP, USB oder ein
   SD-Karten-Ordner), und teste die Verbindung.
4. Öffne unter **Games** (**Dump** ab PKP1.4-pre2) dein Spiel und folge den Schritten: Dump wählen,
   Titel bauen, Shader-Paket und Video-Paket bauen, alles auf die Konsole
   kopieren. Das Video-Paket braucht ffmpeg: die
   **[Video-Anleitung](docs/movies.md)** zeigt, wie du es bekommst (unter
   Windows bringen PKP1.2.2 und neuer ihr eigenes mit).
5. Installiere auf der Switch `/switch/pkp2nx/install/<Name>.nsp` mit deinem
   NSP-Installer (bei einer Einrichtung vor PKP1.2 `/switch/ounce2nx/install/`,
   bis der Ordner umbenannt ist). Starte das Spiel dann vom HOME-Menü.

Die Einstellungen jedes Spiels sind in der App **PKP2NX** im Homebrew-Menü;
ab PKP1.2 installiert dieselbe App auch spätere Updates
(**System → Updates**). Neu bei Custom-Firmware? Lies zuerst die
**[Einsteiger-Anleitung](docs/setup-guide.md)** (auf Englisch). Einen
Spielstand von einem Emulator, einer PC-Version oder einer anderen Konsole
übernehmen: **[Moving your save](docs/save-transfer.md)**. Dateien selbst
kopieren: [docs/usage.md](docs/usage.md#copying-by-hand).
Sprachpakete der Community (Fan-Übersetzungen, nicht von PKP2NX getestet,
nicht enthalten): [docs/language-packs.md](docs/language-packs.md) (auf Englisch).

<details>
<summary><strong>Hinweise für Windows</strong></summary>

1. Lade `PKP2NX-windows-x86_64.zip` unter [Releases](../../releases) herunter
   und entpacke es in einen einfachen Pfad nur mit ASCII-Zeichen (zum Beispiel
   `C:\PKP2NX`, ohne Leerzeichen oder Umlaute im Pfad).
2. Starte `bin\pkp2nx-gui.exe`. Wenn Windows Defender SmartScreen vor einer
   nicht signierten App warnt, klicke auf **Weitere Informationen** -> **Trotzdem ausführen**.
3. Nutze unter **Console** **FTP**, **USB (MTP)** oder einen **SD-Karten-Ordner**.

</details>

<details>
<summary><strong>Windows über WSL2 (Ausweichlösung)</strong></summary>

Wenn die Windows-App Probleme macht, starte stattdessen das Linux-AppImage in
WSL2 mit Ubuntu.

- Das Fenster braucht die OpenGL-Treiber:
  `sudo apt install libgl1-mesa-dri`
- Dateidialoge brauchen zenity: `sudo apt install zenity`. Ohne zenity tippst
  du den Pfad ein. Ein Windows-Pfad wie `D:\switch\prod.keys` geht auch.
- Das Umwandeln der Videos braucht ffmpeg: `sudo apt install ffmpeg` ([Video-Anleitung](docs/movies.md))
- WSL2 bekommt die Hälfte des Arbeitsspeichers deines PCs. Wenn beim Bauen des
  Shader-Pakets der Speicher ausgeht, gib WSL2 in den WSL-Einstellungen mehr
  und starte es mit `wsl --shutdown` neu.
- Lege deinen Dump ins Linux-Dateisystem, zum Beispiel in deinen
  Home-Ordner. Lesen aus `/mnt/c` ist langsam.
- Kopieren über USB ist unter Linux getestet, nicht in WSL2.

</details>

<details>
<summary><strong>Hinweise für Linux</strong></summary>

Mach das AppImage einmal ausführbar und starte es dann:

```bash
chmod +x PKP2NX-x86_64.AppImage
./PKP2NX-x86_64.AppImage
```

</details>

<details>
<summary><strong>Hinweise für macOS (Apple-Chip)</strong></summary>

> Braucht einen Mac mit Apple-Chip (arm64) mit macOS 13 oder neuer. Der
> Mac-Download kann etwas nach den Windows- und Linux-Dateien kommen, wenn
> GitHub keinen Mac-Baurechner frei hat. Bisher hat niemand von einem echten
> Mac berichtet: Berichte sind willkommen.

1. Lade `PKP2NX-macos-arm64.zip` unter [Releases](../../releases) herunter und
   entpacke es (`PKP2NX.app` landet in `~/Downloads` oder `/Applications`).
2. Da die App nur ad-hoc signiert ist, entferne einmal die macOS-Quarantäne im
   Terminal, bevor du sie zum ersten Mal öffnest:

   ```bash
   xattr -cr ~/Downloads/PKP2NX.app
   ```

   *(Wenn du `PKP2NX.app` nach `/Applications` verschoben hast, nimm
   stattdessen `xattr -cr /Applications/PKP2NX.app`.)*
3. Öffne `PKP2NX.app`. Nutze unter **Console** **FTP** oder einen
   **SD-Karten-Ordner** (macOS hat keinen eingebauten MTP-Treiber zum Kopieren
   über USB).

</details>


## FAQ

**Wie aktualisiere ich PKP2NX?**
Öffne die PKP2NX-App im Homebrew-Menü, dann **System → Updates**. Sie
installiert signierte Updates ohne PC. Wenn du von PKP1.1 kommst, installiere
zuerst einmal PKP1.2 mit der Desktop-App. **PKP1.3 ist die Ausnahme:** es
braucht die Desktop-App einmal, um den Titel neu zu bauen
([Update auf PKP1.3](#updating-to-pkp13)).

**Muss ich für PKP1.3 etwas tun?**
Ja, einmal: baue den Titel mit der Desktop-App neu und installiere ihn erneut,
damit dein Spielstand über 64 MiB wachsen kann. Dein Spielstand bleibt
erhalten. Schritte für jede Einrichtung: [Update auf PKP1.3](#updating-to-pkp13).

**Mein Speichern ist mit "not enough free storage space" gescheitert.**
Das ist die 64-MiB-Grenze, die PKP1.3 aufhebt ([#5](../../issues/5)). Sichere
mit JKSV, dann aktualisiere und baue den Titel wie oben neu.

**Ein Update hat etwas verschlechtert. Wie gehe ich zurück?**
**System → Updates → Undo last update** stellt die vorherigen Dateien wieder
her, solange du nicht **Keep this update** gedrückt hast. Wenn die
Einstellungs-App gar nicht startet, öffne die separate App **PKP2NX Rescue**
im Homebrew-Menü.

**Das Spiel zeigt einen schwarzen Bildschirm und geht zurück ins HOME-Menü.**
Ab PKP1.2.1 meldet die Switch, wenn Spieldateien auf der SD-Karte fehlen:
führe **Copy to the console** in der Desktop-App erneut aus. Bleibt der
Bildschirm einfach schwarz, hat die Konsole noch kein Shader-Paket: bau es und
kopiere es.

**Die Uhr des Spiels oder ein Event geht um Stunden falsch.**
Stelle die Zeile **Time zone** im Time-Tab des Mods-Menüs auf die Zeitzone
deiner Konsole (PKP1.2 und neuer, Spielversion 3.0.0).

**Läuft es im Dock? Auf einer OLED?**
Beides ist ungetestet. Getestet ist der Handheld-Modus auf einer Switch V1 und
einer Switch Lite.

**Läuft es auf der Original-Firmware?**
Nein. Das Spiel wird als nicht signiertes NSP installiert, und das braucht
Atmosphère mit Signatur-Patches.

**Wozu brauche ich die Schlüssel meiner Konsole?**
Nur, um den Titel (NSP) auf deinem PC zu packen. Gib deine Schlüssel niemals
weiter.

**Wo bekomme ich das Spiel, Schlüssel oder einen Dump?**
Nicht hier. Nutze nur Dumps von Spielen, die du besitzt, auf einer Konsole,
die dir gehört. Anfragen nach Spieldateien, Schlüsseln oder Dumps werden
geschlossen.

**Was ist PKPal, und funktioniert es mit PKP2NX?**
PKPal ist ein eigenes Projekt aus derselben Hand für Linux, Android,
Windows und macOS. Die beiden arbeiten zusammen: PKPal unterstützt normale
Spielstände aus PKP2NX (sichere deinen Spielstand vorher), und ab PKP1.4-pre1
und PKPal 1.0.0-pre1 könnt ihr euch über Link Play im Heimnetz besuchen.
Getestet zwischen einer Switch V1 und einem Android-Handy, in beide Richtungen,
mit einer Entwicklungsversion. Du brauchst nur das Projekt für das Gerät, auf
dem du spielst. Worauf PKPal basiert, und seine Website:
[PKPal auf der Hilfeseite](https://pkp2nx.com/help#faq-14-pkpal) (auf Englisch).

Weitere Antworten: [Hilfe und FAQ auf der Website](https://pkp2nx.com/help) und
[docs/faq.md](docs/faq.md) (auf Englisch).


## Rechtliches

Nutze nur Dumps von Spielen, die du besitzt, auf einer Konsole, die dir gehört.

PKP2NX enthält keine Spieldateien, Schlüssel, Zertifikate oder Code von
Nintendo. Deine Schlüssel bleiben auf deinem PC und werden nur zum Packen des
Titels genutzt. Was du aus deinem Dump baust (Titel, Shader-Pakete,
Video-Pakete), enthält Spieldaten: gib es nicht weiter.

Die Unterstützung für selbst gehostete Cloud Islands ist ausschließlich für
privates Spielen im lokalen Netz auf Hardware gedacht, die du kontrollierst;
sie verbindet sich nicht mit den offiziellen Online-Diensten von Nintendo und
umgeht keine Konsolensperren. Halte die Nintendo-Server auf dem emuMMC
blockiert (`127.0.0.1 *nintendo*`).

Fragen, wie man an Spiele, Schlüssel oder Dumps kommt, werden geschlossen.

PKP2NX ist ein unabhängiges Projekt. Es ist nicht mit Nintendo, Creatures
Inc., GAME FREAK inc. oder The Pokémon Company verbunden und wird von ihnen
weder unterstützt noch gesponsert. Nintendo Switch ist eine Marke von
Nintendo. Pokémon, Pokopia und andere Spiel- und Firmennamen sind Marken ihrer
jeweiligen Inhaber; sie werden hier nur genannt, um zu sagen, mit welchen
Spielen PKP2NX funktioniert. Die Screenshots zeigen die eigenen
Einstellungsbildschirme von PKP2NX, gezeichnet mit einer Open-Source-Schrift;
sie enthalten keine Grafiken aus dem Spiel.
