<!-- i18n source: 4926f71548599d68cd2e4ced3a2234158ed75f6d11dffab963053f8171b04530 -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/badge/release-latest-2ea44f)](../../releases/latest)
[![Downloads](https://img.shields.io/badge/downloads-all%20releases-blue)](../../releases)
[![Star this project](https://img.shields.io/badge/%E2%98%86-star%20this%20project-gold)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> Questa è una traduzione delle parti del [README in inglese](README.md) pensate per i giocatori. In caso di differenze vale il testo inglese. Le parti tecniche (compilazione, mod, dettagli tecnici, riconoscimenti, licenza) sono solo nel [README in inglese](README.md).

PKP2NX fa girare **Pokopia** in modo nativo su una Switch 1, partendo dal tuo dump del gioco. È
fatto solo per Pokopia (versioni del gioco 3.0.0 e 2.0.1a). Aggiunge il Link Play sul Wi-Fi di casa,
Cloud Islands ospitate da te, mod, backup dei salvataggi, un editor di salvataggi e aggiornamenti
direttamente dalla console. Devi possedere il gioco e fornire il tuo dump. Non è incluso alcun dato
del gioco.

PKP2NX è nato da [Ounce2NX](https://github.com/traumzip/Ounce2NX) di traumzip e da allora è stato
riscritto con codice proprio.

<p align="center">
  <img alt="Logo PKPal2NX" src="docs/img/logo.png" width="640">
</p>

**Ultima versione: [PKP1.5](../../releases/latest)** ·
**Sito: [pkp2nx.com](https://pkp2nx.com/)** ·
**[Segnala un bug](../../issues)**

Se PKP2NX ti funziona, **metti una stella al progetto** (il pulsante ☆ Star in
alto a destra in questa pagina). È gratis e aiuta altri giocatori di Pokopia a
trovare PKP2NX.

## Le app

PKP2NX ha tre app. Per giocare ti servono le prime due. L'app per telefono è facoltativa.

| App | Dove funziona | A cosa serve |
|---|---|---|
| **App desktop** | Windows, Mac o Linux | Prepara Pokopia dal tuo dump, crea il pacchetto shader e copia tutto sulla tua Switch. Può anche conservare sul computer copie dei backup dei tuoi salvataggi. **Inizia da qui.** |
| **App PKP2NX** | La tua Switch | Installa il titolo del gioco, cambia le impostazioni grafiche, fa il backup dei salvataggi e li modifica, configura Link Play e Cloud Islands e scarica gli aggiornamenti. |
| **[App per telefono (beta)](docs/phone-app.md)** | Android | Crea il pacchetto shader sul tuo telefono, così il computer non deve fare il passaggio più lungo. Un computer serve comunque una volta, per il titolo del gioco. |

Mod e trucchi si trovano nel menu **Settings** del gioco, non in queste app.

Altro (in inglese): [App desktop](docs/gui.md) · [Impostazioni sulla Switch](docs/settings.md) · [App per telefono](docs/phone-app.md)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/switch-home-dark.png">
  <img alt="L'app PKP2NX sulla Switch, con i riquadri Graphics Settings (impostazioni grafiche), Saves (salvataggi), Extras (extra), Something Wrong (qualcosa non va) e App Settings (impostazioni dell'app)" src="docs/img/switch-home.png">
</picture>

## Sito

| Pagina | Cosa contiene |
|---|---|
| [Guida all'installazione](https://pkp2nx.com/install) | Passo per passo, e i download di ogni versione |
| [Requisiti](https://pkp2nx.com/requirements) | Cosa serve sulla console e sul PC |
| [Funzioni](https://pkp2nx.com/features) | Cosa aggiunge PKP2NX, con immagini di entrambe le app |
| [Guida al gioco Pokopia](https://pkp2nx.com/guide) | Una guida gratuita: abilità, habitat, creazione, cibo, eventi |
| [Aiuto e FAQ](https://pkp2nx.com/help) | Risposte a domande e problemi comuni |
| [Prestazioni](https://pkp2nx.com/performance) | Tutte le misurazioni, con grafici e impostazioni usate |
| [Test](https://pkp2nx.com/testing) | Test da ripetere sulla tua console, e come segnalarli |

## Community

Unisciti al Discord NX2NX1 su [discord.pkp2nx.com](https://discord.pkp2nx.com): un server di studio e ricerca sul porting di giochi NX2 (Switch 2) su NX1 (Switch 1), soprattutto per i fork di Ounce2NX come questo. Segnalazioni di bug, risultati dei test e presentazioni dei fork sono benvenuti. Ti serve la tua copia del gioco, ottenuta legalmente. Lì non sono ammessi file del gioco, chiavi, dump o richieste di pirateria.

### Aiuta PKP2NX a crescere

- **Entra nel Discord** per aiuto con l'installazione, annunci delle nuove versioni e altri giocatori con cui parlare.
- **Metti una stella al progetto** su GitHub (il pulsante ☆ Star in alto a destra in questa pagina).
- **Dillo a un amico** che gioca a Pokopia su Switch 1: mandagli [pkp2nx.com](https://pkp2nx.com/).
- **Mostra cosa hai fatto:** uno screenshot o una clip della tua isola con PKP2NX, nel Discord.
- **Invia un risultato di test o una segnalazione di errore** ([come](https://pkp2nx.com/testing)). Ogni segnalazione migliora la prossima versione.

## Novità di PKP1.5

- **Pacchetto shader molto più piccolo:** circa un quarto della dimensione, con tutti gli shader ancora dentro. Un pacchetto completo è passato da 4,15 GB a 0,97 GB. I nuovi pacchetti nascono piccoli. Se ne hai uno più vecchio, l'app desktop lo rimpicciolisce la prossima volta che copi sulla Switch. [Dettagli (in inglese)](docs/faq.md#can-the-shader-pack-be-smaller).
- **Lighter Shaders fa di più:** l'illuminazione e l'immagine finale ora richiedono meno lavoro al chip grafico. È attivo per i nuovi giocatori. Se giochi già, resta come lo avevi impostato. [Cosa fa e perché (in inglese)](docs/settings.md#lighter-shaders).
- **Vanilla Mode (modalità originale):** gioca a Pokopia così com'è, senza mod, trucchi o schede in più. Attivala in **Extras**, oppure nell'app desktop in **Settings → Open Setup**.
- **Pacchetti shader sul tuo telefono Android (beta):** niente computer per il passaggio lungo? La nuova app PKP2NX per telefono crea il pacchetto dal tuo dump. Non ha accesso a Internet e non chiede mai le chiavi della console. Un computer serve comunque una volta, per il titolo del gioco. [Come funziona (in inglese)](docs/phone-app.md).
- **Eventi fino a tutto il 2027:** altri cinque eventi dal calendario del gioco sono nella scheda **Time**. Il primo è l'Hide-and-Sneak Contest di gennaio.
- **Aggiornamenti più sicuri su Windows:** l'app non si ferma più a metà quando un antivirus blocca un file.
- **Correzioni minori:** le copie USB ti avvisano prima quando la Switch non riceve nulla, le copie con la versione 2.0.1a del gioco non si fermano più, ed Extra Memory è più sicuro sulle console da 8 GB.

### Nuove mod da provare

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

<details>
<summary><b>Novità da PKP1.4.1 a PKP1.4.4</b></summary>

#### PKP1.4.4

- **Aggiornamenti dell'app desktop su Windows:** Il pulsante **Update Now** funziona a partire da
  questa versione. L'app che hai ora non può ancora usarlo: [scarica quella
  nuova](#updating-to-pkp144) ancora una volta.
- **File di Frame Generation sulla Switch:** Ora anche l'app PKP2NX può crearli, senza un'app sul
  computer. Ti serve sempre il file Lossless.dll della tua copia di Lossless Scaling. [Passaggi (in
  inglese)](docs/settings.md#experimental-frame-generation-lsfg).
- **Errore alla chiusura dell'app:** Se aprivi l'app PKP2NX dalla sua icona nel menu HOME, a volte
  alla chiusura appariva un errore. Ora è corretto.
- **Mira con il mouse USB:** Il blocco evidenziato era lontano dal cursore. Ora dovrebbe trovarsi
  proprio sotto.

#### PKP1.4.3

- **Link Play con un solo pulsante:** Sulla Switch, apri l'app PKP2NX, vai su **Extras → Link Play
  Support**, scegli **Install** (installa) e riavvia la console. Il programma necessario a Link Play,
  **ldn_mitm** di spacemeowx2, ora è incluso in PKP2NX.
- **Configurazione facile di Cloud Islands:** Se hai un tuo server delle isole, vai su **Extras → Cloud
  Islands → Your Island Server** e scegli **Find It for Me** (trovalo per me). Nessun file da copiare e
  nessun riavvio.
- **Immagine più nitida con una 3D Resolution (risoluzione 3D) più bassa:** Il terreno e i muri
  conservano più dettagli quando il gioco viene disegnato sotto 1280x720.
- **Per i nuovi giocatori tutte le mod partono disattivate:** Scegli le tue nel gioco, in **Settings →
  Mods**. Se giochi già, le tue mod restano come sono.
- **Box Tabs ora funziona:** Questa mod aggiunge pagine alle scatole. Prima non si attivava mai.

#### PKP1.4.1

- **Frame Generation (generazione di fotogrammi) più fluida:** quasi tutti i fotogrammi aggiuntivi
  ora arrivano sullo schermo. Nel nostro test su una Switch V1, prima se ne perdeva la metà. La
  funzione è ancora sperimentale e disattivata di default.
- **Upscaling migliore:** due nuove opzioni rendono più nitida una **3D Resolution** (risoluzione 3D)
  più bassa: **SGSR 1**, con i bordi più definiti, e **Catmull-Rom**. **Bilinear + Sharpening** ora
  aumenta davvero la nitidezza dell'immagine.
  [Velocità e come ottenerle](docs/settings.md#upscaling) (in inglese).
- **Editor dei salvataggi completo:** **PokoHexNX (Beta)** (modifica il mio salvataggio) ora si trova in
  **Extras** e **Saves**. Modifica borsa, abitanti, mosse, potenziamenti e collezione, con la
  possibilità di annullare ogni modifica. Prima fa un backup del salvataggio e può mettere le
  modifiche nel gioco al posto tuo.
- **Nomi più chiari:** **Picture** ora si chiama **Graphics Settings**, **This App** diventa **App
  Settings**, **Steady Speed** diventa **Prioritize Performance** (priorità alle prestazioni) e
  **Always Sharp** diventa **Prioritize Graphics** (priorità alla grafica).
- **Mouse USB (sperimentale):** usa un mouse USB come puntatore del gioco con la console nella dock.
  Prima stacca entrambi i Joy-Con dalla console.
- **Custom resta selezionato:** l'app non mostra più un'altra opzione dopo che hai selezionato
  **Custom**.
- **Corretti tre bug del gioco:** puoi cucinare subito nella pentola della festa dei fiocchi di neve,
  puoi di nuovo togliere gli accessori al professor Tangrowth e la sfida fotografica da 100.000 punti mostra il numero giusto in inglese.

</details>

<details>
<summary><b>Novità di PKP1.4</b></summary>

- **Riscritto per Pokopia:** il codice nato come Ounce2NX ora è nostro, fatto per questo unico
  gioco. Lungo la strada sono stati corretti molti bug nascosti.
- **Nuovo aspetto:** entrambe le app hanno un nuovo design, con modalità chiara e scura. La prima
  pagina dell'app desktop mostra sempre il tuo prossimo passo.
- **Pagina Saves (salvataggi):** fai il backup dei salvataggi, ripristinali ed eliminali sulla tua
  Switch senza un'altra app.
- **Installer integrato:** l'app PKP2NX installa il titolo creato dalla tua app desktop, quindi non
  ti serve più un installer separato.
- **Condivisione del 4° core della CPU (facoltativa):** circa il 5% di fotogrammi al secondo in più
  sulle nostre Switch Lite e Switch V1, entrambe in overclock con CPU a 1224 MHz e GPU a 845 MHz.
  Disattivata di default.
- **Lighter Shaders (shader più leggeri, facoltativo):** meno lavoro per il chip grafico quando le
  ombre sono disattivate. Disattivato di default.
  [Cosa fa e perché](docs/settings.md#lighter-shaders) (in inglese).
- **Avvio più rapido e creazione degli shader più veloce:** una Switch Lite è arrivata alla
  schermata del titolo in circa 74 secondi invece di 112. La creazione degli shader ha richiesto
  circa il 40% di tempo in meno su un piccolo portatile Windows.
- **Schermata di caricamento e salto del titolo:** scegli un'immagine per l'avvio, oppure vai
  direttamente al tuo salvataggio.

</details>

Tutte le modifiche, le correzioni e i problemi noti sono nel [changelog](CHANGELOG.md#pkp15) (in
inglese).

### Problemi noti in PKP1.5

- **Aggiornare da PKP1.4.4 su Windows:** PKP1.4.4 ha ancora il vecchio programma di aggiornamento. Se dice "the app did not close", scegli di nuovo **Update Now**. Se un antivirus blocca un file, l'aggiornamento può fermarsi a metà. In quel caso [scarica la nuova app](../../releases/latest) ed estraila sopra la cartella dell'app.
- **Pacchetto shader più piccolo:** la tua Switch può tenere il pacchetto grande fino al tuo prossimo aggiornamento. Finché **PKP2NX Rescue** può riportare una versione precedente a PKP1.5, quella versione ne ha bisogno.
- **Nuove mod:** sono nuove, quindi prima fai un backup del salvataggio. Dicci cosa non funziona.
- **Versione del gioco 3.0.1:** Non ancora supportata. Per ora resta alla 3.0.0.

### In lavorazione

- **Versione del gioco 3.0.1:** Stiamo preparando PKP2NX per questa versione.
- **Prestazioni:** Stiamo lavorando per ottenere più fotogrammi al secondo nelle città affollate.

I piani possono cambiare prima dell'uscita.

<a id="updating-to-pkp15"></a><a id="updating-to-pkp144"></a><a id="updating-to-pkp143"></a><a id="updating-to-pkp142"></a><a id="updating-to-pkp141"></a>
## Aggiornare a PKP1.5

Il salvataggio, le impostazioni e gli shader restano. Prima fai un backup del salvataggio: nell'app PKP2NX vai in **Saves → Back Up Now**.

| Hai | Fai così |
|---|---|
| **PKP1.4.4** | Sulla Switch, apri l'app PKP2NX e vai in **App Settings → Updates → Check for Update**. Se gli aggiornamenti sono disattivati, scegli prima **Turn Updates On / Off**. Dopo l'aggiornamento apri l'app una volta. Sul computer, apri l'app desktop e accetta il suo aggiornamento. |
| **Da PKP1.4.1 a PKP1.4.3** | Lo stesso. **Su Windows, scarica la nuova app desktop** dalla [pagina delle versioni](../../releases) ed estraila in una cartella nuova. Il pulsante **Update Now** funziona su Windows da PKP1.4.4 in poi. |
| **PKP1.4** | Sulla Switch, apri l'app PKP2NX e vai su **This App → Updates**. Se gli aggiornamenti sono disattivati, scegli prima **Turn Updates On / Off**. Poi scegli **Check for Update**. Su Mac e Linux, apri l'app desktop e accetta il suo aggiornamento. **Su Windows, scarica la nuova app desktop** dalla [pagina delle versioni](../../releases) ed estraila in una nuova cartella. Il pulsante **Update Now** funziona su Windows a partire da PKP1.4.4. |
| **Da PKP1.3 a PKP1.3.2** | Sulla Switch, apri l'app PKP2NX e vai su **System → Updates**. Se gli aggiornamenti sono disattivati, scegli prima **Turn Updates On / Off**. Poi scegli **Check for Update**. Su Mac e Linux, apri l'app desktop e accetta il suo aggiornamento. **Su Windows, scarica la nuova app desktop** dalla [pagina delle versioni](../../releases) ed estraila in una nuova cartella. Il pulsante **Update Now** funziona su Windows a partire da PKP1.4.4. |
| **Da PKP1.3 a PKP1.3.2, e usi il Link Play** | Fai il passo qui sopra. Poi, nell'app desktop, seleziona **Prepare Pokopia** (prepara Pokopia) e **Copy and Install** (copia e installa). Sulla Switch, apri l'app PKP2NX e seleziona **Install** (installa). Fallo su ogni console con cui giochi: una console con il vecchio titolo non può vederne una con il nuovo titolo. |
| **PKP1.2.3 o precedente** | <a id="updating-to-pkp13"></a>Segui prima, una volta, i [passaggi di PKP1.3](https://pkp2nx.com/install#update-13). Ricreano il titolo, così il tuo salvataggio può superare i 64 MiB. |
| **Versione del gioco 2.0.1a** | Aggiorna l'app desktop, poi copia di nuovo il gioco sulla console. Gli aggiornamenti dalla console richiedono la versione 3.0.0 del gioco. |
| **Dopo, per il pacchetto più piccolo** | Avvia il gioco una volta sulla Switch. Poi, nell'app desktop, scegli **Copy and Install**. |
| **Dopo, per tutto Lighter Shaders** | Nell'app desktop, scegli **See Every Step → Shader Pack → Build Again**, poi **Copy and Install**. Ci vogliono pochi minuti con un pacchetto di PKP1.4 o più recente, di più con uno più vecchio. |
| **Nuovo su PKP2NX** | Inizia dall'[Avvio rapido](#quick-start). |

L'app chiama questa pagina **App Settings** da PKP1.4.1 in poi, **This App** in PKP1.4 e **System**
nelle versioni precedenti.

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
   `PKP2NX-x86_64.AppImage` (Linux) o `PKP2NX-macos-arm64.zip` (Mac con chip Apple). Le note per
   ogni sistema sono più sotto.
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

<details>
<summary><strong>Note per Windows</strong></summary>

1. Scarica `PKP2NX-windows-x86_64.zip` da [Releases](../../releases) ed
   estrailo in un percorso semplice, solo con caratteri ASCII (per esempio
   `C:\PKP2NX`, senza spazi né lettere accentate nel percorso).
2. Avvia `bin\pkp2nx-gui.exe`. Se Windows Defender SmartScreen avvisa di
   un'app non firmata, fai clic su **Ulteriori informazioni** -> **Esegui comunque**.
3. In **Connection**, usa **Wi-Fi (FTP)**, un **USB Cable** (cavo USB) o una **SD Card Folder**
   (cartella della scheda SD).

</details>

<details>
<summary><strong>Windows tramite WSL2 (alternativa)</strong></summary>

Se l'app per Windows ti dà problemi, avvia invece l'AppImage Linux in WSL2 con
Ubuntu.

- La finestra ha bisogno dei driver OpenGL:
  `sudo apt install libgl1-mesa-dri`
- Le finestre di scelta file hanno bisogno di zenity:
  `sudo apt install zenity`. Senza, scrivi tu il percorso. Funziona anche un
  percorso Windows come `D:\switch\prod.keys`.
- Ricodificare i video richiede ffmpeg: `sudo apt install ffmpeg` ([guida ai video](docs/movies.md))
- WSL2 riceve metà della memoria del tuo PC. Se la creazione del pacchetto
  shader esaurisce la memoria, dai più memoria a WSL2 nelle impostazioni di
  WSL e riavvialo con `wsl --shutdown`.
- Tieni il dump nel file system di Linux, per esempio nella tua cartella home.
  Leggere da `/mnt/c` è lento.
- La copia via USB è provata su Linux, non in WSL2.

</details>

<details>
<summary><strong>Note per Linux</strong></summary>

Rendi eseguibile l'AppImage una volta, poi avviala:

```bash
chmod +x PKP2NX-x86_64.AppImage
./PKP2NX-x86_64.AppImage
```

</details>

<details>
<summary><strong>Note per macOS (chip Apple)</strong></summary>

> Richiede un Mac con chip Apple (arm64) con macOS 13 o successivo. Il
> download per Mac può arrivare un po' dopo i file per Windows e Linux, quando
> GitHub non ha una macchina Mac libera. Nessuno ha ancora fatto sapere come va
> su un Mac vero: le segnalazioni sono benvenute.

1. Scarica `PKP2NX-macos-arm64.zip` da [Releases](../../releases) e
   decomprimilo (`PKP2NX.app` finisce in `~/Downloads` o `/Applications`).
2. Poiché l'app ha solo una firma ad-hoc, togli una volta la quarantena di
   macOS dal Terminale prima di aprirla la prima volta:

   ```bash
   xattr -cr ~/Downloads/PKP2NX.app
   ```

   *(Se hai spostato `PKP2NX.app` in `/Applications`, esegui invece
   `xattr -cr /Applications/PKP2NX.app`.)*
3. Apri `PKP2NX.app`. In **Connection**, usa **Wi-Fi (FTP)** o una **SD Card Folder** (cartella
   della scheda SD). macOS non ha un driver MTP integrato per la copia via USB.

</details>

## FAQ

**Come aggiorno PKP2NX?**
Apri l'app PKP2NX nel menu homebrew, poi vai su **App Settings → Updates** (**This App** in PKP1.4,
**System** nelle versioni precedenti). Installa aggiornamenti firmati senza un computer. Se arrivi da
PKP1.2.3 o precedente, ti serve una volta l'app desktop: vedi
[Aggiornare a PKP1.5](#updating-to-pkp15).

<a id="rebuild-141"></a>**Devo ricreare il pacchetto shader per PKP1.5?**
No. Ma per avere tutto **Lighter Shaders**, aggiungi una volta i nuovi shader: nell'app desktop apri **See Every Step → Shader Pack** e scegli **Build Again** (crea di nuovo), poi torna alla prima pagina e scegli **Copy and Install**. Se il pacchetto è di PKP1.4 o più recente, ci vogliono pochi minuti. Con uno più vecchio ci vuole di più. Se l'hai creato prima di PKP1.4.1, questo aggiunge anche **SGSR 1** e **Catmull-Rom**, e **Bilinear + Sharpening**, l'impostazione predefinita, rende davvero più nitida l'immagine sotto 1280x720.

**Il salvataggio è fallito con "not enough free storage space".**
È il limite di 64 MiB che c'era prima di PKP1.3 ([#5](../../issues/5)). Fai un backup con JKSV, poi
segui i [passaggi di PKP1.3](https://pkp2nx.com/install#update-13).

**Un aggiornamento ha peggiorato le cose. Come torno indietro?**
**App Settings → Updates → Undo Last Update** (annulla l'ultimo aggiornamento) rimette i file
precedenti, finché non selezioni **Keep This Update** (tieni questo aggiornamento). Se l'app non
parte proprio, apri l'app separata **PKP2NX Rescue** nel menu homebrew.

**Il gioco mostra una schermata nera e torna al menu HOME.**
La Switch ti avvisa quando mancano file del gioco sulla scheda SD: seleziona di nuovo **Copy and
Install** nell'app desktop. Se lo schermo resta solo nero, la console non ha ancora il pacchetto
shader: seleziona **Prepare Pokopia**, poi copia di nuovo.

**L'orologio del gioco o un evento parte con ore di differenza.**
Imposta la riga **Time zone** nella scheda Time del menu Mods sul fuso orario
della tua console (versione 3.0.0 del gioco).

**Funziona in dock? Su una OLED?**
Nel dock: sì. OLED: ha lo stesso chip e la stessa memoria della Switch
V2, quindi dovrebbe funzionare allo stesso modo, ma non l'abbiamo ancora provata.
Noi proviamo su Switch V1, V2 e Lite.

**Funziona con il firmware originale?**
No. Il gioco si installa come NSP non firmato, che richiede Atmosphère con le
patch delle firme.

**Perché mi servono le chiavi della mia console?**
Solo per impacchettare il titolo (NSP) sul tuo PC. Non condividere mai le tue
chiavi.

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

Altre risposte: [Aiuto e FAQ sul sito](https://pkp2nx.com/help) e
[docs/faq.md](docs/faq.md) (in inglese).

## Note legali

Usa solo dump di giochi che possiedi, su una console tua.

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
