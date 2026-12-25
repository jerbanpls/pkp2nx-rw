<!-- i18n source: 3ad0a0e883eeca9bff7334d652aeec227331785895409fccfb1410a126e381b8 -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/badge/release-latest-2ea44f)](../../releases/latest)
[![Downloads](https://img.shields.io/badge/downloads-all%20releases-blue)](../../releases)
[![Star this project](https://img.shields.io/badge/%E2%98%86-star%20this%20project-gold)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> Esta es una traducción de las partes del [README en inglés](README.md) pensadas para jugadores. Si algo no coincide, vale el texto en inglés. Las partes técnicas (compilar, mods, detalles técnicos, créditos, licencia) están solo en el [README en inglés](README.md).

PKP2NX ejecuta **Pokopia** de forma nativa en una Switch 1, a partir de
tu propio dump del juego. Nació a partir de [Ounce2NX](https://github.com/traumzip/Ounce2NX),
de traumzip, está hecho solo para Pokopia (3.0.0 y 2.0.1a) y agrega Link Play en Switch 1
(`ldn_mitm`), Cloud Islands en red local alojadas por ti, mods (3.0.0), un editor de
partidas y actualizaciones desde la consola. Los eventos del juego también
funcionan, y el viaje en el tiempo del propio menú Settings del juego (3.0.0) hasta puede llevarte a
eventos pasados. Debes tener el juego y aportar tu propio dump; no se incluyen
datos del juego.

**Versión más reciente: [PKP1.3.2](../../releases/latest)** ·
**Sitio web: [pkp2nx.com](https://pkp2nx.com/)** ·
**[Reportar un error](../../issues)**

Si PKP2NX te funciona, **dale una estrella al proyecto** (el botón ☆ Star
arriba a la derecha de esta página). Es gratis y ayuda a otros jugadores de
Pokopia a encontrar PKP2NX.


## Sitio web

| Página | Qué contiene |
|---|---|
| [Guía de instalación](https://pkp2nx.com/install) | Paso a paso, y la lista de descargas de cada versión |
| [Requisitos](https://pkp2nx.com/requirements) | Lo que necesitas en la consola y en la PC |
| [Funciones](https://pkp2nx.com/features) | Lo que agrega PKP2NX, con imágenes de la app de ajustes |
| [Guía del juego Pokopia](https://pkp2nx.com/guide) | Una guía gratis para jugadores: habilidades, hábitats, fabricación, comida, eventos |
| [Ayuda y preguntas frecuentes](https://pkp2nx.com/help) | Respuestas a preguntas y problemas comunes |
| [Rendimiento](https://pkp2nx.com/performance) | Todas las mediciones, con gráficas y los ajustes usados |
| [Pruebas](https://pkp2nx.com/testing) | Pruebas para repetir en tu consola y cómo reportarlas |


<a id="whats-new-in-pkp131"></a>
## Comunidad

Únete al Discord de NX2NX1 en [discord.pkp2nx.com](https://discord.pkp2nx.com): un servidor de estudio e investigación sobre cómo portar juegos de NX2 (Switch 2) a NX1 (Switch 1), principalmente para forks de Ounce2NX como este. Los reportes de errores, los resultados de pruebas y las presentaciones de forks son bienvenidos. Necesitas tu propia copia del juego, obtenida legalmente. Allí no se permiten archivos del juego, claves, dumps ni pedidos de piratería.

### Ayuda a que PKP2NX crezca

- **Únete al Discord** para recibir ayuda con la instalación, avisos de nuevas versiones y otros jugadores con quienes hablar.
- **Dale una estrella al proyecto** en GitHub (el botón ☆ Star arriba a la derecha de esta página).
- **Cuéntale a un amigo** que juega Pokopia en una Switch 1: mándale [pkp2nx.com](https://pkp2nx.com/).
- **Muestra lo que hiciste:** una captura o un clip de tu isla corriendo en PKP2NX, en el Discord.
- **Envía un resultado de prueba o un reporte de error** ([cómo](https://pkp2nx.com/testing)). Cada reporte mejora la próxima versión.

## Novedades de PKP1.3.2

PKP1.3.2 se instala en la Switch (app PKP2NX, **System → Updates**) o con la
app de escritorio, sin nada que volver a generar. ¿Sigues en PKP1.2.3 o una
anterior? Primero haz una vez los [pasos de PKP1.3](#updating-to-pkp13) con la
app de escritorio, para que tu partida guardada pueda crecer.

- **Paquetes de idioma de la comunidad:** una traducción de fans hecha como mod
  de RomFS se puede copiar a la carpeta `langpack` del juego. PKP2NX no incluye
  traducciones. Consulta [docs/language-packs.md](docs/language-packs.md).
- **Mystery Gift con tus propios archivos de regalo**, con Online events
  activado. PKP2NX no contiene regalos.
- **Copy to the console revisa primero el dump** y rechaza uno cuya copia
  nunca terminó ([#2](../../issues/2)).
- **Pestaña Testing** ([#4](../../issues/4)): Learn all moves también
  desbloquea Jump, Dive y los potenciadores de comida; filas nuevas **Unlock
  emotes and photo styles** y **Complete the catalog** (recetas, Pokédex,
  hábitats, cocina). Haz antes una copia de seguridad de tu partida.
- **Enlace a la comunidad** del servidor de Discord en ambas apps.

Los desarrolladores de PKP2NX aún no han probado nada de esto en una consola:
lo prueban los jugadores. Si algo sale mal, envía tu registro.

Lista completa (en inglés): [CHANGELOG.md](CHANGELOG.md#pkp132).

<a id="updating-to-pkp13"></a>
## Actualizar a PKP1.3

PKP1.3 deja que tu partida guardada crezca según lo necesite el juego, en vez
de quedarse en 64 MiB, que era la causa de que el guardado fallara al llenarse
([#5](../../issues/5)). Los nuevos tamaños son parte del título instalado, así
que **vuelve a generar el título una vez e instálalo de nuevo**. Tu partida se
conserva. Aun así, haz primero una copia de seguridad con **JKSV**.

| Usas | Haz esto |
|---|---|
| **App de PC 1.2.3 o más nueva** (Windows, Linux, Mac) | Abre la app y acepta la actualización. Abre **Games → Pokopia** (**Dump** a partir de PKP1.4-pre2), genera el **title** (aparece como pendiente), presiona **Copy the title only** e instala `/switch/pkp2nx/install/Pokopia.nsp` en la Switch con tu instalador de NSP. |
| **App de PC anterior a 1.2.3** | Descarga la app desde [Releases](../../releases/latest), ábrela y sigue los mismos pasos. |
| **Solo la Switch** (System → Updates) | Te dice que esta actualización necesita la PC: haz una vez los pasos de la app de PC. Las siguientes actualizaciones se instalan otra vez desde la Switch. |
| **Línea de comandos** | `git pull`, `make game PROFILE=games/pokopia`, `sdftp.py push-settings` y `push-game games/pokopia`, luego instala el título. |
| **Nuevo en PKP2NX** | Nada extra: el [Inicio rápido](#quick-start) ya genera el título con la corrección. |


## Novedades de PKP1.3

- **Tu partida puede crecer** según lo necesite el juego (ver arriba), y se usa
  menos memoria al cargar y guardar.
- **La pestaña Testing** en el propio **Settings** del juego se queda,
  **apagada por defecto**: activa **Testing features** para verla. Building
  time skip, Finish crafting now, Auto-stack, Weather,
  Text speed, Time of day, Faster walking, Complete item list, Learn all moves,
  Max friendship, Unlock emotes and photo styles, Complete the catalog, Longer days y Add an item. Haz una copia de seguridad con
  JKSV antes de usarlas y envía tu registro
  (`/switch/pkp2nx/games/pokopia/logs/last.log`) con tus reportes.
- **Editor de partidas:** ruedas de movimientos y de reacciones, Dive y
  potenciadores de comida, y desbloqueo de entradas sueltas del catálogo.
- Correcciones: Text speed, Faster walking y Longer days ahora se compilan y se
  activan correctamente; detección de ffmpeg en Mac ([#3](../../issues/3)); las
  copias por FTP ya no se detienen en "File exists".

Lista completa (en inglés): [CHANGELOG.md](CHANGELOG.md#pkp13).


### Qué necesitas

- Una Switch 1 con Atmosphère, parches de firma y un instalador de NSP
- Firmware: PKP2NX está probado en la versión 22.5.0. En la única consola que
  probamos con 19.0.1, el juego no arrancó
- Tu propio dump del juego: sus carpetas `exefs` y `romfs`, o un archivo `.nup`.
  Si puedes, usa la versión 3.0.0: con la 2.0.1a no hay mods, ni pestañas extra
  en el menú Settings del juego, ni actualizaciones desde la consola
- Las claves de tu consola (`prod.keys`)
- Una PC con Windows x64 (Linux en WSL2 es la alternativa), Linux, o una Mac con Apple silicon
- Una forma de copiar archivos a la tarjeta SD: una app de FTP en la Switch,
  USB o un lector de tarjetas
- ffmpeg, un programa gratis que la app usa para reducir los videos de
  Pokopia: mira la [guía de videos](docs/movies.md) (unos 5 minutos). En
  Windows, PKP1.2.2 y posteriores traen su propio ffmpeg: ahí sáltate esto.


<a id="quick-start"></a>
### Inicio rápido

1. Descarga la app de PC desde [Releases](../../releases/latest) o la
   [guía de instalación](https://pkp2nx.com/install):
   `PKP2NX-windows-x86_64.zip` (Windows), `PKP2NX-x86_64.AppImage` (Linux) o
   `PKP2NX-macos-arm64.zip` (Mac con Apple silicon). Ábrela (notas para cada
   sistema abajo).
2. En **Setup**, elige tu archivo de claves.
3. En **Console**, elige cómo llegar a la tarjeta SD (FTP, USB o una carpeta
   de tarjeta SD) y prueba la conexión.
4. En **Games** (**Dump** a partir de PKP1.4-pre2), abre tu juego y sigue sus pasos: elige el dump, genera el
   título, genera el paquete de shaders y el paquete de videos, copia todo a la
   consola. El paquete de videos necesita ffmpeg: la
   **[guía de videos](docs/movies.md)** explica cómo conseguirlo (en Windows,
   PKP1.2.2 y posteriores traen el suyo).
5. En la Switch, instala `/switch/pkp2nx/install/<Name>.nsp` con tu instalador
   de NSP (en una instalación hecha antes de PKP1.2, `/switch/ounce2nx/install/`
   hasta que se renombre la carpeta). Luego abre el juego desde el menú
   principal.

Los ajustes de cada juego están en la app **PKP2NX** del menú homebrew; desde
PKP1.2, esa misma app instala las siguientes actualizaciones
(**System → Updates**). ¿Nuevo en el custom firmware? Lee primero la
**[guía de configuración para principiantes](docs/setup-guide.md)** (en inglés).
Para traer una partida desde un emulador, una versión de PC u otra consola:
**[Moving your save](docs/save-transfer.md)**. Para copiar los archivos a mano:
[docs/usage.md](docs/usage.md#copying-by-hand).
Paquetes de idioma de la comunidad (traducciones de fans, no probados por
PKP2NX, no incluidos): [docs/language-packs.md](docs/language-packs.md) (en inglés).

<details>
<summary><strong>Notas para Windows</strong></summary>

1. Descarga `PKP2NX-windows-x86_64.zip` desde [Releases](../../releases) y
   extráelo en una ruta sencilla, solo con caracteres ASCII (por ejemplo
   `C:\PKP2NX`, sin espacios ni acentos en la ruta).
2. Ejecuta `bin\pkp2nx-gui.exe`. Si Windows Defender SmartScreen avisa de una
   app sin firmar, haz clic en **Más información** -> **Ejecutar de todas formas**.
3. Usa **FTP**, **USB (MTP)** o una **carpeta de tarjeta SD** en **Console**.

</details>

<details>
<summary><strong>Windows con WSL2 (alternativa)</strong></summary>

Si la app de Windows te da problemas, ejecuta el AppImage de Linux en WSL2 con
Ubuntu.

- La ventana necesita los controladores de OpenGL:
  `sudo apt install libgl1-mesa-dri`
- Los diálogos de archivos necesitan zenity: `sudo apt install zenity`. Sin
  él, escribes la ruta. Una ruta de Windows como `D:\switch\prod.keys` también
  funciona.
- Recodificar los videos necesita ffmpeg: `sudo apt install ffmpeg` ([guía de videos](docs/movies.md))
- WSL2 recibe la mitad de la memoria de tu PC. Si al generar el paquete de
  shaders se acaba la memoria, dale más a WSL2 en la configuración de WSL y
  reinícialo con `wsl --shutdown`.
- Guarda tu dump en el sistema de archivos de Linux, por ejemplo en tu
  carpeta personal. Leer desde `/mnt/c` es lento.
- La copia por USB está probada en Linux, no en WSL2.

</details>

<details>
<summary><strong>Notas para Linux</strong></summary>

Haz ejecutable el AppImage una vez y luego ábrelo:

```bash
chmod +x PKP2NX-x86_64.AppImage
./PKP2NX-x86_64.AppImage
```

</details>

<details>
<summary><strong>Notas para macOS (Apple silicon)</strong></summary>

> Requiere una Mac con Apple silicon (arm64) con macOS 13 o posterior. La
> descarga para Mac puede llegar un poco después de los archivos de Windows y
> Linux, cuando GitHub no tiene una máquina Mac libre. Nadie ha reportado aún
> sobre una Mac real: los reportes son bienvenidos.

1. Descarga `PKP2NX-macos-arm64.zip` desde [Releases](../../releases) y
   descomprímelo (deja `PKP2NX.app` en `~/Downloads` o `/Applications`).
2. Como la app solo tiene firma ad-hoc, quita la cuarentena de macOS una vez
   en Terminal antes de abrirla por primera vez:

   ```bash
   xattr -cr ~/Downloads/PKP2NX.app
   ```

   *(Si moviste `PKP2NX.app` a `/Applications`, ejecuta
   `xattr -cr /Applications/PKP2NX.app`.)*
3. Abre `PKP2NX.app`. Usa **FTP** o una **carpeta de tarjeta SD** en
   **Console** (macOS no trae controlador MTP para copiar por USB).

</details>


## Preguntas frecuentes

**¿Cómo actualizo PKP2NX?**
Abre la app PKP2NX en el menú homebrew y entra a **System → Updates**. Instala
actualizaciones firmadas sin la PC. Si vienes de PKP1.1, instala primero
PKP1.2 una vez con la app de PC. **PKP1.3 es la excepción:** necesita la app
de PC una vez para volver a generar el título
([Actualizar a PKP1.3](#updating-to-pkp13)).

**¿Tengo que hacer algo para PKP1.3?**
Sí, una vez: vuelve a generar el título con la app de PC e instálalo de nuevo,
para que tu partida pueda pasar de 64 MiB. Tu partida se conserva. Pasos para
cada caso: [Actualizar a PKP1.3](#updating-to-pkp13).

**Mi partida falló con "not enough free storage space".**
Es el límite de 64 MiB que PKP1.3 elimina ([#5](../../issues/5)). Haz una
copia de seguridad con JKSV, luego actualiza y vuelve a generar el título como
arriba.

**Una actualización empeoró las cosas. ¿Cómo vuelvo atrás?**
**System → Updates → Undo last update** devuelve los archivos anteriores,
hasta que presiones **Keep this update**. Si la app de ajustes ni siquiera
abre, abre la app aparte **PKP2NX Rescue** en el menú homebrew.

**El juego muestra una pantalla negra y regresa al menú Home.**
Desde PKP1.2.1, la Switch avisa cuando faltan archivos del juego en la tarjeta
SD: vuelve a ejecutar **Copy to the console** en la app de PC. Si la pantalla
solo se queda negra, la consola aún no tiene paquete de shaders: genéralo y
cópialo.

**El reloj del juego o un evento empieza con horas de diferencia.**
Ajusta la fila **Time zone** en la pestaña Time del menú Mods a la zona
horaria de tu consola (PKP1.2 y posteriores, versión 3.0.0 del juego).

**¿Funciona en el dock? ¿En una OLED?**
Ninguno de los dos está probado. Está probado en modo portátil en una Switch
V1 y una Switch Lite.

**¿Funciona con el firmware original?**
No. El juego se instala como un NSP sin firmar, que necesita Atmosphère con
parches de firma.

**¿Por qué necesito las claves de mi consola?**
Solo para empaquetar el título (NSP) en tu PC. Nunca compartas tus claves.

**¿Dónde consigo el juego, las claves o un dump?**
Aquí no. Usa solo dumps de juegos que tengas, en una consola que sea tuya. Las
solicitudes de archivos del juego, claves o dumps se cierran.

**¿Qué es PKPal y funciona con PKP2NX?**
PKPal es un proyecto aparte de la misma persona, para Linux, Android, Windows y
macOS. Los dos funcionan juntos: PKPal admite partidas guardadas estándar de
PKP2NX (haz antes una copia de seguridad), y desde PKP1.4-pre1 y PKPal
1.0.0-pre1 pueden visitarse por Link Play en la red de casa. Probado entre una
Switch V1 y un teléfono Android, en ambos sentidos, con una versión de
desarrollo. Solo necesitas el del dispositivo en el que juegas. En qué se basa
PKPal, y su sitio web: [PKPal en la página de ayuda](https://pkp2nx.com/help#faq-14-pkpal)
(en inglés).

Más respuestas: [Ayuda y preguntas frecuentes en el sitio web](https://pkp2nx.com/help) y
[docs/faq.md](docs/faq.md) (en inglés).


## Aviso legal

Usa solo dumps de juegos que tengas, en una consola que sea tuya.

PKP2NX no contiene archivos del juego, claves, certificados ni código de
Nintendo. Tus claves se quedan en tu PC y solo se usan para empaquetar el
título. Lo que generas a partir de tu dump (títulos, paquetes de shaders,
paquetes de videos) contiene datos del juego, así que no lo compartas.

El soporte de Cloud Islands alojadas por ti es estrictamente para jugar en una
red local privada, en hardware que tú controlas; no se conecta a los servicios
en línea oficiales de Nintendo ni evade baneos de consola. Mantén los
servidores de Nintendo bloqueados en emuMMC (`127.0.0.1 *nintendo*`).

Las preguntas sobre cómo conseguir juegos, claves o dumps se cerrarán.

PKP2NX es un proyecto independiente. No está afiliado, respaldado ni
patrocinado por Nintendo, Creatures Inc., GAME FREAK inc. ni The Pokémon
Company. Nintendo Switch es una marca registrada de Nintendo. Pokémon, Pokopia
y otros nombres de juegos y empresas son marcas de sus respectivos dueños; se
usan aquí solo para decir con qué juegos funciona PKP2NX. Las capturas de
pantalla muestran las pantallas de ajustes del propio PKP2NX, dibujadas con
una fuente de código abierto; no contienen arte del juego.
