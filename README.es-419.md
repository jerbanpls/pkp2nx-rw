<!-- i18n source: 4926f71548599d68cd2e4ced3a2234158ed75f6d11dffab963053f8171b04530 -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/badge/release-latest-2ea44f)](../../releases/latest)
[![Downloads](https://img.shields.io/badge/downloads-all%20releases-blue)](../../releases)
[![Star this project](https://img.shields.io/badge/%E2%98%86-star%20this%20project-gold)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> Esta es una traducción de las partes del [README en inglés](README.md) pensadas para jugadores. Si algo no coincide, vale el texto en inglés. Las partes técnicas (compilar, mods, detalles técnicos, créditos, licencia) están solo en el [README en inglés](README.md).

PKP2NX ejecuta **Pokopia** de forma nativa en una Switch 1, a partir de tu propio dump
del juego. Está hecho solo para Pokopia (versiones 3.0.0 y 2.0.1a del juego). Agrega
Link Play en el Wi-Fi de tu casa, Cloud Islands alojadas por ti, mods, copias de
seguridad de tus partidas, un editor de partidas y actualizaciones directamente en la
consola. Debes tener el juego y aportar tu propio dump. No se incluyen datos del juego.

PKP2NX nació a partir de [Ounce2NX](https://github.com/traumzip/Ounce2NX), de traumzip,
y desde entonces se reescribió con código propio.

<p align="center">
  <img alt="Logo de PKPal2NX" src="docs/img/logo.png" width="640">
</p>

**Versión más reciente: [PKP1.5](../../releases/latest)** ·
**Sitio web: [pkp2nx.com](https://pkp2nx.com/)** ·
**[Reportar un error](../../issues)**

Si PKP2NX te funciona, **dale una estrella al proyecto** (el botón ☆ Star
arriba a la derecha de esta página). Es gratis y ayuda a otros jugadores de
Pokopia a encontrar PKP2NX.

## Las apps

PKP2NX tiene tres apps. Para jugar necesitas las dos primeras. La app para teléfono es opcional.

| App | Dónde funciona | Para qué sirve |
|---|---|---|
| **App de escritorio** | Windows, Mac o Linux | Prepara Pokopia a partir de tu propio dump, genera el paquete de shaders y copia todo a tu Switch. También puede guardar copias de los respaldos de tus partidas en tu computadora. **Empieza aquí.** |
| **App PKP2NX** | Tu Switch | Instala el título del juego, cambia los ajustes de gráficos, respalda y edita partidas, configura Link Play y Cloud Islands, y descarga actualizaciones. |
| **[App para teléfono (beta)](docs/phone-app.md)** | Android | Genera el paquete de shaders en tu teléfono, para que tu computadora no tenga que hacer el paso más largo. Aun así necesitas una computadora una vez, para el título del juego. |

Los mods y los trucos están en el menú **Settings** del propio juego, no en estas apps.

Más (en inglés): [App de escritorio](docs/gui.md) · [Ajustes en la Switch](docs/settings.md) · [App para teléfono](docs/phone-app.md)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/switch-home-dark.png">
  <img alt="La app PKP2NX en la Switch, con mosaicos para Graphics Settings, Saves, Extras, Something Wrong y App Settings" src="docs/img/switch-home.png">
</picture>

## Sitio web

| Página | Qué contiene |
|---|---|
| [Guía de instalación](https://pkp2nx.com/install) | Paso a paso, y la lista de descargas de cada versión |
| [Requisitos](https://pkp2nx.com/requirements) | Lo que necesitas en la consola y en la PC |
| [Funciones](https://pkp2nx.com/features) | Lo que agrega PKP2NX, con imágenes de ambas apps |
| [Guía del juego Pokopia](https://pkp2nx.com/guide) | Una guía gratis para jugadores: habilidades, hábitats, fabricación, comida, eventos |
| [Ayuda y preguntas frecuentes](https://pkp2nx.com/help) | Respuestas a preguntas y problemas comunes |
| [Rendimiento](https://pkp2nx.com/performance) | Todas las mediciones, con gráficas y los ajustes usados |
| [Pruebas](https://pkp2nx.com/testing) | Pruebas para repetir en tu consola y cómo reportarlas |

## Comunidad

Únete al Discord de NX2NX1 en [discord.pkp2nx.com](https://discord.pkp2nx.com): un servidor de estudio e investigación sobre cómo portar juegos de NX2 (Switch 2) a NX1 (Switch 1), principalmente para forks de Ounce2NX como este. Los reportes de errores, los resultados de pruebas y las presentaciones de forks son bienvenidos. Necesitas tu propia copia del juego, obtenida legalmente. Allí no se permiten archivos del juego, claves, dumps ni pedidos de piratería.

### Ayuda a que PKP2NX crezca

- **Únete al Discord** para recibir ayuda con la instalación, avisos de nuevas versiones y otros jugadores con quienes hablar.
- **Dale una estrella al proyecto** en GitHub (el botón ☆ Star arriba a la derecha de esta página).
- **Cuéntale a un amigo** que juega Pokopia en una Switch 1: mándale [pkp2nx.com](https://pkp2nx.com/).
- **Muestra lo que hiciste:** una captura o un clip de tu isla corriendo en PKP2NX, en el Discord.
- **Envía un resultado de prueba o un reporte de error** ([cómo](https://pkp2nx.com/testing)). Cada reporte mejora la próxima versión.

## Novedades de PKP1.5

- **Paquete de shaders mucho más pequeño:** cerca de un cuarto del tamaño, con todos los shaders. Un paquete completo pasó de 4.15 GB a 0.97 GB. Los paquetes nuevos ya son pequeños. Si tienes uno anterior, la app de escritorio lo reduce la próxima vez que copies a tu Switch. [Detalles (en inglés)](docs/faq.md#can-the-shader-pack-be-smaller).
- **Lighter Shaders hace más:** la iluminación y la imagen final ahora le dan menos trabajo al chip gráfico. Está activado para jugadores nuevos. Si ya juegas, queda como lo tenías. [Qué hace y por qué (en inglés)](docs/settings.md#lighter-shaders).
- **Vanilla Mode (modo original):** juega Pokopia tal como vino, sin mods, trucos ni pestañas extra. Actívalo en **Extras**, o en la app de escritorio en **Settings → Open Setup**.
- **Paquetes de shaders en tu teléfono Android (beta):** ¿no tienes computadora para el paso largo? La nueva app PKP2NX para teléfono crea el paquete a partir de tu propio dump. No tiene acceso a internet y nunca pide las claves de la consola. Aun así necesitas una computadora una vez, para el título del juego. [Cómo funciona (en inglés)](docs/phone-app.md).
- **Eventos hasta fines de 2027:** cinco eventos más del calendario del propio juego están en la pestaña **Time**. El primero es el Hide-and-Sneak Contest de enero.
- **Actualizaciones más seguras en Windows:** la app ya no se detiene a la mitad cuando un antivirus retiene un archivo.
- **Correcciones menores:** las copias por USB avisan antes cuando la Switch no recibe nada, las copias con la versión 2.0.1a del juego ya no se detienen, y Extra Memory es más seguro en consolas de 8 GB.

### Nuevos mods para probar

Todos están desactivados. En el juego, abre **Settings → Testing**, activa **Testing Features** y luego los que quieras. Necesitan la versión 3.0.0 del juego. [Qué hace cada uno (en inglés)](docs/settings.md).

| Para | Mods |
|---|---|
| **Construir** | Building Camera, Free Building, Undo Last Block, Look-At Info |
| **Moverse** | Auto-Run, Minimap, Resident Finder, Pokedex Teleport, Go Home When Stuck |
| **Llevar la cuenta** | Daily Checklist, Achievements, What's Missing, Item Finder, Legendary Tracker |
| **Guardar** | Cheaters Chest, Bigger Portal Pod, Bigger Stacks |
| **Imágenes y colores** | Free Photo Camera, Hide Screen Info, Camera Distance, Color Presets, Colorblind Assist |
| **Diversión** | Play as a Resident, Resident Battle, Your Own Music |
| **Trucos** | Free Crafting, Gathering Boost, Longer Food Power-Ups |

**Bigger Stacks:** desactívalo y revisa que ninguna pila pase de 99 antes de usar Link Play o de usar la partida sin PKP2NX. El propio juego recorta a 99 las pilas más grandes.

<details>
<summary><b>Novedades de PKP1.4.1 a PKP1.4.4</b></summary>

#### PKP1.4.4

- **Actualizaciones de la app de escritorio en Windows:** El botón **Update Now** funciona a partir
  de esta versión. La app que tienes ahora todavía no puede usarlo, así que [descarga la
  nueva](#updating-to-pkp144) una vez más.
- **Archivos de Frame Generation en la Switch:** Ahora la app PKP2NX también puede crearlos, sin una
  app en la computadora. Sigues necesitando el Lossless.dll de tu propia copia de Lossless Scaling.
  [Pasos (en inglés)](docs/settings.md#experimental-frame-generation-lsfg).
- **Error al cerrar la app:** Si abrías la app PKP2NX desde su propio ícono en el menú HOME, a veces
  aparecía un error al cerrarla. Ya está corregido.
- **Puntería con mouse USB:** El bloque marcado quedaba lejos del cursor. Ahora debería quedar justo
  debajo.

#### PKP1.4.3

- **Link Play con un solo botón:** En la Switch, abre la app PKP2NX, entra a **Extras → Link Play
  Support**, elige **Install** (instalar) y reinicia la consola. El programa que Link Play necesita,
  **ldn_mitm** de spacemeowx2, ahora viene con PKP2NX.
- **Configuración fácil de Cloud Islands:** Si tienes tu propio servidor de islas, entra a **Extras →
  Cloud Islands → Your Island Server** y elige **Find It for Me** (buscarlo por mí). No hay que copiar
  archivos ni reiniciar.
- **Imagen más clara con una 3D Resolution (resolución 3D) más baja:** El suelo y las paredes conservan
  más detalle cuando el juego se dibuja a menos de 1280x720.
- **Todos los mods empiezan apagados para jugadores nuevos:** Elige los tuyos en el juego, en
  **Settings → Mods**. Si ya juegas, tus mods se quedan como están.
- **Box Tabs ya funciona:** Este mod les da páginas extra a las cajas de almacenamiento. Antes nunca se
  activaba.

#### PKP1.4.1

- **Frame Generation (generación de cuadros) más fluida:** casi todos los cuadros adicionales
  llegan ahora a la pantalla. En nuestra prueba en una Switch V1, antes se perdía la mitad. Sigue
  siendo experimental y está desactivada de forma predeterminada.
- **Mejor escalado de imagen (Upscaling):** dos opciones nuevas hacen que una **3D Resolution**
  (resolución 3D) más baja se vea más clara: **SGSR 1**, con los bordes más nítidos, y
  **Catmull-Rom**. **Bilinear + Sharpening** ahora sí aumenta la nitidez de la imagen.
  [Velocidad y cómo obtenerlas](docs/settings.md#upscaling) (en inglés).
- **Editor de partidas guardadas completo:** **PokoHexNX (Beta)** está ahora en **Extras** y
  **Saves**. Cambia tu bolsa, los habitantes, los movimientos, las mejoras y la colección, y
  deshaz cualquier cambio si quieres. Primero hace una copia de seguridad de tu partida y puede
  poner los cambios en el juego por ti.
- **Nombres más claros:** **Picture** ahora se llama **Graphics Settings**, **This App** es **App
  Settings**, **Steady Speed** es **Prioritize Performance**, y **Always Sharp** es **Prioritize
  Graphics**.
- **Mouse USB (experimental):** usa un mouse USB como puntero del juego con la consola en su base.
  Antes, separa los dos Joy-Con de la consola.
- **Custom sigue seleccionado:** la app ya no muestra otra opción después de que seleccionas
  **Custom**.
- **Tres errores del juego corregidos:** puedes cocinar de inmediato en la olla de la fiesta de los
  copos de nieve, puedes volver a quitarle los accesorios al profesor Tangrowth, y el desafío de fotos de 100,000 puntos muestra el número correcto en inglés.

</details>

<details>
<summary><b>Novedades de PKP1.4</b></summary>

- **Reescrito para Pokopia:** el código que empezó como Ounce2NX ahora es nuestro,
  hecho para este único juego. En el camino se corrigieron muchos errores ocultos.
- **Nuevo aspecto:** ambas apps tienen un nuevo diseño con modos claro y oscuro. La
  primera página de la app de escritorio siempre muestra tu siguiente paso.
- **Página Saves:** haz copias de seguridad, restaura y borra partidas en tu Switch sin
  otra app.
- **Instalador integrado:** la app PKP2NX instala el título que genera tu app de
  escritorio, así que ya no necesitas un instalador aparte.
- **Uso compartido del 4.º núcleo de la CPU (4th CPU core sharing, opcional):**
  alrededor de 5% más cuadros por segundo en nuestra Switch Lite y nuestra Switch V1,
  ambas con overclock de CPU a 1224 MHz y GPU a 845 MHz. Desactivado por defecto.
- **Shaders más ligeros (Lighter Shaders, opcional):** menos trabajo para el chip
  gráfico, con las sombras desactivadas. Desactivado por defecto.
  [Qué hace y por qué](docs/settings.md#lighter-shaders) (en inglés).
- **Arranque más rápido y generación de shaders más rápida:** una Switch Lite llegó a la
  pantalla de título en unos 74 segundos en vez de 112. Generar los shaders tomó
  alrededor de 40% menos tiempo en una laptop pequeña con Windows.
- **Pantalla de carga y saltar la pantalla de título:** elige una imagen para el
  arranque o ve directo a tu partida.

</details>

Todos los cambios, correcciones y problemas conocidos están en el
[changelog](CHANGELOG.md#pkp15) (en inglés).

### Problemas conocidos en PKP1.5

- **Actualizar desde PKP1.4.4 en Windows:** PKP1.4.4 todavía tiene el actualizador anterior. Si dice "the app did not close", vuelve a elegir **Update Now**. Si un antivirus retiene un archivo, la actualización puede detenerse a la mitad. En ese caso, [descarga la nueva app](../../releases/latest) y extráela sobre la carpeta de la app.
- **Paquete de shaders más pequeño:** tu Switch puede conservar el paquete grande hasta tu próxima actualización. Mientras **PKP2NX Rescue** pueda recuperar una versión anterior a PKP1.5, esa versión lo necesita.
- **Nuevos mods:** son nuevos, así que primero respalda tu partida. Cuéntanos qué no funciona.
- **Versión 3.0.1 del juego:** Todavía no es compatible. Por ahora, quédate en la 3.0.0.

### En desarrollo

- **Versión 3.0.1 del juego:** Estamos preparando PKP2NX para ella.
- **Rendimiento:** Estamos trabajando para lograr más cuadros por segundo en pueblos con mucha
  actividad.

Los planes pueden cambiar antes del lanzamiento.

<a id="updating-to-pkp15"></a><a id="updating-to-pkp144"></a><a id="updating-to-pkp143"></a><a id="updating-to-pkp142"></a><a id="updating-to-pkp141"></a>
## Actualizar a PKP1.5

Tu partida, tus ajustes y tus shaders se conservan. Respalda primero tu partida: en la app PKP2NX, ve a **Saves → Back Up Now**.

| Tienes | Haz esto |
|---|---|
| **PKP1.4.4** | En la Switch, abre la app PKP2NX y ve a **App Settings → Updates → Check for Update**. Si las actualizaciones están desactivadas, elige primero **Turn Updates On / Off**. Abre la app una vez después de actualizar. En la computadora, abre la app de escritorio y acepta su actualización. |
| **PKP1.4.1 a PKP1.4.3** | Lo mismo. **En Windows, descarga la nueva app de escritorio** desde la [página de versiones](../../releases) y extráela en una carpeta nueva. El botón **Update Now** funciona en Windows a partir de PKP1.4.4. |
| **PKP1.4** | En la Switch, abre la app PKP2NX y entra a **This App → Updates**. Si las actualizaciones están apagadas, elige primero **Turn Updates On / Off**. Después elige **Check for Update**. En Mac y Linux, abre la app de escritorio y acepta su actualización. **En Windows, descarga la nueva app de escritorio** desde la [página de versiones](../../releases) y extráela en una carpeta nueva. El botón **Update Now** funciona en Windows a partir de PKP1.4.4. |
| **PKP1.3 a PKP1.3.2** | En la Switch, abre la app PKP2NX y entra a **System → Updates**. Si las actualizaciones están apagadas, elige primero **Turn Updates On / Off**. Después elige **Check for Update**. En Mac y Linux, abre la app de escritorio y acepta su actualización. **En Windows, descarga la nueva app de escritorio** desde la [página de versiones](../../releases) y extráela en una carpeta nueva. El botón **Update Now** funciona en Windows a partir de PKP1.4.4. |
| **PKP1.3 a PKP1.3.2, y usas Link Play** | Haz el paso de arriba. Luego, en la app de escritorio, selecciona **Prepare Pokopia** y **Copy and Install**. En la Switch, abre la app PKP2NX y selecciona **Install**. Haz esto en cada consola con la que juegues: una consola con el título viejo no puede ver a una con el título nuevo. |
| **PKP1.2.3 o anterior** | <a id="updating-to-pkp13"></a>Sigue primero, una vez, los [pasos de PKP1.3](https://pkp2nx.com/install#update-13). Vuelven a generar el título para que tu partida pueda pasar de 64 MiB. |
| **Versión 2.0.1a del juego** | Actualiza la app de escritorio y luego copia el juego a la consola de nuevo. Las actualizaciones desde la consola necesitan la versión 3.0.0 del juego. |
| **Después, para el paquete más pequeño** | Inicia el juego una vez en tu Switch. Luego, en la app de escritorio, elige **Copy and Install**. |
| **Después, para todo Lighter Shaders** | En la app de escritorio, elige **See Every Step → Shader Pack → Build Again** y luego **Copy and Install**. Tarda unos minutos con un paquete de PKP1.4 o más reciente, y más con uno más antiguo. |
| **Nuevo en PKP2NX** | Empieza con el [Inicio rápido](#quick-start). |

La app llama a esta página **App Settings** a partir de PKP1.4.1, **This App** en PKP1.4 y
**System** antes de eso.

### Qué necesitas

- Una Switch 1 con Atmosphère y parches de firma
- Firmware 22.5.0, la versión en la que se prueba PKP2NX. Con 19.0.1, el juego no
  arrancó en la única consola que probamos
- Tu propio dump del juego: sus carpetas `exefs` y `romfs`, o un archivo `.nup`. Si
  puedes, usa la versión 3.0.0. Los mods, las pestañas extra de ajustes y las
  actualizaciones desde la consola no funcionan con la 2.0.1a
- Las claves de tu consola (`prod.keys`). Se quedan en tu computadora
- Una computadora con Windows (64 bits) o Linux, o una Mac con Apple silicon
- Una forma de copiar archivos a la tarjeta SD: una app de FTP en la Switch, un cable
  USB o un lector de tarjetas
- En Linux y Mac: ffmpeg, un programa gratis que reduce los videos del juego
  ([guía de videos](docs/movies.md)). La app de Windows ya lo incluye

No necesitas un instalador de NSP aparte.

<a id="quick-start"></a>
### Inicio rápido

1. **Descarga la app de escritorio** desde [Releases](../../releases/latest) o la
   [guía de instalación](https://pkp2nx.com/install): `PKP2NX-windows-x86_64.zip`
   (Windows), `PKP2NX-x86_64.AppImage` (Linux) o `PKP2NX-macos-arm64.zip` (Mac con
   Apple silicon). Las notas para cada sistema están abajo.
2. **Elige tu archivo de claves:** entra a **Settings → Open Setup**.
3. **Conecta tu Switch:** abre **Connection**, elige Wi-Fi (FTP), un cable USB o una
   carpeta de tarjeta SD y luego selecciona **Test the Connection**.
4. **Agrega tu dump:** en la primera página, selecciona **Choose the Folder**.

   **¿Quieres generar el paquete de shaders en tu teléfono Android?** No selecciones **Prepare Pokopia**. Sigue
   la [guía de la app para teléfono (en inglés)](docs/phone-app.md).

5. **Prepara el juego:** selecciona **Prepare Pokopia**. Esto genera el título, el
   paquete de shaders y el paquete de videos. La primera vez puede tardar horas. Puedes
   detenerlo y continuar después.
6. **Cópialo:** selecciona **Copy and Install**.
7. **Instálalo:** en tu Switch, abre la app PKP2NX desde el menú homebrew y selecciona
   **Install**. Luego abre Pokopia desde el menú HOME.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/pc-home-dark.png">
  <img alt="La primera página de la app de escritorio. El mosaico grande muestra el siguiente paso, y los cuatro pasos aparecen en una lista debajo" src="docs/img/pc-home.png">
</picture>

¿Nuevo en el custom firmware? Lee primero la
**[guía de configuración para principiantes](docs/setup-guide.md)** (en inglés). ¿Vas a
traer una partida desde un emulador, una versión de PC u otra consola? Consulta
**[Moving Your Save](docs/save-transfer.md)** (en inglés). Para copiar los archivos tú
mismo, consulta [docs/usage.md](docs/usage.md#copying-by-hand) (en inglés).

<details>
<summary><strong>Notas para Windows</strong></summary>

1. Descarga `PKP2NX-windows-x86_64.zip` desde [Releases](../../releases) y
   extráelo en una ruta sencilla, solo con caracteres ASCII (por ejemplo
   `C:\PKP2NX`, sin espacios ni acentos en la ruta).
2. Ejecuta `bin\pkp2nx-gui.exe`. Si Windows Defender SmartScreen avisa de una
   app sin firmar, haz clic en **Más información** -> **Ejecutar de todas formas**.
3. En **Connection**, usa **Wi-Fi (FTP)**, **USB Cable** (cable USB) o **SD Card Folder**
   (carpeta de tarjeta SD).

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
3. Abre `PKP2NX.app`. En **Connection**, usa **Wi-Fi (FTP)** o
   **SD Card Folder** (carpeta de tarjeta SD; macOS no trae controlador MTP para copiar por USB).

</details>

## Preguntas frecuentes

**¿Cómo actualizo PKP2NX?**
Abre la app PKP2NX en el menú homebrew y entra a **App Settings → Updates**
(**This App** en PKP1.4, **System** antes de eso). Instala actualizaciones firmadas sin
una computadora. Si vienes de PKP1.2.3 o anterior, necesitas la app de escritorio una vez:
consulta [Actualizar a PKP1.5](#updating-to-pkp15).

<a id="rebuild-141"></a>**¿Tengo que volver a crear el paquete de shaders para PKP1.5?**
No. Pero para tener todo **Lighter Shaders**, agrega los shaders nuevos una vez: en la app de escritorio, abre **See Every Step → Shader Pack** y elige **Build Again** (crear de nuevo), luego vuelve a la primera página y elige **Copy and Install**. Si tu paquete es de PKP1.4 o más nuevo, tarda unos minutos. Uno más antiguo tarda más. Si lo creaste antes de PKP1.4.1, esto también agrega **SGSR 1** y **Catmull-Rom**, y **Bilinear + Sharpening**, la opción predeterminada, hace que la imagen sea realmente más nítida por debajo de 1280x720.

**Mi partida falló con "not enough free storage space".**
Es el límite de 64 MiB de antes de PKP1.3 ([#5](../../issues/5)). Haz una copia de
seguridad con JKSV y luego sigue los
[pasos de PKP1.3](https://pkp2nx.com/install#update-13).

**Una actualización empeoró las cosas. ¿Cómo vuelvo atrás?**
**App Settings → Updates → Undo Last Update** devuelve los archivos anteriores, hasta que
selecciones **Keep This Update**. Si la app ni siquiera abre, abre la app aparte
**PKP2NX Rescue** en el menú homebrew.

**El juego muestra una pantalla negra y regresa al menú HOME.**
La Switch avisa cuando faltan archivos del juego en la tarjeta SD: selecciona **Copy and
Install** en la app de escritorio otra vez. Si la pantalla solo se queda negra, la
consola aún no tiene paquete de shaders: selecciona **Prepare Pokopia** y copia de nuevo.

**El reloj del juego o un evento empieza con horas de diferencia.**
Ajusta la fila **Time zone** en la pestaña Time del menú Mods a la zona
horaria de tu consola (versión 3.0.0 del juego).

**¿Funciona en el dock? ¿En una OLED?**
En el dock: sí. OLED: tiene el mismo chip y la misma memoria que la
Switch V2, así que debería funcionar igual, pero aún no la hemos probado. Probamos
en una Switch V1, una V2 y una Lite.

**¿Funciona con el firmware original?**
No. El juego se instala como un NSP sin firmar, que necesita Atmosphère con
parches de firma.

**¿Por qué necesito las claves de mi consola?**
Solo para empaquetar el título (NSP) en tu PC. Nunca compartas tus claves.

**¿Dónde consigo el juego, las claves o un dump?**
Aquí no. Usa solo dumps de juegos que tengas, en una consola que sea tuya. Las
solicitudes de archivos del juego, claves o dumps se cierran.

**¿Qué es PKPal y funciona con PKP2NX?**
PKPal es un proyecto aparte del mismo desarrollador, para Linux, Android, Windows y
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
