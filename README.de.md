<!-- i18n source: 9889860494c8b554444942f35d4708bf5e3390c13befa4429a9ec1fb87c53ab4 -->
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

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/switch-home-dark.png">
  <img alt="Die PKP2NX-App auf der Switch, mit Kacheln für Picture (Bild), Saves (Spielstände), Extras, Something wrong (Probleme) und This app (diese App)" src="docs/img/switch-home.png">
</picture>

**Neueste Version: [PKP1.4](../../releases/latest)** ·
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

## Neu in PKP1.4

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

Alle Änderungen, Fehlerbehebungen und bekannten Probleme stehen im
[Changelog](CHANGELOG.md#pkp14) (auf Englisch).

### Bekannte Probleme in PKP1.4

- **Frame Generation (Zwischenbilder):** Viele der zusätzlichen Bilder erreichen den Bildschirm
  nie. Bewegungen sind deshalb weniger flüssig, als sie sein sollten. Die Funktion ist weiterhin
  experimentell und standardmäßig aus.
- **Eigene Bildeinstellungen:** Nachdem du **Custom** gewählt hast, zeigt die App vielleicht
  weiterhin **Steady Speed** als aktiv an. Deine Einstellungen sind gespeichert und funktionieren.
  Nur die Anzeige ist falsch.
- **Spielstand-Editor:** Er ist schwer zu finden. Öffne **Saves**, wähle eine Sicherung und dann
  **Edit a Copy of It**. Um mit deinen Änderungen zu spielen, stelle die bearbeitete Kopie wieder
  her.
- **Ladebildschirm:** Die Auswahl Ditto, Light, Dark und Off steht weit unten auf der Seite
  **Extras**, unter **Loading Screen**.
- **Mac:** Der Mac-Download für PKP1.4 ist noch nicht fertig.

### In Arbeit für PKP1.4.1

- **Flüssigere Frame Generation:** Eine Verbesserung wird gerade auf unseren Konsolen getestet.
- **Eigene Bildeinstellungen:** Behoben und funktioniert auf unserer Switch V1.
- **Einfacherer Spielstand-Editor:** Er bekommt einen eigenen Platz unter **Extras** und braucht
  weniger Schritte.
- **Klarere Namen:** **Picture** wird zu **Graphics Settings**, und **This App** wird zu **App
  Settings**.
- **Besseres Hochskalieren:** Wir suchen eine Methode, die weniger Leistung braucht und ein
  saubereres Bild liefert.
- **Maus-Unterstützung:** Wir arbeiten daran, dass du im Spiel eine USB-Maus benutzen kannst,
  während die Konsole im Dock steht.

Die Pläne können sich bis zur Veröffentlichung ändern.

<a id="updating-to-pkp14"></a>
## Update auf PKP1.4

Dein Spielstand, deine Einstellungen und dein fertiges Shader-Paket bleiben erhalten. Sichere deinen
Spielstand trotzdem vorher mit **JKSV** (Homebrew-Menü → JKSV → Pokopia → Back Up).

| Du hast | So geht's |
|---|---|
| **PKP1.3 oder neuer** | Öffne auf der Switch die PKP2NX-App und geh zu **System → Updates**. Öffne auf Mac und Linux die Desktop-App und nimm ihr Update an. **Lade die neue Desktop-App unter Windows** dieses eine Mal von der [Release-Seite](../../releases) herunter: Der Update-Knopf älterer Versionen funktioniert dort nicht. |
| **PKP1.3 oder neuer, und du nutzt Link Play** | Mach den Schritt oben. Wähle dann in der Desktop-App **Prepare Pokopia** (Pokopia vorbereiten) und **Copy and Install** (kopieren und installieren). Öffne auf der Switch die PKP2NX-App und wähle **Install** (installieren). Mach das auf jeder Konsole, mit der du spielst: Eine Konsole mit dem alten Titel kann eine mit dem neuen Titel nicht sehen. |
| **PKP1.2.3 oder älter** | <a id="updating-to-pkp13"></a>Mach zuerst einmal die [Schritte für PKP1.3](https://pkp2nx.com/install#update-13). Sie bauen den Titel neu, damit dein Spielstand über 64 MiB wachsen kann. |
| **Spielversion 2.0.1a** | Aktualisiere die Desktop-App und kopiere das Spiel dann erneut auf die Konsole. Updates auf der Konsole brauchen Spielversion 3.0.0. |
| **Neu bei PKP2NX** | Fang mit dem [Schnellstart](#quick-start) an. |

Nach PKP1.4 findest du Updates unter **This App → Updates**.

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
Öffne die PKP2NX-App im Homebrew-Menü und geh dann zu **This App → Updates** (vor PKP1.4:
**System → Updates**). Sie installiert signierte Updates ohne Computer. Wenn du von PKP1.2.3 oder
älter kommst, brauchst du einmal die Desktop-App: siehe [Update auf PKP1.4](#updating-to-pkp14).

**Muss ich das Shader-Paket für PKP1.4 neu bauen?**
Nein. Dein fertiges Shader-Paket funktioniert weiter. Nur die optionale Einstellung **Lighter
shaders** braucht ein Paket, das mit PKP1.4 gebaut wurde.

**Mein Speichern ist mit "not enough free storage space" gescheitert.**
Das ist die 64-MiB-Grenze aus der Zeit vor PKP1.3 ([#5](../../issues/5)). Sichere mit JKSV und mach
dann die [Schritte für PKP1.3](https://pkp2nx.com/install#update-13).

**Ein Update hat etwas verschlechtert. Wie gehe ich zurück?**
**This App → Updates → Undo Last Update** (letztes Update rückgängig machen) stellt die vorherigen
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
