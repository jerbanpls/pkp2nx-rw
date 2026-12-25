<!-- i18n source: 3ad0a0e883eeca9bff7334d652aeec227331785895409fccfb1410a126e381b8 -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/badge/release-latest-2ea44f)](../../releases/latest)
[![Downloads](https://img.shields.io/badge/downloads-all%20releases-blue)](../../releases)
[![Star this project](https://img.shields.io/badge/%E2%98%86-star%20this%20project-gold)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> Questa è una traduzione delle parti del [README in inglese](README.md) pensate per i giocatori. In caso di differenze vale il testo inglese. Le parti tecniche (compilazione, mod, dettagli tecnici, riconoscimenti, licenza) sono solo nel [README in inglese](README.md).

PKP2NX fa girare **Pokopia** in modo nativo su una Switch 1, partendo
dal tuo dump del gioco. È nato da [Ounce2NX](https://github.com/traumzip/Ounce2NX)
di traumzip, è fatto solo per Pokopia (3.0.0 e 2.0.1a) e aggiunge il Link Play su Switch 1
(`ldn_mitm`), Cloud Islands in rete locale ospitate da te, mod (3.0.0), un editor di
salvataggi e aggiornamenti direttamente dalla console. Anche gli eventi del
gioco funzionano, e il viaggio nel tempo nel menu Settings del gioco (3.0.0) può persino
riportarti a eventi passati. Devi possedere il gioco e fornire il tuo dump;
non è incluso alcun dato del gioco.

**Ultima versione: [PKP1.3.2](../../releases/latest)** ·
**Sito: [pkp2nx.com](https://pkp2nx.com/)** ·
**[Segnala un bug](../../issues)**

Se PKP2NX ti funziona, **metti una stella al progetto** (il pulsante ☆ Star in
alto a destra in questa pagina). È gratis e aiuta altri giocatori di Pokopia a
trovare PKP2NX.


## Sito

| Pagina | Cosa contiene |
|---|---|
| [Guida all'installazione](https://pkp2nx.com/install) | Passo per passo, e i download di ogni versione |
| [Requisiti](https://pkp2nx.com/requirements) | Cosa serve sulla console e sul PC |
| [Funzioni](https://pkp2nx.com/features) | Cosa aggiunge PKP2NX, con immagini dell'app delle impostazioni |
| [Guida al gioco Pokopia](https://pkp2nx.com/guide) | Una guida gratuita: abilità, habitat, creazione, cibo, eventi |
| [Aiuto e FAQ](https://pkp2nx.com/help) | Risposte a domande e problemi comuni |
| [Prestazioni](https://pkp2nx.com/performance) | Tutte le misurazioni, con grafici e impostazioni usate |
| [Test](https://pkp2nx.com/testing) | Test da ripetere sulla tua console, e come segnalarli |


<a id="whats-new-in-pkp131"></a>
## Community

Unisciti al Discord NX2NX1 su [discord.pkp2nx.com](https://discord.pkp2nx.com): un server di studio e ricerca sul porting di giochi NX2 (Switch 2) su NX1 (Switch 1), soprattutto per i fork di Ounce2NX come questo. Segnalazioni di bug, risultati dei test e presentazioni dei fork sono benvenuti. Ti serve la tua copia del gioco, ottenuta legalmente. Lì non sono ammessi file del gioco, chiavi, dump o richieste di pirateria.

### Aiuta PKP2NX a crescere

- **Entra nel Discord** per aiuto con l'installazione, annunci delle nuove versioni e altri giocatori con cui parlare.
- **Metti una stella al progetto** su GitHub (il pulsante ☆ Star in alto a destra in questa pagina).
- **Dillo a un amico** che gioca a Pokopia su Switch 1: mandagli [pkp2nx.com](https://pkp2nx.com/).
- **Mostra cosa hai fatto:** uno screenshot o una clip della tua isola con PKP2NX, nel Discord.
- **Invia un risultato di test o una segnalazione di errore** ([come](https://pkp2nx.com/testing)). Ogni segnalazione migliora la prossima versione.

## Novità di PKP1.3.2

PKP1.3.2 si installa sulla Switch (app PKP2NX, **System → Updates**) o con
l'app desktop, senza ricostruire nulla. Sei ancora su PKP1.2.3 o precedente?
Fai prima, una volta, i [passaggi di PKP1.3](#updating-to-pkp13) con l'app
desktop, così il tuo salvataggio può crescere.

- **Pacchetti lingua della community:** una traduzione dei fan fatta come mod
  RomFS si può copiare nella cartella `langpack` del gioco. PKP2NX non include
  traduzioni. Vedi [docs/language-packs.md](docs/language-packs.md).
- **Mystery Gift dai tuoi file regalo**, con Online events attivo. PKP2NX non
  contiene regali.
- **Copy to the console controlla prima il dump** e rifiuta quello la cui
  copia non è mai finita ([#2](../../issues/2)).
- **Scheda Testing** ([#4](../../issues/4)): Learn all moves sblocca anche
  Jump, Dive e i potenziamenti del cibo; nuove righe **Unlock emotes and photo
  styles** e **Complete the catalog** (ricette, Pokédex, habitat, cucina).
  Fai prima un backup del salvataggio.
- **Link alla community** del server Discord in entrambe le app.

Gli sviluppatori di PKP2NX non hanno ancora provato niente di tutto questo su
una console: lo provano i giocatori. Se qualcosa va storto, invia il tuo log.

Elenco completo (in inglese): [CHANGELOG.md](CHANGELOG.md#pkp132).

<a id="updating-to-pkp13"></a>
## Aggiornare a PKP1.3

PKP1.3 lascia crescere il tuo salvataggio quanto serve al gioco invece di
fermarsi a 64 MiB, la causa dei salvataggi che fallivano una volta pieni
([#5](../../issues/5)). Le nuove dimensioni fanno parte del titolo installato,
quindi **ricrea il titolo una volta e reinstallalo**. Il tuo salvataggio resta.
Fai comunque prima un backup con **JKSV**.

| Usi | Fai così |
|---|---|
| **App desktop 1.2.3 o più recente** (Windows, Linux, Mac) | Avvia l'app e accetta l'aggiornamento. Apri **Games → Pokopia** (**Dump** da PKP1.4-pre2 in poi), crea il **title** (risulta da fare), premi **Copy the title only**, poi installa `/switch/pkp2nx/install/Pokopia.nsp` sulla Switch con il tuo installer NSP. |
| **App desktop precedente alla 1.2.3** | Scarica l'app da [Releases](../../releases/latest), avviala, poi gli stessi passi. |
| **Solo la Switch** (System → Updates) | Ti dice che questo aggiornamento richiede il PC: fai una volta i passi dell'app desktop. Gli aggiornamenti successivi si installano di nuovo dalla Switch. |
| **Riga di comando** | `git pull`, `make game PROFILE=games/pokopia`, `sdftp.py push-settings` e `push-game games/pokopia`, poi installa il titolo. |
| **Nuovo su PKP2NX** | Niente di più: l'[Avvio rapido](#quick-start) crea già il titolo con la correzione. |


## Novità di PKP1.3

- **Il tuo salvataggio può crescere** quanto serve al gioco (vedi sopra), e si
  usa meno memoria durante caricamento e salvataggio.
- **La scheda Testing** nelle **Settings** del gioco resta, **spenta di
  default**: attiva **Testing features** per vederla. Building time skip,
  Finish crafting now, Auto-stack, Weather, Text speed,
  Time of day, Faster walking, Complete item list, Learn all moves, Max
  friendship, Unlock emotes and photo styles, Complete the catalog, Longer days e Add an item. Fai un backup con JKSV prima di
  usarle e allega il tuo log (`/switch/pkp2nx/games/pokopia/logs/last.log`)
  alle segnalazioni.
- **Editor di salvataggi:** ruote delle mosse e delle reazioni, Dive e bonus
  del cibo, e sblocco di singole voci del catalogo.
- Correzioni: Text speed, Faster walking e Longer days ora vengono compilati e
  attivati correttamente; rilevamento di ffmpeg su Mac ([#3](../../issues/3));
  le copie via FTP non si fermano più su "File exists".

Elenco completo (in inglese): [CHANGELOG.md](CHANGELOG.md#pkp13).


### Cosa ti serve

- Una Switch 1 con Atmosphère, patch delle firme e un installer NSP
- Firmware: PKP2NX è testato sulla versione 22.5.0. Sull'unica console provata
  con la 19.0.1, il gioco non si è avviato
- Il tuo dump del gioco: le cartelle `exefs` e `romfs`, oppure un file `.nup`.
  Se puoi, usa la versione 3.0.0: con la 2.0.1a non ci sono mod, né schede
  aggiuntive nel menu Settings del gioco, né aggiornamenti dalla console
- Le chiavi della tua console (`prod.keys`)
- Un PC con Windows x64 (Linux in WSL2 come alternativa), Linux, oppure un Mac con chip Apple
- Un modo per copiare file sulla scheda SD: un'app FTP sulla Switch, USB o un
  lettore di schede
- ffmpeg, un programma gratuito che l'app usa per ridurre i video di Pokopia:
  vedi la [guida ai video](docs/movies.md) (circa 5 minuti). Su Windows,
  PKP1.2.2 e successivi includono il proprio ffmpeg: lì salta questo passo.


<a id="quick-start"></a>
### Avvio rapido

1. Scarica l'app desktop da [Releases](../../releases/latest) o dalla
   [guida all'installazione](https://pkp2nx.com/install):
   `PKP2NX-windows-x86_64.zip` (Windows), `PKP2NX-x86_64.AppImage` (Linux) o
   `PKP2NX-macos-arm64.zip` (Mac con chip Apple). Avviala (note per ogni
   sistema più sotto).
2. In **Setup**, scegli il tuo file delle chiavi.
3. In **Console**, scegli come raggiungere la scheda SD (FTP, USB o una
   cartella della scheda SD) e prova la connessione.
4. In **Games** (**Dump** da PKP1.4-pre2 in poi), apri il tuo gioco e segui i passi: scegli il dump, crea il
   titolo, crea il pacchetto shader e il pacchetto video, copia tutto sulla
   console. Il pacchetto video richiede ffmpeg: la
   **[guida ai video](docs/movies.md)** spiega come ottenerlo (su Windows,
   PKP1.2.2 e successivi includono il proprio).
5. Sulla Switch, installa `/switch/pkp2nx/install/<Name>.nsp` con il tuo
   installer NSP (su un'installazione precedente a PKP1.2,
   `/switch/ounce2nx/install/` finché la cartella non viene rinominata). Poi
   avvia il gioco dal menu HOME.

Le impostazioni di ogni gioco sono nell'app **PKP2NX** nel menu homebrew; da
PKP1.2 in poi, la stessa app installa gli aggiornamenti successivi
(**System → Updates**). Nuovo al custom firmware? Leggi prima la
**[guida per principianti](docs/setup-guide.md)** (in inglese). Spostare un
salvataggio da un emulatore, da una versione PC o da un'altra console:
**[Moving your save](docs/save-transfer.md)**. Copiare i file a mano:
[docs/usage.md](docs/usage.md#copying-by-hand).
Pacchetti lingua della community (traduzioni dei fan, non testati da
PKP2NX, non inclusi): [docs/language-packs.md](docs/language-packs.md) (in inglese).

<details>
<summary><strong>Note per Windows</strong></summary>

1. Scarica `PKP2NX-windows-x86_64.zip` da [Releases](../../releases) ed
   estrailo in un percorso semplice, solo con caratteri ASCII (per esempio
   `C:\PKP2NX`, senza spazi né lettere accentate nel percorso).
2. Avvia `bin\pkp2nx-gui.exe`. Se Windows Defender SmartScreen avvisa di
   un'app non firmata, fai clic su **Ulteriori informazioni** -> **Esegui comunque**.
3. Usa **FTP**, **USB (MTP)** o una **cartella della scheda SD** in **Console**.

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
3. Apri `PKP2NX.app`. Usa **FTP** o una **cartella della scheda SD** in
   **Console** (macOS non ha un driver MTP integrato per la copia via USB).

</details>


## FAQ

**Come aggiorno PKP2NX?**
Apri l'app PKP2NX nel menu homebrew, poi **System → Updates**. Installa
aggiornamenti firmati senza il PC. Se arrivi da PKP1.1, installa prima una
volta PKP1.2 con l'app desktop. **PKP1.3 è l'eccezione:** serve l'app desktop
una volta per ricreare il titolo ([Aggiornare a PKP1.3](#updating-to-pkp13)).

**Devo fare qualcosa per PKP1.3?**
Sì, una volta: ricrea il titolo con l'app desktop e reinstallalo, così il tuo
salvataggio può superare i 64 MiB. Il tuo salvataggio resta. Passi per ogni
caso: [Aggiornare a PKP1.3](#updating-to-pkp13).

**Il salvataggio è fallito con "not enough free storage space".**
È il limite di 64 MiB che PKP1.3 toglie ([#5](../../issues/5)). Fai un backup
con JKSV, poi aggiorna e ricrea il titolo come sopra.

**Un aggiornamento ha peggiorato le cose. Come torno indietro?**
**System → Updates → Undo last update** rimette i file precedenti, finché non
premi **Keep this update**. Se l'app delle impostazioni non parte proprio,
apri l'app separata **PKP2NX Rescue** nel menu homebrew.

**Il gioco mostra una schermata nera e torna al menu HOME.**
Da PKP1.2.1 la Switch ti avvisa quando mancano file del gioco sulla scheda SD:
esegui di nuovo **Copy to the console** nell'app desktop. Se lo schermo resta
solo nero, la console non ha ancora il pacchetto shader: crealo e copialo.

**L'orologio del gioco o un evento parte con ore di differenza.**
Imposta la riga **Time zone** nella scheda Time del menu Mods sul fuso orario
della tua console (PKP1.2 e successivi, versione 3.0.0 del gioco).

**Funziona in dock? Su una OLED?**
Nessuno dei due è provato. È provato in modalità portatile su una Switch V1 e
una Switch Lite.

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
