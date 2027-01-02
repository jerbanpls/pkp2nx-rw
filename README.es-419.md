<!-- i18n source: f6899ace70f65ee94db935d28c67dba46f5e5c7f872a9b0d2dfc8295c9345c7e -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/github/v/release/jerbanpls/pkp2nx-rw?display_name=release&label=release&color=2ea44f)](../../releases/latest)
[![Total downloads](https://img.shields.io/github/downloads/jerbanpls/pkp2nx-rw/total?label=total%20downloads&color=blue)](../../releases)
[![Star this project](https://img.shields.io/github/stars/jerbanpls/pkp2nx-rw?label=%E2%98%86%20stars&color=gold&style=flat)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> Esta es una traducción de las partes del [README en inglés](README.md) pensadas para jugadores. Si algo no coincide, vale el texto en inglés. Las partes técnicas (compilar, mods, detalles técnicos, créditos, licencia) están solo en el [README en inglés](README.md).

**Juega Pokopia en tu Switch 1, a partir de tu propia copia del juego.** PKP2NX es gratis, de código abierto y está hecho solo para este juego. Debes tener el juego y aportar tu propio dump. No se incluyen datos del juego.

**Descargar: [PKP1.5](../../releases/latest)** · **[Inicio rápido](#quick-start)** ·
**[Ayuda en Discord](https://discord.pkp2nx.com)** · **[pkp2nx.com](https://pkp2nx.com/)**

<p align="center">
  <img alt="Logo de PKPal2NX" src="docs/img/logo.png" width="640">
</p>

**En esta página:** [Por qué PKP2NX](#why-pkp2nx) · [Primeros pasos](#getting-started) · [Las apps](#the-apps) · [Novedades](#whats-new-in-pkp15) · [Actualizar](#updating-to-pkp15) · [Rendimiento](#performance) · [Ayuda y guías](#help-and-guides) · [Preguntas frecuentes](#faq)

<a id="why-pkp2nx"></a>
## Por qué PKP2NX

Todo el trabajo en PKP2NX se dedica a Pokopia en la Switch 1. Esto es lo que te ofrece.

| | Lo que obtienes |
|---|---|
| **Funciona en la consola** | El juego corre en tu propia Switch 1 y se inicia desde el menú HOME. Nada se transmite por streaming. |
| **Mods en los ajustes del propio juego** | Un minimapa, una cámara para construir, jugar como habitante y más de 20 más. Están desactivados hasta que los actives, y **Vanilla Mode** deja el juego tal como vino. |
| **Jugar juntos en casa** | Link Play por el Wi-Fi de tu casa y Cloud Islands en tu propio servidor. Configuras ambos en la app PKP2NX de tu Switch. |
| **Cuidado con tu partida** | Respalda y restaura en la consola. El editor de partidas (beta) primero hace un respaldo y puede deshacer cada cambio. |
| **Actualizaciones que puedes revertir** | Actualizaciones firmadas directamente en la consola. **Undo Last Update** y la app separada Rescue traen de vuelta la versión anterior. |
| **Privado por diseño** | Sin cuenta y sin rastreo. [Qué se conecta a internet, y cuándo (en inglés)](PRIVACY.md). |
| **Transparencia sobre la velocidad** | Publicamos nuestras mediciones con la consola, las frecuencias y los ajustes usados, [buenas y malas (en inglés)](docs/performance.md). |
| **Probado en consolas reales** | Una Switch V1, una Switch V2 y una Switch Lite. [Lo que no hemos probado (en inglés)](docs/known-limits.md). |

<a id="getting-started"></a>
## Primeros pasos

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
   Apple silicon).
   Consulta las [notas para tu sistema](docs/computer-notes.md) (en inglés).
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

<a id="the-apps"></a>
## Las apps

Para jugar necesitas las dos primeras. La app para teléfono es opcional. Los mods y los trucos están en el menú **Settings** del propio juego, no en estas apps.

| App | Dónde funciona | Para qué sirve |
|---|---|---|
| **App de escritorio** | Windows, Mac o Linux | Prepara Pokopia a partir de tu propio dump, genera el paquete de shaders y copia todo a tu Switch. También puede guardar copias de los respaldos de tus partidas en tu computadora. **Empieza aquí.** |
| **App PKP2NX** | Tu Switch | Instala el título del juego, cambia los ajustes de gráficos, respalda y edita partidas, configura Link Play y Cloud Islands, y descarga actualizaciones. |
| **[App para teléfono (beta)](docs/phone-app.md)** | Android | Genera el paquete de shaders en tu teléfono, para que tu computadora no tenga que hacer el paso más largo. Aun así necesitas una computadora una vez, para el título del juego. |

<details>
<summary><strong>Ver imágenes de las tres apps</strong></summary>

Las imágenes de la app de la Switch y de la app de escritorio vienen de las apps abiertas en una computadora con una tarjeta SD de prueba, no de una consola. Las imágenes de la app para teléfono vienen de un teléfono Android real.

| Cómo corre el juego | Ajustes de imagen |
|---|---|
| ![Tres opciones para cómo corre el juego: Prioritize Performance, Prioritize Graphics y Custom](docs/img/switch-run.png) | ![Ajustes de imagen: resolución 3D, escalado, límite de FPS y resolución dinámica, cada uno con una nota corta](docs/img/switch-picture.png) |

| Partidas en la Switch | Partidas en la computadora |
|---|---|
| ![La página Saves en la Switch: Back up now y una lista de tres respaldos](docs/img/switch-saves.png) | ![La página Saves de la app de escritorio: copia respaldos a la computadora o de vuelta a la Switch](docs/img/pc-saves.png) |

**La app para teléfono, paso a paso** ([guía en inglés](docs/phone-app.md)):

| Elige tu dump | Genera el paquete | Guárdalo en la tarjeta SD | Agrega shaders nuevos después |
|---|---|---|---|
| ![La primera página de la app para teléfono: lo que necesitas y el botón para elegir la carpeta con tu dump](docs/img/phone-start.png) | ![La app para teléfono mientras genera el paquete de shaders, con el avance y un botón Stop](docs/img/phone-build.png) | ![La app para teléfono con un paquete terminado que se guardó en la tarjeta SD](docs/img/phone-save.png) | ![La app para teléfono ofrece agregar shaders nuevos a un paquete terminado](docs/img/phone-add.png) |

| Shaders más ligeros y sombras | 4.º núcleo de la CPU |
|---|---|
| ![Lighter Shaders, detalle de texturas y ajustes de sombras](docs/img/switch-more.png) | ![Compresión de RAM y 4.º núcleo de la CPU](docs/img/switch-cpu.png) |

| Experimental (desactivado de inicio) | ¿Algo anda mal? |
|---|---|
| ![Ajustes experimentales, con Frame generation seleccionado](docs/img/switch-exp.png) | ![La página de ayuda: último inicio, qué se está ejecutando ahora y restablecer](docs/img/switch-wrong.png) |

| Preparar el juego | Copiarlo a la Switch |
|---|---|
| ![La app de escritorio mientras genera el paquete de shaders](docs/img/pc-prepare.png) | ![La app de escritorio, lista para copiar el juego](docs/img/pc-copy.png) |

</details>

<a id="whats-new-in-pkp15"></a>
## Novedades de PKP1.5

- **Paquete de shaders mucho más pequeño:** un paquete completo pasó de 4.15 GB a 0.97 GB, con todos los shaders. [Detalles (en inglés)](docs/faq.md#can-the-shader-pack-be-smaller).
- **Lighter Shaders hace más:** menos trabajo para el chip gráfico. Está activado para jugadores nuevos. Si ya juegas, queda como lo tenías. [Qué hace (en inglés)](docs/settings.md#lighter-shaders).
- **Nuevos mods para probar:** construir, moverse, guardar objetos, fotos y más, en la lista de abajo.
- **Vanilla Mode (modo original):** juega Pokopia tal como vino. Actívalo en **Extras**, o en la app de escritorio en **Settings → Open Setup**.
- **Paquetes de shaders en tu teléfono Android (beta):** la [app para teléfono (en inglés)](docs/phone-app.md) genera el paquete a partir de tu propio dump.
- **Eventos hasta fines de 2027:** cinco eventos más del calendario del propio juego están en la pestaña **Time**.

<details>
<summary><strong>Todos los mods nuevos y cómo activarlos</strong></summary>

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

</details>

Todos los cambios, y todo lo de versiones anteriores, están en el [changelog](CHANGELOG.md#pkp15) (en inglés).

### Problemas conocidos en PKP1.5

- **Actualizar desde PKP1.4.4 en Windows:** PKP1.4.4 todavía tiene el actualizador anterior. Si dice "the app did not close", vuelve a elegir **Update Now**. Si un antivirus retiene un archivo, la actualización puede detenerse a la mitad. En ese caso, [descarga la nueva app](../../releases/latest) y extráela sobre la carpeta de la app.
- **Paquete de shaders más pequeño:** tu Switch puede conservar el paquete grande hasta tu próxima actualización. Mientras **PKP2NX Rescue** pueda recuperar una versión anterior a PKP1.5, esa versión lo necesita.
- **Nuevos mods:** son nuevos, así que primero respalda tu partida. Cuéntanos qué no funciona.
- **Versión 3.0.1 del juego:** Todavía no es compatible. Por ahora, quédate en la 3.0.0.

**En desarrollo:** compatibilidad con la versión 3.0.1 del juego y más cuadros por segundo en pueblos con mucha actividad. Los planes pueden cambiar antes del lanzamiento.

<a id="updating-to-pkp15"></a><a id="updating-to-pkp144"></a><a id="updating-to-pkp143"></a><a id="updating-to-pkp142"></a><a id="updating-to-pkp141"></a>
## Actualizar a PKP1.5

Tu partida, tus ajustes y tus shaders se conservan.

1. **Respalda tu partida:** en la app PKP2NX de tu Switch, ve a **Saves → Back Up Now**.
2. **Actualiza la Switch:** ve a **App Settings → Updates → Check for Update**. Si las actualizaciones están desactivadas, elige primero **Turn Updates On / Off**. Abre la app una vez después de actualizar.
3. **Actualiza la computadora:** abre la app de escritorio y acepta su actualización.
4. **Obtén el paquete más pequeño:** inicia el juego una vez. Luego, en la app de escritorio, elige **Copy and Install**.

<details>
<summary><strong>Si vienes de PKP1.4.3 o anterior, o de la versión 2.0.1a del juego</strong></summary>

| Tienes | Haz esto |
|---|---|
| **PKP1.4.1 a PKP1.4.3** | Lo mismo. **En Windows, descarga la nueva app de escritorio** desde la [página de versiones](../../releases) y extráela en una carpeta nueva. El botón **Update Now** funciona en Windows a partir de PKP1.4.4. |
| **PKP1.4** | En la Switch, abre la app PKP2NX y entra a **This App → Updates**. Si las actualizaciones están apagadas, elige primero **Turn Updates On / Off**. Después elige **Check for Update**. En Mac y Linux, abre la app de escritorio y acepta su actualización. **En Windows, descarga la nueva app de escritorio** desde la [página de versiones](../../releases) y extráela en una carpeta nueva. El botón **Update Now** funciona en Windows a partir de PKP1.4.4. |
| **PKP1.3 a PKP1.3.2** | En la Switch, abre la app PKP2NX y entra a **System → Updates**. Si las actualizaciones están apagadas, elige primero **Turn Updates On / Off**. Después elige **Check for Update**. En Mac y Linux, abre la app de escritorio y acepta su actualización. **En Windows, descarga la nueva app de escritorio** desde la [página de versiones](../../releases) y extráela en una carpeta nueva. El botón **Update Now** funciona en Windows a partir de PKP1.4.4. |
| **PKP1.3 a PKP1.3.2, y usas Link Play** | Haz el paso de arriba. Luego, en la app de escritorio, selecciona **Prepare Pokopia** y **Copy and Install**. En la Switch, abre la app PKP2NX y selecciona **Install**. Haz esto en cada consola con la que juegues: una consola con el título viejo no puede ver a una con el título nuevo. |
| **PKP1.2.3 o anterior** | <a id="updating-to-pkp13"></a>Sigue primero, una vez, los [pasos de PKP1.3](https://pkp2nx.com/install#update-13). Vuelven a generar el título para que tu partida pueda pasar de 64 MiB. |
| **Versión 2.0.1a del juego** | Actualiza la app de escritorio y luego copia el juego a la consola de nuevo. Las actualizaciones desde la consola necesitan la versión 3.0.0 del juego. |
| **Después, para todo Lighter Shaders** | En la app de escritorio, elige **See Every Step → Shader Pack → Build Again** y luego **Copy and Install**. Tarda unos minutos con un paquete de PKP1.4 o más reciente, y más con uno más antiguo. |

La app llama a esta página **App Settings** a partir de PKP1.4.1, **This App** en PKP1.4 y
**System** antes de eso.

</details>

<a id="performance"></a>
## Rendimiento

Medido en nuestras propias consolas, en modo portátil, con Pokopia 3.0.0. El tuyo depende de tus ajustes, tus frecuencias y el lugar donde juegues.

**Nuevo en PKP1.5**

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-15-pack-dark.svg">
  <img alt="Tamaño de un paquete de shaders completo: 4.15 GB antes de PKP1.5 y 0.97 GB en PKP1.5" src="docs/img/perf-15-pack-light.svg">
</picture>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-15-lighter-dark.svg">
  <img alt="Tiempo de gráficos por cuadro en una Switch V2 con Lighter Shaders: 41.8 ms con el ajuste desactivado y 34.5 ms con el ajuste activado" src="docs/img/perf-15-lighter-light.svg">
</picture>

Menos tiempo de gráficos no siempre significa más cuadros. Donde el límite es el procesador, los cuadros por segundo quedan igual.

**Resolución 3D (3D Resolution)** (medida con PKP1.4.3)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-143-upscaling-dark.svg">
  <img alt="Promedio de cuadros por segundo en una Switch V2 a 1280x720 y a 960x540 con el escalado predeterminado. Sin moverse: 23.5 y 31.0 fps. Girando la cámara: 23.1 y 28.2. Segundo lugar: 21.4 y 28.7" src="docs/img/perf-143-upscaling-light.svg">
</picture>

Una imagen 3D más pequeña corre más rápido, y **Upscaling** (escalado) hace que se vea más nítida.

**Frecuencias** (medidas con PKP1.4)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-14-clocks-dark.svg">
  <img alt="Promedio de cuadros por segundo según las frecuencias. Frecuencias normales: Switch V1 22.2 y Switch Lite 23.8 fps. Solo memoria a 1600 MHz: 22.5 y 24.6. Solo CPU a 1785 MHz: 22.2 y 24.5. Frecuencias recomendadas: 29.4 y 28.4" src="docs/img/perf-14-clocks-light.svg">
</picture>

Recomendamos CPU a 1224 MHz, GPU a 768 MHz y memoria a 1600 MHz. PKP2NX no hace overclock. Necesitas una herramienta aparte para las frecuencias, y es bajo tu propio riesgo.

Cómo medimos, el tiempo de inicio, la generación de cuadros, el costo de cada ajuste y los datos anteriores: **[guía de rendimiento (en inglés)](docs/performance.md)**.

<a id="help-and-guides"></a>
## Ayuda y guías

¿No puedes avanzar? Pregunta en el **[Discord](https://discord.pkp2nx.com)** o [reporta un error](../../issues). Ahí son bienvenidos los reportes de errores, los resultados de pruebas y las imágenes de tu isla. Los pedidos de archivos del juego o de claves no lo son.

| Guía (en inglés) | En qué te ayuda |
|---|---|
| [Guía de instalación para principiantes](docs/setup-guide.md) | Custom firmware, la tarjeta SD y la primera instalación |
| [App de escritorio](docs/gui.md) · [Notas para la computadora](docs/computer-notes.md) | Cada página de la app, y cómo abrirla en Windows, Linux o Mac |
| [App para teléfono (beta)](docs/phone-app.md) | Generar el paquete de shaders en un teléfono Android |
| [Ajustes y mods](docs/settings.md) | Qué hace cada ajuste y cada mod, y las frecuencias recomendadas |
| [Link Play y Cloud Islands](docs/cloud-islands.md) | Jugar juntos en casa |
| [Mover tu partida](docs/save-transfer.md) | Desde un emulador, una versión de PC u otra consola, y de regreso |
| [Guía de videos](docs/movies.md) | Cómo obtener ffmpeg en Linux y Mac |
| [Paquetes de idioma](docs/language-packs.md) | Traducciones de fans de la comunidad (no incluidas, no probadas por PKP2NX) |
| [Límites conocidos](docs/known-limits.md) | Lo que todavía no funciona y lo que no se ha probado |
| [Preguntas frecuentes](docs/faq.md) | Preguntas y problemas comunes |

<details>
<summary><strong>Para modders, testers y desarrolladores</strong></summary>

Esta parte solo está en el [README en inglés](README.md#help-and-guides).

</details>

## Sitio web

| Página | Qué contiene |
|---|---|
| [Guía de instalación](https://pkp2nx.com/install) · [Requisitos](https://pkp2nx.com/requirements) | Paso a paso, con la lista de descargas de cada versión |
| [Funciones](https://pkp2nx.com/features) · [Rendimiento](https://pkp2nx.com/performance) | Lo que agrega PKP2NX, y todas las mediciones |
| [Guía del juego Pokopia](https://pkp2nx.com/guide) | Una guía gratis para jugadores: habilidades, hábitats, fabricación, comida, islas y eventos |
| [Ayuda](https://pkp2nx.com/help) · [Pruebas](https://pkp2nx.com/testing) | Respuestas, y pruebas para repetir en tu consola |

<a id="faq"></a>
## Preguntas frecuentes

<a id="rebuild-141"></a>**¿Tengo que volver a crear el paquete de shaders para PKP1.5?**
No. Pero para tener todo **Lighter Shaders**, agrega los shaders nuevos una vez: en la app de escritorio, abre **See Every Step → Shader Pack** y elige **Build Again** (crear de nuevo), luego vuelve a la primera página y elige **Copy and Install**. Si tu paquete es de PKP1.4 o más nuevo, tarda unos minutos. Uno más antiguo tarda más. Si lo creaste antes de PKP1.4.1, esto también agrega **SGSR 1** y **Catmull-Rom**, y **Bilinear + Sharpening**, la opción predeterminada, hace que la imagen sea realmente más nítida por debajo de 1280x720.

**Una actualización empeoró las cosas. ¿Cómo vuelvo atrás?**
**App Settings → Updates → Undo Last Update** devuelve los archivos anteriores, hasta que
selecciones **Keep This Update**. Si la app ni siquiera abre, abre la app aparte
**PKP2NX Rescue** en el menú homebrew.

**¿Funciona en el dock? ¿En una OLED?**
En el dock: sí. OLED: tiene el mismo chip y la misma memoria que la
Switch V2, así que debería funcionar igual, pero aún no la hemos probado. Probamos
en una Switch V1, una V2 y una Lite.

**¿Funciona con el firmware original?**
No. El juego se instala como un NSP sin firmar, que necesita Atmosphère con
parches de firma.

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

Más respuestas: [preguntas frecuentes](docs/faq.md) (en inglés) y [Ayuda en el sitio web](https://pkp2nx.com/help).

## Apoya el proyecto

Si PKP2NX te funciona, **dale una estrella al proyecto** (el botón ☆ Star arriba a la derecha de esta página) y cuéntale a un amigo que juegue Pokopia. Es gratis y ayuda a otros jugadores a encontrarlo.

## Aviso legal

PKP2NX es para personas que tienen el juego. El dump que uses debe venir de un juego que te pertenezca, y la consola debe ser tuya.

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

## Créditos

Los proyectos en los que se basa PKP2NX están en el [README en inglés](README.md#credits).

## Licencia

GPL-3.0-or-later, consulta [LICENSE](LICENSE). Los detalles están en el [README en inglés](README.md#license).
