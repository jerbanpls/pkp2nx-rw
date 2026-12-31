<!-- i18n source: 4926f71548599d68cd2e4ced3a2234158ed75f6d11dffab963053f8171b04530 -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/badge/release-latest-2ea44f)](../../releases/latest)
[![Downloads](https://img.shields.io/badge/downloads-all%20releases-blue)](../../releases)
[![Star this project](https://img.shields.io/badge/%E2%98%86-star%20this%20project-gold)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> Dies ist eine Übersetzung der Teile der [englischen README](README.md), die sich an Spieler richten. Bei Abweichungen gilt der englische Text. Die technischen Teile (Bauen, Mods, technische Details, Danksagungen, Lizenz) gibt es nur in der [englischen README](README.md).

PKP2NX lässt **Pokopia** nativ auf einer Switch 1 laufen, aus deinem eigenen Dump des Spiels. Es
ist nur für Pokopia gemacht (Spielversionen 3.0.0 und 2.0.1a). Es bringt Link Play im heimischen
WLAN, selbst gehostete Cloud Islands, Mods, Spielstand-Backups, einen Spielstand-Editor und Updates
direkt auf der Konsole. Du musst das Spiel besitzen und deinen eigenen Dump mitbringen. Es sind
keine Spieldaten enthalten.

PKP2NX ist auf der Grundlage von [Ounce2NX](https://github.com/traumzip/Ounce2NX) von traumzip
entstanden und wurde seitdem als eigener Code neu geschrieben.

<p align="center">
  <img alt="PKPal2NX-Logo" src="docs/img/logo.png" width="640">
</p>

**Neueste Version: [PKP1.5](../../releases/latest)** ·
**Website: [pkp2nx.com](https://pkp2nx.com/)** ·
**[Fehler melden](../../issues)**

Wenn PKP2NX bei dir funktioniert, **gib dem Projekt einen Stern** (der
☆ Star-Knopf oben rechts auf dieser Seite). Das kostet nichts und hilft
anderen Pokopia-Spielern, PKP2NX zu finden.

## Die Apps

PKP2NX hat drei Apps. Zum Spielen brauchst du die ersten beiden. Die Handy-App ist optional.

| App | Wo sie läuft | Wofür du sie brauchst |
|---|---|---|
| **Desktop-App** | Windows, Mac oder Linux | Bereitet Pokopia aus deinem eigenen Dump vor, baut das Shader-Paket und kopiert alles auf deine Switch. Sie kann auch Kopien deiner Spielstand-Backups auf deinem Computer aufbewahren. **Fang hier an.** |
| **PKP2NX-App** | Deine Switch | Installiert den Titel des Spiels, ändert die Grafikeinstellungen, sichert und bearbeitet Spielstände, richtet Link Play und Cloud Islands ein und holt Updates. |
| **[Handy-App (Beta)](docs/phone-app.md)** | Android | Baut das Shader-Paket auf deinem Handy, damit dein Computer den längsten Schritt nicht machen muss. Für den Titel des Spiels brauchst du trotzdem einmal einen Computer. |

Mods und Cheats findest du im Menü **Settings** des Spiels, nicht in diesen Apps.

Mehr (auf Englisch): [Desktop-App](docs/gui.md) · [Switch-Einstellungen](docs/settings.md) · [Handy-App](docs/phone-app.md)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/switch-home-dark.png">
  <img alt="Die PKP2NX-App auf der Switch, mit Kacheln für Graphics Settings (Grafikeinstellungen), Saves (Spielstände), Extras, Something Wrong (Probleme) und App Settings (App-Einstellungen)" src="docs/img/switch-home.png">
</picture>

## Website

| Seite | Was dort steht |
|---|---|
| [Installationsanleitung](https://pkp2nx.com/install) | Schritt für Schritt, und die Downloads jeder Version |
| [Voraussetzungen](https://pkp2nx.com/requirements) | Was du auf der Konsole und am PC brauchst |
| [Funktionen](https://pkp2nx.com/features) | Was PKP2NX hinzufügt, mit Bildern beider Apps |
| [Pokopia-Spielguide](https://pkp2nx.com/guide) | Ein kostenloser Guide: Fähigkeiten, Lebensräume, Herstellen, Essen, Events |
| [Hilfe und FAQ](https://pkp2nx.com/help) | Antworten auf häufige Fragen und Probleme |
| [Leistung](https://pkp2nx.com/performance) | Alle Messungen, mit Diagrammen und den genutzten Einstellungen |
| [Tests](https://pkp2nx.com/testing) | Tests zum Nachmachen auf deiner Konsole, und wie du sie meldest |

## Community

Tritt dem NX2NX1-Discord unter [discord.pkp2nx.com](https://discord.pkp2nx.com) bei: ein Server zum Lernen und Forschen rund um das Portieren von NX2-Spielen (Switch 2) auf die NX1 (Switch 1), vor allem für Ounce2NX-Forks wie diesen. Fehlerberichte, Testergebnisse und Fork-Vorstellungen sind willkommen. Du brauchst deine eigene, legal erworbene Kopie des Spiels. Spieldateien, Schlüssel, Dumps und Piraterie-Anfragen sind dort nicht erlaubt.

### PKP2NX beim Wachsen helfen

- **Tritt dem Discord bei:** Hilfe bei der Installation, Ankündigungen neuer Versionen und andere Spieler zum Reden.
- **Gib dem Projekt einen Stern** auf GitHub (der ☆ Star-Knopf oben rechts auf dieser Seite).
- **Erzähl es einem Freund,** der Pokopia auf einer Switch 1 spielt: schick ihm [pkp2nx.com](https://pkp2nx.com/).
- **Zeig, was du gemacht hast:** ein Screenshot oder Clip deiner Insel unter PKP2NX, im Discord.
- **Schick ein Testergebnis oder einen Fehlerbericht** ([so geht's](https://pkp2nx.com/testing)). Jeder Bericht macht die nächste Version besser.

## Neu in PKP1.5

- **Viel kleineres Shader-Paket:** Etwa ein Viertel der Größe, und jeder Shader ist noch darin. Ein volles Paket schrumpfte von 4,15 GB auf 0,97 GB. Neue Pakete sind gleich klein. Hast du ein älteres, verkleinert es die Desktop-App, wenn du das nächste Mal auf deine Switch kopierst. [Mehr dazu (Englisch)](docs/faq.md#can-the-shader-pack-be-smaller).
- **Lighter Shaders kann mehr:** Beleuchtung und fertiges Bild machen dem Grafikchip jetzt weniger Arbeit. Für neue Spieler ist es an. Wenn du schon spielst, bleibt es, wie du es hattest. [Was es macht und warum (Englisch)](docs/settings.md#lighter-shaders).
- **Vanilla Mode (Original-Modus):** Spiele Pokopia so, wie es geliefert wurde: ohne Mods, Cheats und zusätzliche Tabs. Schalte ihn unter **Extras** ein, oder in der Desktop-App unter **Settings → Open Setup**.
- **Shader-Pakete auf deinem Android-Handy (Beta):** Kein Computer für den langen Schritt? Die neue PKP2NX-App für das Handy baut das Paket aus deinem eigenen Dump. Sie hat keinen Internetzugriff und fragt nie nach Konsolenschlüsseln. Für den Titel des Spiels brauchst du trotzdem einmal einen Computer. [So geht es (Englisch)](docs/phone-app.md).
- **Events bis Ende 2027:** Fünf weitere Events aus dem Kalender des Spiels stehen im Tab **Time**. Zuerst kommt im Januar der Hide-and-Sneak Contest.
- **Sicherere Updates unter Windows:** Die App bleibt nicht mehr auf halbem Weg stehen, wenn ein Virenscanner eine Datei festhält.
- **Kleinere Korrekturen:** Kopien über USB melden früher, wenn die Switch nichts annimmt, das Kopieren mit Spielversion 2.0.1a bricht nicht mehr ab, und Extra Memory ist auf Konsolen mit 8 GB sicherer.

### Neue Mods zum Ausprobieren

Alle sind aus. Öffne im Spiel **Settings → Testing**, schalte **Testing Features** ein und dann die Mods, die du möchtest. Sie brauchen Spielversion 3.0.0. [Was jede einzelne macht (Englisch)](docs/settings.md).

| Wofür | Mods |
|---|---|
| **Bauen** | Building Camera, Free Building, Undo Last Block, Look-At Info |
| **Unterwegs** | Auto-Run, Minimap, Resident Finder, Pokedex Teleport, Go Home When Stuck |
| **Überblick** | Daily Checklist, Achievements, What's Missing, Item Finder, Legendary Tracker |
| **Lagern** | Cheaters Chest, Bigger Portal Pod, Bigger Stacks |
| **Bilder und Farben** | Free Photo Camera, Hide Screen Info, Camera Distance, Color Presets, Colorblind Assist |
| **Spaß** | Play as a Resident, Resident Battle, Your Own Music |
| **Cheats** | Free Crafting, Gathering Boost, Longer Food Power-Ups |

**Bigger Stacks:** Schalte es aus und prüfe, dass kein Stapel über 99 liegt, bevor du Link Play nutzt oder den Spielstand ohne PKP2NX verwendest. Das Spiel selbst kürzt größere Stapel auf 99.

<details>
<summary><b>Neu in PKP1.4.1 bis PKP1.4.4</b></summary>

#### PKP1.4.4

- **Updates der Desktop-App unter Windows:** Der Knopf **Update Now** funktioniert ab dieser
  Version. Deine jetzige App kann ihn noch nicht nutzen: [Lade die neue](#updating-to-pkp144) noch
  einmal selbst herunter.
- **Frame-Generation-Dateien auf der Switch:** Die PKP2NX-App kann sie jetzt auch selbst erstellen,
  ohne Programm am Computer. Du brauchst weiterhin die Lossless.dll aus deinem eigenen Lossless
  Scaling. [Anleitung (Englisch)](docs/settings.md#experimental-frame-generation-lsfg).
- **Fehler beim Schließen der App:** Wenn du die PKP2NX-App über ihr eigenes Symbol im HOME-Menü
  geöffnet hast, erschien beim Schließen manchmal ein Fehler. Das ist behoben.
- **Zielen mit der USB-Maus:** Der markierte Block lag neben dem Mauszeiger. Jetzt sollte er
  darunter liegen.

#### PKP1.4.3

- **Link Play mit einem Knopf:** Öffne auf der Switch die PKP2NX-App, geh zu **Extras → Link Play
  Support**, wähle **Install** (installieren) und starte die Konsole neu. Das Programm, das Link Play
  braucht, **ldn_mitm** von spacemeowx2, ist jetzt in PKP2NX enthalten.
- **Einfache Einrichtung für Cloud Islands:** Wenn du einen eigenen Insel-Server betreibst, geh zu
  **Extras → Cloud Islands → Your Island Server** und wähle **Find It for Me** (für mich suchen). Du
  musst keine Dateien kopieren und die Konsole nicht neu starten.
- **Klareres Bild bei niedriger 3D Resolution (3D-Auflösung):** Böden und Wände behalten mehr Details,
  wenn das Spiel kleiner als 1280x720 gezeichnet wird.
- **Für neue Spieler sind alle Mods zuerst aus:** Wähle deine Mods im Spiel unter **Settings → Mods**.
  Wenn du schon spielst, bleiben deine Mods, wie sie sind.
- **Box Tabs funktioniert jetzt:** Dieser Mod gibt Lagerkisten zusätzliche Seiten. Vorher ging er nie an.

#### PKP1.4.1

- **Flüssigere Frame Generation (Zwischenbilder):** Fast jedes zusätzliche Bild erreicht jetzt den
  Bildschirm. In unserem Test auf einer Switch V1 ging vorher die Hälfte davon verloren. Die Funktion
  ist weiterhin experimentell und standardmäßig aus.
- **Besseres Hochskalieren (Upscaling):** Zwei neue Optionen lassen eine niedrigere **3D Resolution**
  (3D-Auflösung) klarer aussehen: **SGSR 1** mit den schärfsten Kanten und **Catmull-Rom**.
  **Bilinear + Sharpening** schärft das Bild jetzt wirklich.
  [Geschwindigkeit und wie du sie bekommst](docs/settings.md#upscaling) (auf Englisch).
- **Vollständiger Spielstand-Editor:** **PokoHexNX (Beta)** (meinen Spielstand bearbeiten) findest du
  jetzt unter **Extras** und **Saves**. Ändere Tasche, Bewohner, Attacken, Verbesserungen und
  Sammlung. Jede Änderung lässt sich rückgängig machen. Der Editor sichert zuerst deinen Spielstand
  und kann deine Änderungen für dich ins Spiel übernehmen.
- **Klarere Namen:** **Picture** heißt jetzt **Graphics Settings**, **This App** heißt **App
  Settings**, **Steady Speed** heißt **Prioritize Performance** (Leistung bevorzugen), und **Always
  Sharp** heißt **Prioritize Graphics** (Grafik bevorzugen).
- **USB-Maus (experimentell):** Benutze eine USB-Maus als Zeiger im Spiel, während die Konsole im
  Dock steht. Nimm vorher beide Joy-Con von der Konsole ab.
- **Custom bleibt ausgewählt:** Die App zeigt keine andere Option mehr an, nachdem du **Custom**
  gewählt hast.
- **Drei Fehler im Spiel behoben:** Am Kochtopf der Schneeflocken-Party kannst du sofort kochen, du
  kannst Professor Tangoloss Accessoires wieder abnehmen, und die Foto-Aufgabe mit 100.000 Punkten zeigt auf Englisch die richtige Zahl.

</details>

<details>
<summary><b>Neu in PKP1.4</b></summary>

- **Neu geschrieben für Pokopia:** Der Code, der als Ounce2NX begann, ist jetzt unser eigener,
  gemacht für dieses eine Spiel. Dabei wurden viele versteckte Fehler behoben.
- **Neues Aussehen:** Beide Apps haben ein neues Design mit hellem und dunklem Modus. Die erste
  Seite der Desktop-App zeigt immer deinen nächsten Schritt.
- **Seite Saves (Spielstände):** Sichere Spielstände auf deiner Switch, stelle sie wieder her oder
  lösche sie, ohne eine andere App.
- **Eingebauter Installer:** Die PKP2NX-App installiert den Titel, den deine Desktop-App erstellt
  hat. Du brauchst also keinen separaten Installer mehr.
- **Mitnutzung des 4. CPU-Kerns (optional):** Etwa 5 % mehr Bilder pro Sekunde auf unserer Switch
  Lite und Switch V1, beide übertaktet auf CPU 1224 MHz und GPU 845 MHz. Standardmäßig aus.
- **Lighter Shaders (leichtere Shader, optional):** Weniger Arbeit für den Grafikchip, wenn
  Schatten ausgeschaltet sind. Standardmäßig aus.
  [Was es macht und warum](docs/settings.md#lighter-shaders) (auf Englisch).
- **Schnellerer Start und schnelleres Bauen der Shader:** Eine Switch Lite erreichte den
  Titelbildschirm in etwa 74 statt 112 Sekunden. Das Bauen der Shader dauerte auf einem kleinen
  Windows-Laptop etwa 40 % weniger lang.
- **Ladebildschirm und Titel überspringen:** Wähle ein Bild für den Start, oder geh direkt zu
  deinem Spielstand.

</details>

Alle Änderungen, Fehlerbehebungen und bekannten Probleme stehen im
[Changelog](CHANGELOG.md#pkp15) (auf Englisch).

### Bekannte Probleme in PKP1.5

- **Update von PKP1.4.4 unter Windows:** PKP1.4.4 hat noch das alte Update-Programm. Meldet es „the app did not close“, wähle noch einmal **Update Now**. Hält ein Virenscanner eine Datei fest, kann das Update auf halbem Weg stehen bleiben. [Lade dann die neue App herunter](../../releases/latest) und entpacke sie über den Ordner der App.
- **Kleineres Shader-Paket:** Deine Switch behält das große Paket vielleicht bis zu deinem nächsten Update. Solange **PKP2NX Rescue** eine Version vor PKP1.5 zurückholen kann, braucht diese Version es.
- **Neue Mods:** Sie sind neu, also sichere zuerst deinen Spielstand. Sag uns bitte, was nicht funktioniert.
- **Spielversion 3.0.1:** Wird noch nicht unterstützt. Bleib vorerst bei 3.0.0.

### In Arbeit

- **Spielversion 3.0.1:** Wir bereiten PKP2NX darauf vor.
- **Leistung:** Wir arbeiten an einer höheren Bildrate in belebten Städten.

Die Pläne können sich bis zur Veröffentlichung ändern.

<a id="updating-to-pkp15"></a><a id="updating-to-pkp144"></a><a id="updating-to-pkp143"></a><a id="updating-to-pkp142"></a><a id="updating-to-pkp141"></a>
## Update auf PKP1.5

Dein Spielstand, deine Einstellungen und deine Shader bleiben erhalten. Sichere zuerst deinen Spielstand: Geh in der PKP2NX-App zu **Saves → Back Up Now**.

| Du hast | So geht's |
|---|---|
| **PKP1.4.4** | Öffne auf der Switch die PKP2NX-App und geh zu **App Settings → Updates → Check for Update**. Sind Updates aus, wähle zuerst **Turn Updates On / Off**. Öffne die App nach dem Update einmal. Öffne am Computer die Desktop-App und nimm ihr Update an. |
| **PKP1.4.1 bis PKP1.4.3** | Genauso. **Lade unter Windows die neue Desktop-App** von der [Release-Seite](../../releases) herunter und entpacke sie in einen neuen Ordner. Der Knopf **Update Now** funktioniert unter Windows ab PKP1.4.4. |
| **PKP1.4** | Öffne auf der Switch die PKP2NX-App und geh zu **This App → Updates**. Sind Updates aus, wähle zuerst **Turn Updates On / Off**. Wähle dann **Check for Update**. Öffne auf Mac und Linux die Desktop-App und nimm ihr Update an. **Lade unter Windows die neue Desktop-App** von der [Release-Seite](../../releases) herunter und entpacke sie in einen neuen Ordner. Der Knopf **Update Now** funktioniert unter Windows ab PKP1.4.4. |
| **PKP1.3 bis PKP1.3.2** | Öffne auf der Switch die PKP2NX-App und geh zu **System → Updates**. Sind Updates aus, wähle zuerst **Turn Updates On / Off**. Wähle dann **Check for Update**. Öffne auf Mac und Linux die Desktop-App und nimm ihr Update an. **Lade unter Windows die neue Desktop-App** von der [Release-Seite](../../releases) herunter und entpacke sie in einen neuen Ordner. Der Knopf **Update Now** funktioniert unter Windows ab PKP1.4.4. |
| **PKP1.3 bis PKP1.3.2, und du nutzt Link Play** | Mach den Schritt oben. Wähle dann in der Desktop-App **Prepare Pokopia** (Pokopia vorbereiten) und **Copy and Install** (kopieren und installieren). Öffne auf der Switch die PKP2NX-App und wähle **Install** (installieren). Mach das auf jeder Konsole, mit der du spielst: Eine Konsole mit dem alten Titel kann eine mit dem neuen Titel nicht sehen. |
| **PKP1.2.3 oder älter** | <a id="updating-to-pkp13"></a>Mach zuerst einmal die [Schritte für PKP1.3](https://pkp2nx.com/install#update-13). Sie bauen den Titel neu, damit dein Spielstand über 64 MiB wachsen kann. |
| **Spielversion 2.0.1a** | Aktualisiere die Desktop-App und kopiere das Spiel dann erneut auf die Konsole. Updates auf der Konsole brauchen Spielversion 3.0.0. |
| **Danach, für das kleinere Paket** | Starte das Spiel einmal auf deiner Switch. Wähle dann in der Desktop-App **Copy and Install**. |
| **Danach, für alles aus Lighter Shaders** | Wähle in der Desktop-App **See Every Step → Shader Pack → Build Again** und dann **Copy and Install**. Mit einem Paket von PKP1.4 oder neuer dauert das Minuten, mit einem älteren länger. |
| **Neu bei PKP2NX** | Fang mit dem [Schnellstart](#quick-start) an. |

Diese Seite heißt in der App ab PKP1.4.1 **App Settings**, in PKP1.4 **This App** und davor
**System**.

### Was du brauchst

- Eine Switch 1 mit Atmosphère und Signatur-Patches
- Firmware 22.5.0, die Version, auf der PKP2NX getestet ist. Auf der einen Konsole, die wir mit
  19.0.1 ausprobiert haben, startete das Spiel nicht
- Deinen eigenen Dump des Spiels: die Ordner `exefs` und `romfs`, oder eine `.nup`-Datei. Nimm wenn
  möglich Version 3.0.0. Mods, zusätzliche Tabs in den Settings und Updates auf der Konsole
  funktionieren mit 2.0.1a nicht
- Die Schlüssel deiner Konsole (`prod.keys`). Sie bleiben auf deinem Computer
- Einen Computer mit Windows (64-Bit) oder Linux, oder einen Mac mit Apple-Chip
- Einen Weg, Dateien auf die SD-Karte zu kopieren: eine FTP-App auf der Switch, ein USB-Kabel oder
  ein Kartenleser
- Unter Linux und auf dem Mac: ffmpeg, ein kostenloses Programm, das die Videos des Spiels
  verkleinert ([Video-Anleitung](docs/movies.md)). In der Windows-App ist es enthalten

Einen separaten NSP-Installer brauchst du nicht.

<a id="quick-start"></a>
### Schnellstart

1. **Hol dir die Desktop-App** unter [Releases](../../releases/latest) oder in der
   [Installationsanleitung](https://pkp2nx.com/install): `PKP2NX-windows-x86_64.zip` (Windows),
   `PKP2NX-x86_64.AppImage` (Linux) oder `PKP2NX-macos-arm64.zip` (Mac mit Apple-Chip). Hinweise
   für jedes System stehen unten.
2. **Wähle deine Schlüsseldatei:** Geh zu **Settings → Open Setup** (Einstellungen → Einrichtung
   öffnen).
3. **Verbinde deine Switch:** Öffne **Connection** (Verbindung), wähle WLAN (FTP), ein USB-Kabel
   oder einen SD-Karten-Ordner und dann **Test the Connection** (Verbindung testen).
4. **Füge deinen Dump hinzu:** Wähle auf der ersten Seite **Choose the Folder** (Ordner wählen).

   **Willst du das Shader-Paket auf deinem Android-Handy bauen?** Wähle nicht **Prepare Pokopia**. Folge
   stattdessen der [Anleitung zur Handy-App (Englisch)](docs/phone-app.md).

5. **Bereite das Spiel vor:** Wähle **Prepare Pokopia**. Das erstellt den Titel, das Shader-Paket
   und das Video-Paket. Beim ersten Mal kann das Stunden dauern. Du kannst anhalten und später
   weitermachen.
6. **Kopiere es:** Wähle **Copy and Install**.
7. **Installiere es:** Öffne auf deiner Switch die PKP2NX-App im Homebrew-Menü und wähle
   **Install**. Starte Pokopia dann vom HOME-Menü.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/pc-home-dark.png">
  <img alt="Die erste Seite der Desktop-App. Die große Kachel zeigt den nächsten Schritt, darunter stehen die vier Schritte" src="docs/img/pc-home.png">
</picture>

Neu bei Custom-Firmware? Lies zuerst die **[Einsteiger-Anleitung](docs/setup-guide.md)** (auf
Englisch). Du willst einen Spielstand von einem Emulator, einer PC-Version oder einer anderen
Konsole übernehmen? Siehe **[Moving Your Save](docs/save-transfer.md)** (auf Englisch). Wenn du die
Dateien selbst kopieren willst, siehe [docs/usage.md](docs/usage.md#copying-by-hand) (auf Englisch).

<details>
<summary><strong>Hinweise für Windows</strong></summary>

1. Lade `PKP2NX-windows-x86_64.zip` unter [Releases](../../releases) herunter
   und entpacke es in einen einfachen Pfad nur mit ASCII-Zeichen (zum Beispiel
   `C:\PKP2NX`, ohne Leerzeichen oder Umlaute im Pfad).
2. Starte `bin\pkp2nx-gui.exe`. Wenn Windows Defender SmartScreen vor einer
   nicht signierten App warnt, klicke auf **Weitere Informationen** -> **Trotzdem ausführen**.
3. Nutze unter **Connection** **Wi-Fi (FTP)** (WLAN), ein **USB Cable** (USB-Kabel) oder einen
   **SD Card Folder** (SD-Karten-Ordner).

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
3. Öffne `PKP2NX.app`. Nutze unter **Connection** **Wi-Fi (FTP)** (WLAN) oder einen
   **SD Card Folder** (SD-Karten-Ordner). macOS hat keinen eingebauten MTP-Treiber zum Kopieren
   über USB.

</details>

## FAQ

**Wie aktualisiere ich PKP2NX?**
Öffne die PKP2NX-App im Homebrew-Menü und geh dann zu **App Settings → Updates** (in PKP1.4: **This
App**, davor: **System**). Sie installiert signierte Updates ohne Computer. Wenn du von PKP1.2.3 oder
älter kommst, brauchst du einmal die Desktop-App: siehe
[Update auf PKP1.5](#updating-to-pkp15).

<a id="rebuild-141"></a>**Muss ich das Shader-Paket für PKP1.5 neu bauen?**
Nein. Aber für alles aus **Lighter Shaders** füge die neuen Shader einmal hinzu: Öffne in der Desktop-App **See Every Step → Shader Pack** und wähle **Build Again** (neu bauen), geh dann zurück zur ersten Seite und wähle **Copy and Install**. Ist dein Paket aus PKP1.4 oder neuer, dauert das Minuten. Bei einem älteren Paket dauert es länger. Hast du es zuletzt vor PKP1.4.1 gebaut, bringt das auch **SGSR 1** und **Catmull-Rom**, und **Bilinear + Sharpening**, die Voreinstellung, schärft das Bild unter 1280x720 dann wirklich.

**Mein Speichern ist mit "not enough free storage space" gescheitert.**
Das ist die 64-MiB-Grenze aus der Zeit vor PKP1.3 ([#5](../../issues/5)). Sichere mit JKSV und mach
dann die [Schritte für PKP1.3](https://pkp2nx.com/install#update-13).

**Ein Update hat etwas verschlechtert. Wie gehe ich zurück?**
**App Settings → Updates → Undo Last Update** (letztes Update rückgängig machen) stellt die vorherigen
Dateien wieder her, bis du **Keep This Update** (dieses Update behalten) wählst. Wenn die App gar
nicht startet, öffne die separate App **PKP2NX Rescue** im Homebrew-Menü.

**Das Spiel zeigt einen schwarzen Bildschirm und geht zurück ins HOME-Menü.**
Die Switch meldet, wenn Spieldateien auf der SD-Karte fehlen: Wähle in der Desktop-App noch einmal
**Copy and Install**. Bleibt der Bildschirm einfach schwarz, hat die Konsole noch kein
Shader-Paket: Wähle **Prepare Pokopia** und kopiere dann erneut.

**Die Uhr des Spiels oder ein Event geht um Stunden falsch.**
Stelle die Zeile **Time zone** im Time-Tab des Mods-Menüs auf die Zeitzone
deiner Konsole (Spielversion 3.0.0).

**Läuft es im Dock? Auf einer OLED?**
Im Dock: ja. OLED: Sie hat denselben Chip und
Speicher wie die Switch V2 und sollte gleich laufen; ausprobiert haben wir es noch
nicht. Wir testen auf Switch V1, V2 und Lite.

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
