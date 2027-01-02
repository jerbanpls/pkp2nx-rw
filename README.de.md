<!-- i18n source: f6899ace70f65ee94db935d28c67dba46f5e5c7f872a9b0d2dfc8295c9345c7e -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/github/v/release/jerbanpls/pkp2nx-rw?display_name=release&label=release&color=2ea44f)](../../releases/latest)
[![Total downloads](https://img.shields.io/github/downloads/jerbanpls/pkp2nx-rw/total?label=total%20downloads&color=blue)](../../releases)
[![Star this project](https://img.shields.io/github/stars/jerbanpls/pkp2nx-rw?label=%E2%98%86%20stars&color=gold&style=flat)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> Dies ist eine Übersetzung der Teile der [englischen README](README.md), die sich an Spieler richten. Bei Abweichungen gilt der englische Text. Die technischen Teile (Bauen, Mods, technische Details, Danksagungen, Lizenz) gibt es nur in der [englischen README](README.md).

**Spiele Pokopia auf deiner Switch 1, aus deiner eigenen Kopie des Spiels.** PKP2NX ist kostenlos, Open Source und nur für dieses eine Spiel gemacht. Du musst das Spiel besitzen und deinen eigenen Dump mitbringen. Es sind keine Spieldaten enthalten.

**Download: [PKP1.5](../../releases/latest)** · **[Schnellstart](#quick-start)** ·
**[Hilfe auf Discord](https://discord.pkp2nx.com)** · **[pkp2nx.com](https://pkp2nx.com/)**

<p align="center">
  <img alt="PKPal2NX-Logo" src="docs/img/logo.png" width="640">
</p>

**Auf dieser Seite:** [Warum PKP2NX](#why-pkp2nx) · [Erste Schritte](#getting-started) · [Die Apps](#the-apps) · [Neuigkeiten](#whats-new-in-pkp15) · [Update](#updating-to-pkp15) · [Leistung](#performance) · [Hilfe und Anleitungen](#help-and-guides) · [FAQ](#faq)

<a id="why-pkp2nx"></a>
## Warum PKP2NX

Die ganze Arbeit an PKP2NX fließt in Pokopia auf der Switch 1. Das hast du davon.

| | Was du bekommst |
|---|---|
| **Läuft auf der Konsole** | Das Spiel läuft auf deiner Switch 1 selbst und startet aus dem HOME-Menü. Nichts wird gestreamt. |
| **Mods in den Einstellungen des Spiels** | Eine Minikarte, eine Baukamera, Spielen als Bewohner und mehr als 20 weitere. Sie sind aus, bis du sie einschaltest, und der **Vanilla Mode** lässt das Spiel genau so, wie es geliefert wurde. |
| **Zu Hause zusammen spielen** | Link Play über dein WLAN zu Hause und Cloud Islands auf deinem eigenen Server. Beides richtest du in der PKP2NX-App auf deiner Switch ein. |
| **Sorgsam mit deinem Spielstand** | Sichern und wiederherstellen auf der Konsole. Der Spielstand-Editor (Beta) macht zuerst ein Backup und kann jede Änderung rückgängig machen. |
| **Updates, die du zurücknehmen kannst** | Signierte Updates direkt auf der Konsole. **Undo Last Update** und die separate Rescue-App bringen die alte Version zurück. |
| **Privat von Anfang an** | Kein Konto und kein Tracking. [Was wann ins Internet geht (Englisch)](PRIVACY.md). |
| **Offen über das Tempo** | Wir veröffentlichen unsere Messungen samt Konsole, Taktraten und Einstellungen, [gute wie schlechte (Englisch)](docs/performance.md). |
| **Auf echten Konsolen getestet** | Eine Switch V1, eine Switch V2 und eine Switch Lite. [Was wir nicht getestet haben (Englisch)](docs/known-limits.md). |

<a id="getting-started"></a>
## Erste Schritte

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
   `PKP2NX-x86_64.AppImage` (Linux) oder `PKP2NX-macos-arm64.zip` (Mac mit Apple-Chip).
   Siehe die [Hinweise für dein System](docs/computer-notes.md) (Englisch).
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

<a id="the-apps"></a>
## Die Apps

Zum Spielen brauchst du die ersten beiden. Die Handy-App ist optional. Mods und Cheats findest du im Menü **Settings** des Spiels, nicht in diesen Apps.

| App | Wo sie läuft | Wofür du sie brauchst |
|---|---|---|
| **Desktop-App** | Windows, Mac oder Linux | Bereitet Pokopia aus deinem eigenen Dump vor, baut das Shader-Paket und kopiert alles auf deine Switch. Sie kann auch Kopien deiner Spielstand-Backups auf deinem Computer aufbewahren. **Fang hier an.** |
| **PKP2NX-App** | Deine Switch | Installiert den Titel des Spiels, ändert die Grafikeinstellungen, sichert und bearbeitet Spielstände, richtet Link Play und Cloud Islands ein und holt Updates. |
| **[Handy-App (Beta)](docs/phone-app.md)** | Android | Baut das Shader-Paket auf deinem Handy, damit dein Computer den längsten Schritt nicht machen muss. Für den Titel des Spiels brauchst du trotzdem einmal einen Computer. |

<details>
<summary><strong>Bilder aller drei Apps ansehen</strong></summary>

Die Bilder der Switch- und der Desktop-App stammen von den Apps auf einem Computer mit einer Test-SD-Karte, nicht von einer Konsole. Die Bilder der Handy-App stammen von einem echten Android-Handy.

| Wie das Spiel läuft | Bildeinstellungen |
|---|---|
| ![Drei Möglichkeiten, wie das Spiel läuft: Prioritize Performance, Prioritize Graphics und Custom](docs/img/switch-run.png) | ![Bildeinstellungen: 3D-Auflösung, Hochskalierung, FPS-Grenze und dynamische Auflösung, jeweils mit einem kurzen Hinweis](docs/img/switch-picture.png) |

| Spielstände auf der Switch | Spielstände auf dem Computer |
|---|---|
| ![Die Seite Saves auf der Switch: Back up now und eine Liste mit drei Backups](docs/img/switch-saves.png) | ![Die Seite Saves der Desktop-App: Backups auf den Computer oder zurück auf die Switch kopieren](docs/img/pc-saves.png) |

**Die Handy-App, Schritt für Schritt** ([Anleitung auf Englisch](docs/phone-app.md)):

| Deinen Dump wählen | Das Paket bauen | Auf der SD-Karte speichern | Später neue Shader hinzufügen |
|---|---|---|---|
| ![Die erste Seite der Handy-App: was du brauchst, und der Knopf zum Auswählen des Ordners mit deinem Dump](docs/img/phone-start.png) | ![Die Handy-App beim Bauen des Shader-Pakets, mit dem Fortschritt und einem Stop-Knopf](docs/img/phone-build.png) | ![Die Handy-App mit einem fertigen Paket, das auf der SD-Karte gespeichert wurde](docs/img/phone-save.png) | ![Die Handy-App bietet an, einem fertigen Paket neue Shader hinzuzufügen](docs/img/phone-add.png) |

| Leichtere Shader und Schatten | 4. CPU-Kern |
|---|---|
| ![Lighter Shaders, Texturdetails und Schatteneinstellungen](docs/img/switch-more.png) | ![RAM-Komprimierung und 4. CPU-Kern](docs/img/switch-cpu.png) |

| Experimentell (standardmäßig aus) | Stimmt etwas nicht? |
|---|---|
| ![Experimentelle Einstellungen, Frame generation ist ausgewählt](docs/img/switch-exp.png) | ![Die Hilfeseite: letzter Start, was gerade läuft, und Zurücksetzen](docs/img/switch-wrong.png) |

| Das Spiel vorbereiten | Auf die Switch kopieren |
|---|---|
| ![Die Desktop-App beim Bauen des Shader-Pakets](docs/img/pc-prepare.png) | ![Die Desktop-App, bereit zum Kopieren des Spiels](docs/img/pc-copy.png) |

</details>

<a id="whats-new-in-pkp15"></a>
## Neu in PKP1.5

- **Viel kleineres Shader-Paket:** Ein volles Paket schrumpfte von 4,15 GB auf 0,97 GB, und jeder Shader ist noch darin. [Mehr dazu (Englisch)](docs/faq.md#can-the-shader-pack-be-smaller).
- **Lighter Shaders kann mehr:** Weniger Arbeit für den Grafikchip. Für neue Spieler ist es an. Wenn du schon spielst, bleibt es, wie du es hattest. [Was es macht (Englisch)](docs/settings.md#lighter-shaders).
- **Neue Mods zum Ausprobieren:** Bauen, Fortbewegung, Lagern, Fotos und mehr, in der Liste unten.
- **Vanilla Mode (Original-Modus):** Spiele Pokopia so, wie es geliefert wurde. Schalte ihn unter **Extras** ein, oder in der Desktop-App unter **Settings → Open Setup**.
- **Shader-Pakete auf deinem Android-Handy (Beta):** Die [Handy-App (Englisch)](docs/phone-app.md) baut das Paket aus deinem eigenen Dump.
- **Events bis Ende 2027:** Fünf weitere Events aus dem Kalender des Spiels stehen im Tab **Time**.

<details>
<summary><strong>Alle neuen Mods, und wie du sie einschaltest</strong></summary>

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

</details>

Jede Änderung und alles aus älteren Versionen steht im [Changelog](CHANGELOG.md#pkp15) (Englisch).

### Bekannte Probleme in PKP1.5

- **Update von PKP1.4.4 unter Windows:** PKP1.4.4 hat noch das alte Update-Programm. Meldet es „the app did not close“, wähle noch einmal **Update Now**. Hält ein Virenscanner eine Datei fest, kann das Update auf halbem Weg stehen bleiben. [Lade dann die neue App herunter](../../releases/latest) und entpacke sie über den Ordner der App.
- **Kleineres Shader-Paket:** Deine Switch behält das große Paket vielleicht bis zu deinem nächsten Update. Solange **PKP2NX Rescue** eine Version vor PKP1.5 zurückholen kann, braucht diese Version es.
- **Neue Mods:** Sie sind neu, also sichere zuerst deinen Spielstand. Sag uns bitte, was nicht funktioniert.
- **Spielversion 3.0.1:** Wird noch nicht unterstützt. Bleib vorerst bei 3.0.0.

**In Arbeit:** Unterstützung für Spielversion 3.0.1 und eine höhere Bildrate in belebten Städten. Pläne können sich vor der Veröffentlichung ändern.

<a id="updating-to-pkp15"></a><a id="updating-to-pkp144"></a><a id="updating-to-pkp143"></a><a id="updating-to-pkp142"></a><a id="updating-to-pkp141"></a>
## Update auf PKP1.5

Dein Spielstand, deine Einstellungen und deine Shader bleiben erhalten.

1. **Sichere deinen Spielstand:** Geh in der PKP2NX-App auf deiner Switch zu **Saves → Back Up Now**.
2. **Aktualisiere die Switch:** Geh zu **App Settings → Updates → Check for Update**. Sind Updates aus, wähle zuerst **Turn Updates On / Off**. Öffne die App nach dem Update einmal.
3. **Aktualisiere den Computer:** Öffne die Desktop-App und nimm ihr Update an.
4. **Hol dir das kleinere Paket:** Starte das Spiel einmal. Wähle dann in der Desktop-App **Copy and Install**.

<details>
<summary><strong>Du kommst von PKP1.4.3 oder älter, oder von Spielversion 2.0.1a</strong></summary>

| Du hast | So geht's |
|---|---|
| **PKP1.4.1 bis PKP1.4.3** | Genauso. **Lade unter Windows die neue Desktop-App** von der [Release-Seite](../../releases) herunter und entpacke sie in einen neuen Ordner. Der Knopf **Update Now** funktioniert unter Windows ab PKP1.4.4. |
| **PKP1.4** | Öffne auf der Switch die PKP2NX-App und geh zu **This App → Updates**. Sind Updates aus, wähle zuerst **Turn Updates On / Off**. Wähle dann **Check for Update**. Öffne auf Mac und Linux die Desktop-App und nimm ihr Update an. **Lade unter Windows die neue Desktop-App** von der [Release-Seite](../../releases) herunter und entpacke sie in einen neuen Ordner. Der Knopf **Update Now** funktioniert unter Windows ab PKP1.4.4. |
| **PKP1.3 bis PKP1.3.2** | Öffne auf der Switch die PKP2NX-App und geh zu **System → Updates**. Sind Updates aus, wähle zuerst **Turn Updates On / Off**. Wähle dann **Check for Update**. Öffne auf Mac und Linux die Desktop-App und nimm ihr Update an. **Lade unter Windows die neue Desktop-App** von der [Release-Seite](../../releases) herunter und entpacke sie in einen neuen Ordner. Der Knopf **Update Now** funktioniert unter Windows ab PKP1.4.4. |
| **PKP1.3 bis PKP1.3.2, und du nutzt Link Play** | Mach den Schritt oben. Wähle dann in der Desktop-App **Prepare Pokopia** (Pokopia vorbereiten) und **Copy and Install** (kopieren und installieren). Öffne auf der Switch die PKP2NX-App und wähle **Install** (installieren). Mach das auf jeder Konsole, mit der du spielst: Eine Konsole mit dem alten Titel kann eine mit dem neuen Titel nicht sehen. |
| **PKP1.2.3 oder älter** | <a id="updating-to-pkp13"></a>Mach zuerst einmal die [Schritte für PKP1.3](https://pkp2nx.com/install#update-13). Sie bauen den Titel neu, damit dein Spielstand über 64 MiB wachsen kann. |
| **Spielversion 2.0.1a** | Aktualisiere die Desktop-App und kopiere das Spiel dann erneut auf die Konsole. Updates auf der Konsole brauchen Spielversion 3.0.0. |
| **Danach, für alles aus Lighter Shaders** | Wähle in der Desktop-App **See Every Step → Shader Pack → Build Again** und dann **Copy and Install**. Mit einem Paket von PKP1.4 oder neuer dauert das Minuten, mit einem älteren länger. |

Diese Seite heißt in der App ab PKP1.4.1 **App Settings**, in PKP1.4 **This App** und davor
**System**.

</details>

<a id="performance"></a>
## Leistung

Gemessen auf unseren eigenen Konsolen, im Handheld-Modus, mit Pokopia 3.0.0. Deine Werte hängen von deinen Einstellungen, deinen Taktraten und dem Ort im Spiel ab.

**Neu in PKP1.5**

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-15-pack-dark.svg">
  <img alt="Größe eines vollen Shader-Pakets: 4,15 GB vor PKP1.5 und 0,97 GB in PKP1.5" src="docs/img/perf-15-pack-light.svg">
</picture>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-15-lighter-dark.svg">
  <img alt="Grafikzeit pro Bild auf einer Switch V2 mit Lighter Shaders: 41,8 ms mit ausgeschalteter und 34,5 ms mit eingeschalteter Einstellung" src="docs/img/perf-15-lighter-light.svg">
</picture>

Weniger Grafikzeit bedeutet nicht immer mehr Bilder. Wo der Prozessor die Grenze ist, bleibt die Bildrate gleich.

**3D-Auflösung (3D Resolution)** (gemessen mit PKP1.4.3)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-143-upscaling-dark.svg">
  <img alt="Durchschnittliche Bildrate auf einer Switch V2 bei 1280x720 und bei 960x540 mit der voreingestellten Hochskalierung. Im Stehen: 23,5 und 31,0 fps. Beim Drehen der Kamera: 23,1 und 28,2. Zweiter Ort: 21,4 und 28,7" src="docs/img/perf-143-upscaling-light.svg">
</picture>

Ein kleineres 3D-Bild läuft schneller, und **Upscaling** (Hochskalierung) lässt es klarer aussehen.

**Taktraten** (gemessen mit PKP1.4)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-14-clocks-dark.svg">
  <img alt="Durchschnittliche Bildrate nach Taktrate. Normale Takte: Switch V1 22,2 und Switch Lite 23,8 fps. Nur Speicher auf 1600 MHz: 22,5 und 24,6. Nur CPU auf 1785 MHz: 22,2 und 24,5. Empfohlene Takte: 29,4 und 28,4" src="docs/img/perf-14-clocks-light.svg">
</picture>

Wir empfehlen CPU 1224 MHz, GPU 768 MHz und Speicher 1600 MHz. PKP2NX übertaktet nicht. Du brauchst ein separates Takt-Tool, und das geschieht auf eigenes Risiko.

Wie wir gemessen haben, Startzeit, Frame Generation (Zwischenbilder), was jede Einstellung kostet und ältere Daten: **[Leistungs-Anleitung (Englisch)](docs/performance.md)**.

<a id="help-and-guides"></a>
## Hilfe und Anleitungen

Kommst du nicht weiter? Frag im **[Discord](https://discord.pkp2nx.com)** oder [melde einen Fehler](../../issues). Fehlerberichte, Testergebnisse und Bilder deiner Insel sind dort willkommen. Anfragen nach Spieldateien oder Schlüsseln nicht.

| Anleitung (Englisch) | Wobei sie hilft |
|---|---|
| [Einsteiger-Anleitung](docs/setup-guide.md) | Custom Firmware, die SD-Karte und die erste Installation |
| [Desktop-App](docs/gui.md) · [Hinweise für den Computer](docs/computer-notes.md) | Jede Seite der App, und wie du sie unter Windows, Linux oder Mac startest |
| [Handy-App (Beta)](docs/phone-app.md) | Das Shader-Paket auf einem Android-Handy bauen |
| [Einstellungen und Mods](docs/settings.md) | Was jede Einstellung und jede Mod macht, und empfohlene Taktraten |
| [Link Play und Cloud Islands](docs/cloud-islands.md) | Zu Hause zusammen spielen |
| [Deinen Spielstand übertragen](docs/save-transfer.md) | Von einem Emulator, einer PC-Version oder einer anderen Konsole, und zurück |
| [Film-Anleitung](docs/movies.md) | ffmpeg für Linux und Mac besorgen |
| [Sprachpakete](docs/language-packs.md) | Fan-Übersetzungen aus der Community (nicht enthalten, nicht von PKP2NX getestet) |
| [Bekannte Grenzen](docs/known-limits.md) | Was noch nicht geht, und was nicht getestet ist |
| [FAQ](docs/faq.md) | Häufige Fragen und Probleme |

<details>
<summary><strong>Für Modder, Tester und Entwickler</strong></summary>

Diesen Teil gibt es nur in der [englischen README](README.md#help-and-guides).

</details>

## Website

| Seite | Was dort steht |
|---|---|
| [Installationsanleitung](https://pkp2nx.com/install) · [Voraussetzungen](https://pkp2nx.com/requirements) | Schritt für Schritt, mit den Downloads jeder Version |
| [Funktionen](https://pkp2nx.com/features) · [Leistung](https://pkp2nx.com/performance) | Was PKP2NX hinzufügt, und alle Messungen |
| [Pokopia-Spielguide](https://pkp2nx.com/guide) | Ein kostenloser Guide: Fähigkeiten, Lebensräume, Herstellen, Essen, Inseln und Events |
| [Hilfe](https://pkp2nx.com/help) · [Tests](https://pkp2nx.com/testing) | Antworten, und Tests zum Nachmachen auf deiner Konsole |

## FAQ

<a id="rebuild-141"></a>**Muss ich das Shader-Paket für PKP1.5 neu bauen?**
Nein. Aber für alles aus **Lighter Shaders** füge die neuen Shader einmal hinzu: Öffne in der Desktop-App **See Every Step → Shader Pack** und wähle **Build Again** (neu bauen), geh dann zurück zur ersten Seite und wähle **Copy and Install**. Ist dein Paket aus PKP1.4 oder neuer, dauert das Minuten. Bei einem älteren Paket dauert es länger. Hast du es zuletzt vor PKP1.4.1 gebaut, bringt das auch **SGSR 1** und **Catmull-Rom**, und **Bilinear + Sharpening**, die Voreinstellung, schärft das Bild unter 1280x720 dann wirklich.

**Ein Update hat etwas verschlechtert. Wie gehe ich zurück?**
**App Settings → Updates → Undo Last Update** (letztes Update rückgängig machen) stellt die vorherigen
Dateien wieder her, bis du **Keep This Update** (dieses Update behalten) wählst. Wenn die App gar
nicht startet, öffne die separate App **PKP2NX Rescue** im Homebrew-Menü.

**Läuft es im Dock? Auf einer OLED?**
Im Dock: ja. OLED: Sie hat denselben Chip und
Speicher wie die Switch V2 und sollte gleich laufen; ausprobiert haben wir es noch
nicht. Wir testen auf Switch V1, V2 und Lite.

**Läuft es auf der Original-Firmware?**
Nein. Das Spiel wird als nicht signiertes NSP installiert, und das braucht
Atmosphère mit Signatur-Patches.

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

Mehr Antworten: [FAQ](docs/faq.md) (Englisch) und [Hilfe auf der Website](https://pkp2nx.com/help).

## Das Projekt unterstützen

Wenn PKP2NX bei dir funktioniert, **gib dem Projekt einen Stern** (der ☆ Star-Knopf oben rechts auf dieser Seite) und erzähl einem Freund davon, der Pokopia spielt. Das kostet nichts und hilft anderen Spielern, es zu finden.

## Rechtliches

PKP2NX ist für Menschen, die das Spiel besitzen. Der Dump, den du verwendest, muss von einem Spiel stammen, das dir gehört, und die Konsole muss deine eigene sein.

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

## Danksagungen

Die Projekte, auf denen PKP2NX aufbaut, stehen in der [englischen README](README.md#credits).

## Lizenz

GPL-3.0-or-later, siehe [LICENSE](LICENSE). Einzelheiten stehen in der [englischen README](README.md#license).
