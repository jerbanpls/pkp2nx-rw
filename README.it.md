<!-- i18n source: f6899ace70f65ee94db935d28c67dba46f5e5c7f872a9b0d2dfc8295c9345c7e -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/github/v/release/jerbanpls/pkp2nx-rw?display_name=release&label=release&color=2ea44f)](../../releases/latest)
[![Total downloads](https://img.shields.io/github/downloads/jerbanpls/pkp2nx-rw/total?label=total%20downloads&color=blue)](../../releases)
[![Star this project](https://img.shields.io/github/stars/jerbanpls/pkp2nx-rw?label=%E2%98%86%20stars&color=gold&style=flat)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> Questa è una traduzione delle parti del [README in inglese](README.md) pensate per i giocatori. In caso di differenze vale il testo inglese. Le parti tecniche (compilazione, mod, dettagli tecnici, riconoscimenti, licenza) sono solo nel [README in inglese](README.md).

**Gioca a Pokopia sulla tua Switch 1, dalla tua copia del gioco.** PKP2NX è gratuito, open source e fatto solo per questo gioco. Devi possedere il gioco e fornire il tuo dump. Non è incluso alcun dato del gioco.

**Scarica: [PKP1.5](../../releases/latest)** · **[Avvio rapido](#quick-start)** ·
**[Aiuto su Discord](https://discord.pkp2nx.com)** · **[pkp2nx.com](https://pkp2nx.com/)**

<p align="center">
  <img alt="Logo PKPal2NX" src="docs/img/logo.png" width="640">
</p>

**In questa pagina:** [Perché PKP2NX](#why-pkp2nx) · [Per iniziare](#getting-started) · [Le app](#the-apps) · [Novità](#whats-new-in-pkp15) · [Aggiornare](#updating-to-pkp15) · [Prestazioni](#performance) · [Aiuto e guide](#help-and-guides) · [FAQ](#faq)

<a id="why-pkp2nx"></a>
## Perché PKP2NX

Tutto il lavoro su PKP2NX è dedicato a Pokopia sulla Switch 1. Ecco cosa ti offre.

| | Cosa ottieni |
|---|---|
| **Gira sulla console** | Il gioco gira direttamente sulla tua Switch 1 e si avvia dal menu HOME. Niente streaming. |
| **Mod nelle impostazioni del gioco** | Una minimappa, una visuale per costruire, giocare come un abitante e più di altre 20. Restano disattivate finché non le attivi, e **Vanilla Mode** lascia il gioco esattamente com'è. |
| **Giocare insieme a casa** | Link Play sul Wi-Fi di casa e Cloud Islands sul tuo server. Configuri entrambi nell'app PKP2NX sulla tua Switch. |
| **Cura per il tuo salvataggio** | Backup e ripristino sulla console. L'editor di salvataggi (beta) fa prima un backup e può annullare ogni modifica. |
| **Aggiornamenti che puoi annullare** | Aggiornamenti firmati direttamente sulla console. **Undo Last Update** e l'app separata Rescue riportano la versione precedente. |
| **Privacy fin dall'inizio** | Nessun account e nessun tracciamento. [Cosa va online, e quando (in inglese)](PRIVACY.md). |
| **Trasparenza sulla velocità** | Pubblichiamo le nostre misurazioni con la console, le frequenze e le impostazioni usate, [buone e cattive (in inglese)](docs/performance.md). |
| **Provato su console vere** | Una Switch V1, una Switch V2 e una Switch Lite. [Cosa non abbiamo provato (in inglese)](docs/known-limits.md). |

<a id="getting-started"></a>
## Per iniziare

### Cosa ti serve

- Una Switch 1 con Atmosphère e patch delle firme
- Firmware 22.5.0, la versione su cui PKP2NX è testato. Sull'unica console provata con la 19.0.1, il
  gioco non si è avviato
- Il tuo dump del gioco: le cartelle `exefs` e `romfs`, oppure un file `.nup`. Se puoi, usa la
  versione 3.0.0. Le mod, le schede aggiuntive delle impostazioni e gli aggiornamenti dalla console
  non funzionano con la 2.0.1a
- Le chiavi della tua console (`prod.keys`). Restano sul tuo computer
- Un computer con Windows (64 bit) o Linux, oppure un Mac con chip Apple
- Un modo per copiare file sulla scheda SD: un'app FTP sulla Switch, un cavo USB o un lettore di
  schede
- Su Linux e Mac: ffmpeg, un programma gratuito che riduce i video del gioco
  ([guida ai video](docs/movies.md)). L'app per Windows lo include

Non ti serve un installer NSP separato.

<a id="quick-start"></a>
### Avvio rapido

1. **Scarica l'app desktop** da [Releases](../../releases/latest) o dalla
   [guida all'installazione](https://pkp2nx.com/install): `PKP2NX-windows-x86_64.zip` (Windows),
   `PKP2NX-x86_64.AppImage` (Linux) o `PKP2NX-macos-arm64.zip` (Mac con chip Apple).
   Vedi le [note per il tuo sistema](docs/computer-notes.md) (in inglese).
2. **Scegli il tuo file delle chiavi:** vai su **Settings → Open Setup** (impostazioni → apri la
   configurazione).
3. **Collega la tua Switch:** apri **Connection** (connessione), scegli Wi-Fi (FTP), un cavo USB o
   una cartella della scheda SD, poi seleziona **Test the Connection** (prova la connessione).
4. **Aggiungi il tuo dump:** nella prima pagina, seleziona **Choose the Folder** (scegli la
   cartella).

   **Vuoi creare il pacchetto shader sul tuo telefono Android?** Non selezionare **Prepare Pokopia**. Segui
   invece la [guida dell'app per telefono (in inglese)](docs/phone-app.md).

5. **Prepara il gioco:** seleziona **Prepare Pokopia**. Crea il titolo, il pacchetto shader e il
   pacchetto video. La prima volta può richiedere ore. Puoi interrompere e continuare più tardi.
6. **Copialo:** seleziona **Copy and Install**.
7. **Installalo:** sulla tua Switch, apri l'app PKP2NX dal menu homebrew e seleziona **Install**.
   Poi avvia Pokopia dal menu HOME.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/pc-home-dark.png">
  <img alt="La prima pagina dell'app desktop. Il riquadro grande mostra il prossimo passo e sotto sono elencati i quattro passi" src="docs/img/pc-home.png">
</picture>

Nuovo al custom firmware? Leggi prima la **[guida per principianti](docs/setup-guide.md)** (in
inglese). Vuoi spostare un salvataggio da un emulatore, da una versione PC o da un'altra console?
Vedi **[Moving Your Save](docs/save-transfer.md)** (in inglese). Per copiare i file a mano, vedi
[docs/usage.md](docs/usage.md#copying-by-hand) (in inglese).

<a id="the-apps"></a>
## Le app

Per giocare ti servono le prime due. L'app per telefono è facoltativa. Mod e trucchi si trovano nel menu **Settings** del gioco, non in queste app.

| App | Dove funziona | A cosa serve |
|---|---|---|
| **App desktop** | Windows, Mac o Linux | Prepara Pokopia dal tuo dump, crea il pacchetto shader e copia tutto sulla tua Switch. Può anche conservare sul computer copie dei backup dei tuoi salvataggi. **Inizia da qui.** |
| **App PKP2NX** | La tua Switch | Installa il titolo del gioco, cambia le impostazioni grafiche, fa il backup dei salvataggi e li modifica, configura Link Play e Cloud Islands e scarica gli aggiornamenti. |
| **[App per telefono (beta)](docs/phone-app.md)** | Android | Crea il pacchetto shader sul tuo telefono, così il computer non deve fare il passaggio più lungo. Un computer serve comunque una volta, per il titolo del gioco. |

<details>
<summary><strong>Guarda le immagini di tutte e tre le app</strong></summary>

Le immagini delle app per Switch e desktop vengono dalle app in esecuzione su un computer con una scheda SD di prova, non da una console. Le immagini dell'app per telefono vengono da un vero telefono Android.

| Come gira il gioco | Impostazioni dell'immagine |
|---|---|
| ![Tre scelte per come gira il gioco: Prioritize Performance, Prioritize Graphics e Custom](docs/img/switch-run.png) | ![Impostazioni dell'immagine: risoluzione 3D, upscaling, limite di FPS e risoluzione dinamica, ognuna con una breve nota](docs/img/switch-picture.png) |

| Salvataggi sulla Switch | Salvataggi sul computer |
|---|---|
| ![La pagina Saves sulla Switch: Back up now e un elenco di tre backup](docs/img/switch-saves.png) | ![La pagina Saves dell'app desktop: copia i backup sul computer o di nuovo sulla Switch](docs/img/pc-saves.png) |

**L'app per telefono, passo per passo** ([guida in inglese](docs/phone-app.md)):

| Scegli il tuo dump | Crea il pacchetto | Salvalo sulla scheda SD | Aggiungi nuovi shader in seguito |
|---|---|---|---|
| ![La prima pagina dell'app per telefono: cosa ti serve e il pulsante per scegliere la cartella con il tuo dump](docs/img/phone-start.png) | ![L'app per telefono mentre crea il pacchetto shader, con l'avanzamento e un pulsante Stop](docs/img/phone-build.png) | ![L'app per telefono con un pacchetto finito, salvato sulla scheda SD](docs/img/phone-save.png) | ![L'app per telefono propone di aggiungere nuovi shader a un pacchetto finito](docs/img/phone-add.png) |

| Shader più leggeri e ombre | 4° core della CPU |
|---|---|
| ![Lighter Shaders, dettaglio delle texture e impostazioni delle ombre](docs/img/switch-more.png) | ![Compressione della RAM e 4° core della CPU](docs/img/switch-cpu.png) |

| Sperimentale (disattivato all'inizio) | Qualcosa non va? |
|---|---|
| ![Impostazioni sperimentali, con Frame generation selezionato](docs/img/switch-exp.png) | ![La pagina di aiuto: ultimo avvio, cosa è in esecuzione ora e ripristino](docs/img/switch-wrong.png) |

| Preparare il gioco | Copiarlo sulla Switch |
|---|---|
| ![L'app desktop mentre crea il pacchetto shader](docs/img/pc-prepare.png) | ![L'app desktop, pronta a copiare il gioco](docs/img/pc-copy.png) |

</details>

<a id="whats-new-in-pkp15"></a>
## Novità di PKP1.5

- **Pacchetto shader molto più piccolo:** un pacchetto completo è passato da 4,15 GB a 0,97 GB, con tutti gli shader ancora dentro. [Dettagli (in inglese)](docs/faq.md#can-the-shader-pack-be-smaller).
- **Lighter Shaders fa di più:** meno lavoro per il chip grafico. È attivo per i nuovi giocatori. Se giochi già, resta come lo avevi impostato. [Cosa fa (in inglese)](docs/settings.md#lighter-shaders).
- **Nuove mod da provare:** costruire, spostarsi, contenitori, foto e altro, nell'elenco qui sotto.
- **Vanilla Mode (modalità originale):** gioca a Pokopia così com'è. Attivala in **Extras**, oppure nell'app desktop in **Settings → Open Setup**.
- **Pacchetti shader sul tuo telefono Android (beta):** l'[app per telefono (in inglese)](docs/phone-app.md) crea il pacchetto dal tuo dump.
- **Eventi fino a tutto il 2027:** altri cinque eventi dal calendario del gioco sono nella scheda **Time**.

<details>
<summary><strong>Tutte le nuove mod, e come attivarle</strong></summary>

Sono tutte disattivate. Nel gioco, apri **Settings → Testing**, attiva **Testing Features** e poi quelle che vuoi. Richiedono la versione 3.0.0 del gioco. [Cosa fa ognuna (in inglese)](docs/settings.md).

| Per | Mod |
|---|---|
| **Costruire** | Building Camera, Free Building, Undo Last Block, Look-At Info |
| **Spostarsi** | Auto-Run, Minimap, Resident Finder, Pokedex Teleport, Go Home When Stuck |
| **Tenere il conto** | Daily Checklist, Achievements, What's Missing, Item Finder, Legendary Tracker |
| **Contenitori** | Cheaters Chest, Bigger Portal Pod, Bigger Stacks |
| **Immagini e colori** | Free Photo Camera, Hide Screen Info, Camera Distance, Color Presets, Colorblind Assist |
| **Divertimento** | Play as a Resident, Resident Battle, Your Own Music |
| **Trucchi** | Free Crafting, Gathering Boost, Longer Food Power-Ups |

**Bigger Stacks:** disattivala e controlla che nessuna pila superi 99 prima di usare Link Play o di usare il salvataggio senza PKP2NX. Il gioco stesso riduce a 99 le pile più grandi.

</details>

Tutte le modifiche, e tutto ciò che riguarda le versioni precedenti, sono nel [changelog](CHANGELOG.md#pkp15) (in inglese).

### Problemi noti in PKP1.5

- **Aggiornare da PKP1.4.4 su Windows:** PKP1.4.4 ha ancora il vecchio programma di aggiornamento. Se dice "the app did not close", scegli di nuovo **Update Now**. Se un antivirus blocca un file, l'aggiornamento può fermarsi a metà. In quel caso [scarica la nuova app](../../releases/latest) ed estraila sopra la cartella dell'app.
- **Pacchetto shader più piccolo:** la tua Switch può tenere il pacchetto grande fino al tuo prossimo aggiornamento. Finché **PKP2NX Rescue** può riportare una versione precedente a PKP1.5, quella versione ne ha bisogno.
- **Nuove mod:** sono nuove, quindi prima fai un backup del salvataggio. Dicci cosa non funziona.
- **Versione del gioco 3.0.1:** Non ancora supportata. Per ora resta alla 3.0.0.

**In lavorazione:** il supporto per la versione del gioco 3.0.1 e più fotogrammi al secondo nelle città affollate. I piani possono cambiare prima dell'uscita.

<a id="updating-to-pkp15"></a><a id="updating-to-pkp144"></a><a id="updating-to-pkp143"></a><a id="updating-to-pkp142"></a><a id="updating-to-pkp141"></a>
## Aggiornare a PKP1.5

Il salvataggio, le impostazioni e gli shader restano.

1. **Fai un backup del salvataggio:** nell'app PKP2NX sulla tua Switch, vai in **Saves → Back Up Now**.
2. **Aggiorna la Switch:** vai in **App Settings → Updates → Check for Update**. Se gli aggiornamenti sono disattivati, scegli prima **Turn Updates On / Off**. Dopo l'aggiornamento apri l'app una volta.
3. **Aggiorna il computer:** apri l'app desktop e accetta il suo aggiornamento.
4. **Ottieni il pacchetto più piccolo:** avvia il gioco una volta. Poi, nell'app desktop, scegli **Copy and Install**.

<details>
<summary><strong>Se vieni da PKP1.4.3 o precedente, o dalla versione del gioco 2.0.1a</strong></summary>

| Hai | Fai così |
|---|---|
| **Da PKP1.4.1 a PKP1.4.3** | Lo stesso. **Su Windows, scarica la nuova app desktop** dalla [pagina delle versioni](../../releases) ed estraila in una cartella nuova. Il pulsante **Update Now** funziona su Windows da PKP1.4.4 in poi. |
| **PKP1.4** | Sulla Switch, apri l'app PKP2NX e vai su **This App → Updates**. Se gli aggiornamenti sono disattivati, scegli prima **Turn Updates On / Off**. Poi scegli **Check for Update**. Su Mac e Linux, apri l'app desktop e accetta il suo aggiornamento. **Su Windows, scarica la nuova app desktop** dalla [pagina delle versioni](../../releases) ed estraila in una nuova cartella. Il pulsante **Update Now** funziona su Windows a partire da PKP1.4.4. |
| **Da PKP1.3 a PKP1.3.2** | Sulla Switch, apri l'app PKP2NX e vai su **System → Updates**. Se gli aggiornamenti sono disattivati, scegli prima **Turn Updates On / Off**. Poi scegli **Check for Update**. Su Mac e Linux, apri l'app desktop e accetta il suo aggiornamento. **Su Windows, scarica la nuova app desktop** dalla [pagina delle versioni](../../releases) ed estraila in una nuova cartella. Il pulsante **Update Now** funziona su Windows a partire da PKP1.4.4. |
| **Da PKP1.3 a PKP1.3.2, e usi il Link Play** | Fai il passo qui sopra. Poi, nell'app desktop, seleziona **Prepare Pokopia** (prepara Pokopia) e **Copy and Install** (copia e installa). Sulla Switch, apri l'app PKP2NX e seleziona **Install** (installa). Fallo su ogni console con cui giochi: una console con il vecchio titolo non può vederne una con il nuovo titolo. |
| **PKP1.2.3 o precedente** | <a id="updating-to-pkp13"></a>Segui prima, una volta, i [passaggi di PKP1.3](https://pkp2nx.com/install#update-13). Ricreano il titolo, così il tuo salvataggio può superare i 64 MiB. |
| **Versione del gioco 2.0.1a** | Aggiorna l'app desktop, poi copia di nuovo il gioco sulla console. Gli aggiornamenti dalla console richiedono la versione 3.0.0 del gioco. |
| **Dopo, per tutto Lighter Shaders** | Nell'app desktop, scegli **See Every Step → Shader Pack → Build Again**, poi **Copy and Install**. Ci vogliono pochi minuti con un pacchetto di PKP1.4 o più recente, di più con uno più vecchio. |

L'app chiama questa pagina **App Settings** da PKP1.4.1 in poi, **This App** in PKP1.4 e **System**
nelle versioni precedenti.

</details>

<a id="performance"></a>
## Prestazioni

Misurate sulle nostre console, in modalità portatile, con Pokopia 3.0.0. Le tue dipendono dalle impostazioni, dalle frequenze e da dove giochi.

**Novità di PKP1.5**

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-15-pack-dark.svg">
  <img alt="Dimensione di un pacchetto shader completo: 4,15 GB prima di PKP1.5 e 0,97 GB in PKP1.5" src="docs/img/perf-15-pack-light.svg">
</picture>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-15-lighter-dark.svg">
  <img alt="Tempo grafico per fotogramma su una Switch V2 con Lighter Shaders: 41,8 ms con l'impostazione disattivata e 34,5 ms con l'impostazione attiva" src="docs/img/perf-15-lighter-light.svg">
</picture>

Meno tempo grafico non significa sempre più fotogrammi. Dove il limite è il processore, i fotogrammi al secondo restano gli stessi.

**Risoluzione 3D (3D Resolution)** (misurata con PKP1.4.3)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-143-upscaling-dark.svg">
  <img alt="Fotogrammi al secondo medi su una Switch V2 a 1280x720 e a 960x540 con l'upscaling predefinito. Stando fermi: 23,5 e 31,0 fps. Girando la visuale: 23,1 e 28,2. Secondo luogo: 21,4 e 28,7" src="docs/img/perf-143-upscaling-light.svg">
</picture>

Un'immagine 3D più piccola è più veloce, e **Upscaling** la rende più nitida.

**Frequenze** (misurate con PKP1.4)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-14-clocks-dark.svg">
  <img alt="Fotogrammi al secondo medi in base alle frequenze. Frequenze normali: Switch V1 22,2 e Switch Lite 23,8 fps. Solo memoria a 1600 MHz: 22,5 e 24,6. Solo CPU a 1785 MHz: 22,2 e 24,5. Frequenze consigliate: 29,4 e 28,4" src="docs/img/perf-14-clocks-light.svg">
</picture>

Consigliamo CPU a 1224 MHz, GPU a 768 MHz e memoria a 1600 MHz. PKP2NX non fa overclock. Ti serve uno strumento separato per le frequenze, e lo usi a tuo rischio.

Come abbiamo misurato, il tempo di avvio, la generazione di fotogrammi, il costo di ogni impostazione e i dati più vecchi: **[guida alle prestazioni (in inglese)](docs/performance.md)**.

<a id="help-and-guides"></a>
## Aiuto e guide

Sei bloccato? Chiedi sul **[Discord](https://discord.pkp2nx.com)**, oppure [segnala un bug](../../issues). Lì sono benvenute segnalazioni di bug, risultati dei test e immagini della tua isola. Le richieste di file del gioco o di chiavi no.

| Guida (in inglese) | A cosa serve |
|---|---|
| [Guida all'installazione per principianti](docs/setup-guide.md) | Custom firmware, la scheda SD e la prima installazione |
| [App desktop](docs/gui.md) · [Note per il computer](docs/computer-notes.md) | Ogni pagina dell'app, e come avviarla su Windows, Linux o Mac |
| [App per telefono (beta)](docs/phone-app.md) | Creare il pacchetto shader su un telefono Android |
| [Impostazioni e mod](docs/settings.md) | Cosa fa ogni impostazione e ogni mod, e le frequenze consigliate |
| [Link Play e Cloud Islands](docs/cloud-islands.md) | Giocare insieme a casa |
| [Trasferire il salvataggio](docs/save-transfer.md) | Da un emulatore, una versione PC o un'altra console, e viceversa |
| [Guida ai filmati](docs/movies.md) | Come avere ffmpeg su Linux e Mac |
| [Pacchetti lingua](docs/language-packs.md) | Traduzioni dei fan della community (non incluse, non provate da PKP2NX) |
| [Limiti noti](docs/known-limits.md) | Cosa non funziona ancora, e cosa non è stato provato |
| [FAQ](docs/faq.md) | Domande e problemi comuni |

<details>
<summary><strong>Per modder, tester e sviluppatori</strong></summary>

Questa parte è solo nel [README inglese](README.md#help-and-guides).

</details>

## Sito

| Pagina | Cosa contiene |
|---|---|
| [Guida all'installazione](https://pkp2nx.com/install) · [Requisiti](https://pkp2nx.com/requirements) | Passo per passo, con i download di ogni versione |
| [Funzioni](https://pkp2nx.com/features) · [Prestazioni](https://pkp2nx.com/performance) | Cosa aggiunge PKP2NX, e tutte le misurazioni |
| [Guida al gioco Pokopia](https://pkp2nx.com/guide) | Una guida gratuita per i giocatori: abilità, habitat, creazione, cibo, isole ed eventi |
| [Aiuto](https://pkp2nx.com/help) · [Test](https://pkp2nx.com/testing) | Risposte, e test da ripetere sulla tua console |

## FAQ

<a id="rebuild-141"></a>**Devo ricreare il pacchetto shader per PKP1.5?**
No. Ma per avere tutto **Lighter Shaders**, aggiungi una volta i nuovi shader: nell'app desktop apri **See Every Step → Shader Pack** e scegli **Build Again** (crea di nuovo), poi torna alla prima pagina e scegli **Copy and Install**. Se il pacchetto è di PKP1.4 o più recente, ci vogliono pochi minuti. Con uno più vecchio ci vuole di più. Se l'hai creato prima di PKP1.4.1, questo aggiunge anche **SGSR 1** e **Catmull-Rom**, e **Bilinear + Sharpening**, l'impostazione predefinita, rende davvero più nitida l'immagine sotto 1280x720.

**Un aggiornamento ha peggiorato le cose. Come torno indietro?**
**App Settings → Updates → Undo Last Update** (annulla l'ultimo aggiornamento) rimette i file
precedenti, finché non selezioni **Keep This Update** (tieni questo aggiornamento). Se l'app non
parte proprio, apri l'app separata **PKP2NX Rescue** nel menu homebrew.

**Funziona in dock? Su una OLED?**
Nel dock: sì. OLED: ha lo stesso chip e la stessa memoria della Switch
V2, quindi dovrebbe funzionare allo stesso modo, ma non l'abbiamo ancora provata.
Noi proviamo su Switch V1, V2 e Lite.

**Funziona con il firmware originale?**
No. Il gioco si installa come NSP non firmato, che richiede Atmosphère con le
patch delle firme.

**Dove trovo il gioco, le chiavi o un dump?**
Non qui. Usa solo dump di giochi che possiedi, su una console tua. Le
richieste di file del gioco, chiavi o dump vengono chiuse.

**Che cos'è PKPal, e funziona con PKP2NX?**
PKPal è un progetto separato della stessa persona, per Linux, Android, Windows e
macOS. I due funzionano insieme: PKPal supporta i salvataggi standard di PKP2NX
(fai prima una copia del salvataggio), e da PKP1.4-pre1 e PKPal 1.0.0-pre1 in poi
potete farvi visita con Link Play sulla rete di casa. Provato tra una Switch V1
e un telefono Android, in entrambe le direzioni, con una versione di sviluppo.
Ti serve solo quello per il dispositivo su cui giochi. Su cosa si basa PKPal, e
il suo sito: [PKPal nella pagina di aiuto](https://pkp2nx.com/help#faq-14-pkpal) (in inglese).

Altre risposte: [FAQ](docs/faq.md) (in inglese) e [Aiuto sul sito](https://pkp2nx.com/help).

## Sostieni il progetto

Se PKP2NX ti funziona, **metti una stella al progetto** (il pulsante ☆ Star in alto a destra in questa pagina) e parlane a un amico che gioca a Pokopia. È gratis e aiuta altri giocatori a trovarlo.

## Note legali

PKP2NX è per chi possiede il gioco. Il dump che usi deve provenire da un gioco di tua proprietà, e la console deve essere la tua.

PKP2NX non contiene file del gioco, chiavi, certificati né codice Nintendo. Le
tue chiavi restano sul tuo PC e servono solo a impacchettare il titolo. Ciò
che crei dal tuo dump (titoli, pacchetti shader, pacchetti video) contiene
dati del gioco: non condividerlo.

Il supporto alle Cloud Islands ospitate da te è solo per il gioco privato in
rete locale, su hardware che controlli; non si collega ai servizi online
ufficiali di Nintendo e non aggira i ban delle console. Tieni bloccati i
server Nintendo sull'emuMMC (`127.0.0.1 *nintendo*`).

Le domande su come ottenere giochi, chiavi o dump verranno chiuse.

PKP2NX è un progetto indipendente. Non è affiliato, approvato né sponsorizzato
da Nintendo, Creatures Inc., GAME FREAK inc. o The Pokémon Company. Nintendo
Switch è un marchio di Nintendo. Pokémon, Pokopia e gli altri nomi di giochi e
aziende sono marchi dei rispettivi proprietari; sono usati qui solo per dire
con quali giochi funziona PKP2NX. Le schermate mostrano le schermate delle
impostazioni di PKP2NX stesso, disegnate con un font open source; non
contengono grafica del gioco.

## Riconoscimenti

I progetti su cui si basa PKP2NX sono elencati nel [README inglese](README.md#credits).

## Licenza

GPL-3.0-or-later, vedi [LICENSE](LICENSE). I dettagli sono nel [README inglese](README.md#license).
