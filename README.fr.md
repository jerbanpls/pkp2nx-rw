<!-- i18n source: f6899ace70f65ee94db935d28c67dba46f5e5c7f872a9b0d2dfc8295c9345c7e -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/github/v/release/jerbanpls/pkp2nx-rw?display_name=release&label=release&color=2ea44f)](../../releases/latest)
[![Total downloads](https://img.shields.io/github/downloads/jerbanpls/pkp2nx-rw/total?label=total%20downloads&color=blue)](../../releases)
[![Star this project](https://img.shields.io/github/stars/jerbanpls/pkp2nx-rw?label=%E2%98%86%20stars&color=gold&style=flat)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> Ceci est une traduction des parties du [README anglais](README.md) destinées aux joueurs. En cas de différence, le texte anglais fait foi. Les parties techniques (compilation, mods, détails techniques, crédits, licence) ne sont que dans le [README anglais](README.md).

**Jouez à Pokopia sur votre Switch 1, à partir de votre propre copie du jeu.** PKP2NX est gratuit, open source et conçu pour ce seul jeu. Vous devez posséder le jeu et fournir votre propre dump. Aucune donnée du jeu n'est incluse.

**Télécharger : [PKP1.5](../../releases/latest)** · **[Démarrage rapide](#quick-start)** ·
**[Aide sur Discord](https://discord.pkp2nx.com)** · **[pkp2nx.com](https://pkp2nx.com/)**

<p align="center">
  <img alt="Logo PKPal2NX" src="docs/img/logo.png" width="640">
</p>

**Sur cette page :** [Pourquoi PKP2NX](#why-pkp2nx) · [Bien démarrer](#getting-started) · [Les applications](#the-apps) · [Nouveautés](#whats-new-in-pkp15) · [Mise à jour](#updating-to-pkp15) · [Performances](#performance) · [Aide et guides](#help-and-guides) · [FAQ](#faq)

<a id="why-pkp2nx"></a>
## Pourquoi PKP2NX

Tout le travail sur PKP2NX est consacré à Pokopia sur la Switch 1. Voici ce que cela vous apporte.

| | Ce que vous obtenez |
|---|---|
| **Fonctionne sur la console** | Le jeu tourne sur votre Switch 1 elle-même et se lance depuis le menu HOME. Rien n'est diffusé en streaming. |
| **Des mods dans les réglages du jeu** | Une mini-carte, une caméra de construction, jouer en tant qu'habitant, et plus de 20 autres. Ils sont désactivés tant que vous ne les activez pas, et **Vanilla Mode** garde le jeu exactement tel quel. |
| **Jouer ensemble à la maison** | Link Play sur votre Wi-Fi domestique, et Cloud Islands sur votre propre serveur. Vous configurez les deux dans l'application PKP2NX sur votre Switch. |
| **Attention à votre sauvegarde** | Copiez et restaurez sur la console. L'éditeur de sauvegarde (bêta) fait d'abord une copie et peut annuler chaque modification. |
| **Des mises à jour réversibles** | Des mises à jour signées, directement sur la console. **Undo Last Update** et l'application séparée Rescue font revenir l'ancienne version. |
| **Respect de la vie privée** | Pas de compte et pas de suivi. [Ce qui passe par Internet, et quand (en anglais)](PRIVACY.md). |
| **Transparence sur la vitesse** | Nous publions nos mesures avec la console, les fréquences et les réglages utilisés, [bonnes ou mauvaises (en anglais)](docs/performance.md). |
| **Testé sur de vraies consoles** | Une Switch V1, une Switch V2 et une Switch Lite. [Ce que nous n'avons pas testé (en anglais)](docs/known-limits.md). |

<a id="getting-started"></a>
## Bien démarrer

### Ce qu'il vous faut

- Une Switch 1 avec Atmosphère et les patchs de signature
- Le firmware 22.5.0, la version sur laquelle PKP2NX est testé. Avec la 19.0.1, le jeu
  n'a pas démarré sur la seule console essayée
- Votre propre dump du jeu : ses dossiers `exefs` et `romfs`, ou un fichier `.nup`. Prenez
  si possible la version 3.0.0. Les mods, les onglets de réglages supplémentaires et les
  mises à jour depuis la console ne fonctionnent pas avec la 2.0.1a
- Les clés de votre console (`prod.keys`). Elles restent sur votre ordinateur
- Un ordinateur sous Windows (64 bits) ou Linux, ou un Mac avec puce Apple
- Un moyen de copier des fichiers sur la carte SD : une application FTP sur la Switch, un
  câble USB ou un lecteur de cartes
- Sous Linux et Mac : ffmpeg, un programme gratuit qui réduit les vidéos du jeu
  ([guide des vidéos](docs/movies.md)). L'application Windows l'inclut

Vous n'avez pas besoin d'un installateur NSP séparé.

<a id="quick-start"></a>
### Démarrage rapide

1. **Téléchargez l'application de bureau** dans [Releases](../../releases/latest) ou sur
   le [guide d'installation](https://pkp2nx.com/install) : `PKP2NX-windows-x86_64.zip`
   (Windows), `PKP2NX-x86_64.AppImage` (Linux) ou `PKP2NX-macos-arm64.zip` (Mac avec puce
   Apple).
   Voir les [notes pour votre système](docs/computer-notes.md) (en anglais).
2. **Choisissez votre fichier de clés :** allez dans **Settings → Open Setup**.
3. **Connectez votre Switch :** ouvrez **Connection**, choisissez le Wi-Fi (FTP), un câble
   USB ou un dossier de carte SD, puis sélectionnez **Test the Connection**.
4. **Ajoutez votre dump :** sur la première page, sélectionnez **Choose the Folder**.

   **Vous voulez construire le pack de shaders sur votre téléphone Android ?** Ne sélectionnez pas
   **Prepare Pokopia**. Suivez plutôt le [guide de l'application pour téléphone (en anglais)](docs/phone-app.md).

5. **Préparez le jeu :** sélectionnez **Prepare Pokopia**. Cela construit le titre, le
   pack de shaders et le pack de vidéos. La première fois peut prendre des heures. Vous
   pouvez arrêter et continuer plus tard.
6. **Copiez-le :** sélectionnez **Copy and Install**.
7. **Installez-le :** sur votre Switch, ouvrez l'application PKP2NX depuis le menu
   homebrew et sélectionnez **Install**. Puis lancez Pokopia depuis le menu HOME.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/pc-home-dark.png">
  <img alt="La première page de l'application de bureau. La grande tuile affiche la prochaine étape, et les quatre étapes sont listées en dessous" src="docs/img/pc-home.png">
</picture>

Nouveau dans le custom firmware ? Lisez d'abord le
**[guide d'installation pour débutants](docs/setup-guide.md)** (en anglais). Vous
transférez une sauvegarde depuis un émulateur, une version PC ou une autre console ? Voir
**[Moving Your Save](docs/save-transfer.md)** (en anglais). Pour copier les fichiers
vous-même, voir [docs/usage.md](docs/usage.md#copying-by-hand) (en anglais).

<a id="the-apps"></a>
## Les applications

Pour jouer, il vous faut les deux premières. L'application pour téléphone est facultative. Les mods et les triches se trouvent dans le menu **Settings** du jeu, pas dans ces applications.

| Application | Où elle fonctionne | À quoi elle sert |
|---|---|---|
| **Application de bureau** | Windows, Mac ou Linux | Prépare Pokopia à partir de votre propre dump, construit le pack de shaders et copie le tout sur votre Switch. Elle peut aussi garder des copies de vos sauvegardes sur votre ordinateur. **Commencez ici.** |
| **Application PKP2NX** | Votre Switch | Installe le titre du jeu, change les réglages graphiques, sauvegarde et modifie vos parties, configure Link Play et Cloud Islands, et récupère les mises à jour. |
| **[Application pour téléphone (bêta)](docs/phone-app.md)** | Android | Construit le pack de shaders sur votre téléphone, pour que votre ordinateur n'ait pas à faire l'étape la plus longue. Il vous faut tout de même un ordinateur une fois, pour le titre du jeu. |

<details>
<summary><strong>Voir des images des trois applications</strong></summary>

Les images de la Switch et de l'ordinateur viennent des applications lancées sur un ordinateur avec une carte SD de test, pas d'une console. Les images de l'application pour téléphone viennent d'un vrai téléphone Android.

| Comment le jeu tourne | Réglages de l'image |
|---|---|
| ![Trois choix pour la façon dont le jeu tourne : Prioritize Performance, Prioritize Graphics et Custom](docs/img/switch-run.png) | ![Réglages de l'image : résolution 3D, mise à l'échelle, limite de FPS et résolution dynamique, chacun avec une courte note](docs/img/switch-picture.png) |

| Sauvegardes sur la Switch | Sauvegardes sur l'ordinateur |
|---|---|
| ![La page Saves sur la Switch : Back up now, et une liste de trois copies](docs/img/switch-saves.png) | ![La page Saves de l'application de bureau : copier les sauvegardes vers l'ordinateur ou de nouveau vers la Switch](docs/img/pc-saves.png) |

**L'application pour téléphone, étape par étape** ([guide en anglais](docs/phone-app.md)) :

| Choisir votre dump | Construire le pack | L'enregistrer sur la carte SD | Ajouter de nouveaux shaders plus tard |
|---|---|---|---|
| ![La première page de l'application pour téléphone : ce qu'il vous faut, et le bouton pour choisir le dossier de votre dump](docs/img/phone-start.png) | ![L'application pour téléphone pendant la construction du pack de shaders, avec la progression et un bouton Stop](docs/img/phone-build.png) | ![L'application pour téléphone avec un pack terminé, enregistré sur la carte SD](docs/img/phone-save.png) | ![L'application pour téléphone propose d'ajouter de nouveaux shaders à un pack terminé](docs/img/phone-add.png) |

| Shaders allégés et ombres | 4e cœur du processeur |
|---|---|
| ![Lighter Shaders, détail des textures et réglages des ombres](docs/img/switch-more.png) | ![Compression de la RAM et 4e cœur du processeur](docs/img/switch-cpu.png) |

| Expérimental (désactivé par défaut) | Un problème ? |
|---|---|
| ![Réglages expérimentaux, avec Frame generation sélectionné](docs/img/switch-exp.png) | ![La page d'aide : dernier lancement, ce qui tourne maintenant et réinitialisation](docs/img/switch-wrong.png) |

| Préparer le jeu | Le copier sur la Switch |
|---|---|
| ![L'application de bureau pendant la construction du pack de shaders](docs/img/pc-prepare.png) | ![L'application de bureau, prête à copier le jeu](docs/img/pc-copy.png) |

</details>

<a id="whats-new-in-pkp15"></a>
## Nouveautés de PKP1.5

- **Pack de shaders bien plus petit :** un pack complet est passé de 4,15 Go à 0,97 Go, avec toujours tous les shaders. [Détails (en anglais)](docs/faq.md#can-the-shader-pack-be-smaller).
- **Lighter Shaders en fait plus :** moins de travail pour la puce graphique. L'option est activée pour les nouveaux joueurs. Si vous jouez déjà, elle reste comme vous l'aviez réglée. [Ce qu'elle fait (en anglais)](docs/settings.md#lighter-shaders).
- **Nouveaux mods à essayer :** construction, déplacements, rangement, photos et plus encore, dans la liste ci-dessous.
- **Vanilla Mode (mode d'origine) :** jouez à Pokopia tel quel. Activez-le dans **Extras**, ou dans l'application de bureau sous **Settings → Open Setup**.
- **Packs de shaders sur votre téléphone Android (bêta) :** l'[application pour téléphone (en anglais)](docs/phone-app.md) construit le pack à partir de votre propre dump.
- **Événements jusqu'à fin 2027 :** cinq événements de plus, tirés du calendrier du jeu, sont dans l'onglet **Time**.

<details>
<summary><strong>Tous les nouveaux mods, et comment les activer</strong></summary>

Ils sont tous désactivés. Dans le jeu, ouvrez **Settings → Testing**, activez **Testing Features**, puis les mods de votre choix. Ils demandent la version 3.0.0 du jeu. [Ce que fait chacun (en anglais)](docs/settings.md).

| Pour | Mods |
|---|---|
| **Construire** | Building Camera, Free Building, Undo Last Block, Look-At Info |
| **Se déplacer** | Auto-Run, Minimap, Resident Finder, Pokedex Teleport, Go Home When Stuck |
| **Faire le point** | Daily Checklist, Achievements, What's Missing, Item Finder, Legendary Tracker |
| **Ranger** | Cheaters Chest, Bigger Portal Pod, Bigger Stacks |
| **Images et couleurs** | Free Photo Camera, Hide Screen Info, Camera Distance, Color Presets, Colorblind Assist |
| **S'amuser** | Play as a Resident, Resident Battle, Your Own Music |
| **Tricher** | Free Crafting, Gathering Boost, Longer Food Power-Ups |

**Bigger Stacks :** désactivez-le et vérifiez qu'aucune pile ne dépasse 99 avant Link Play ou avant d'utiliser la sauvegarde sans PKP2NX. Le jeu lui-même réduit les piles plus grandes à 99.

</details>

Tous les changements, et tout ce qui concerne les versions précédentes, sont dans le [changelog](CHANGELOG.md#pkp15) (en anglais).

### Problèmes connus dans PKP1.5

- **Mise à jour depuis PKP1.4.4 sous Windows :** PKP1.4.4 a encore l'ancien programme de mise à jour. S'il affiche « the app did not close », choisissez encore une fois **Update Now**. Si un antivirus bloque un fichier, la mise à jour peut s'arrêter à mi-chemin. Dans ce cas, [téléchargez la nouvelle app](../../releases/latest) et extrayez-la par-dessus le dossier de l'app.
- **Pack de shaders plus petit :** votre Switch peut garder le grand pack jusqu'à votre prochaine mise à jour. Tant que **PKP2NX Rescue** peut restaurer une version d'avant PKP1.5, cette version en a besoin.
- **Nouveaux mods :** ils sont récents, donc sauvegardez d'abord votre partie. Dites-nous ce qui ne fonctionne pas.
- **Version 3.0.1 du jeu :** Pas encore prise en charge. Restez en 3.0.0 pour l'instant.

**En cours :** la prise en charge de la version 3.0.1 du jeu, et une fréquence d'images plus élevée dans les villes animées. Ces projets peuvent changer avant la sortie.

<a id="updating-to-pkp15"></a><a id="updating-to-pkp144"></a><a id="updating-to-pkp143"></a><a id="updating-to-pkp142"></a><a id="updating-to-pkp141"></a>
## Passer à PKP1.5

Votre sauvegarde, vos réglages et vos shaders sont conservés.

1. **Sauvegardez votre partie :** dans l'application PKP2NX sur votre Switch, allez dans **Saves → Back Up Now**.
2. **Mettez à jour la Switch :** allez dans **App Settings → Updates → Check for Update**. Si les mises à jour sont désactivées, choisissez d'abord **Turn Updates On / Off**. Ouvrez l'application une fois après la mise à jour.
3. **Mettez à jour l'ordinateur :** ouvrez l'application de bureau et acceptez sa mise à jour.
4. **Obtenez le pack plus petit :** lancez le jeu une fois. Puis, dans l'application de bureau, choisissez **Copy and Install**.

<details>
<summary><strong>Vous venez de PKP1.4.3 ou plus ancien, ou de la version 2.0.1a du jeu</strong></summary>

| Vous avez | Faites ceci |
|---|---|
| **PKP1.4.1 à PKP1.4.3** | Pareil. **Sous Windows, téléchargez la nouvelle app de bureau** depuis la [page des versions](../../releases) et extrayez-la dans un nouveau dossier. Le bouton **Update Now** fonctionne sous Windows à partir de PKP1.4.4. |
| **PKP1.4** | Sur la Switch, ouvrez l'application PKP2NX et allez dans **This App → Updates**. Si les mises à jour sont désactivées, choisissez d'abord **Turn Updates On / Off**. Choisissez ensuite **Check for Update**. Sur Mac et Linux, ouvrez l'application de bureau et acceptez sa mise à jour. **Sous Windows, téléchargez la nouvelle application de bureau** depuis la [page des versions](../../releases) et extrayez-la dans un nouveau dossier. Le bouton **Update Now** fonctionne sous Windows à partir de PKP1.4.4. |
| **PKP1.3 à PKP1.3.2** | Sur la Switch, ouvrez l'application PKP2NX et allez dans **System → Updates**. Si les mises à jour sont désactivées, choisissez d'abord **Turn Updates On / Off**. Choisissez ensuite **Check for Update**. Sur Mac et Linux, ouvrez l'application de bureau et acceptez sa mise à jour. **Sous Windows, téléchargez la nouvelle application de bureau** depuis la [page des versions](../../releases) et extrayez-la dans un nouveau dossier. Le bouton **Update Now** fonctionne sous Windows à partir de PKP1.4.4. |
| **PKP1.3 à PKP1.3.2, et vous utilisez le Link Play** | Faites l'étape ci-dessus. Ensuite, dans l'application de bureau, sélectionnez **Prepare Pokopia** et **Copy and Install**. Sur la Switch, ouvrez l'application PKP2NX et sélectionnez **Install**. Faites-le sur chaque console avec laquelle vous jouez : une console avec l'ancien titre ne peut pas voir une console avec le nouveau. |
| **PKP1.2.3 ou plus ancien** | <a id="updating-to-pkp13"></a>Suivez d'abord une fois les [étapes de PKP1.3](https://pkp2nx.com/install#update-13). Elles reconstruisent le titre pour que votre sauvegarde puisse dépasser 64 Mio. |
| **Version 2.0.1a du jeu** | Mettez à jour l'application de bureau, puis copiez de nouveau le jeu sur la console. Les mises à jour depuis la console demandent la version 3.0.0 du jeu. |
| **Ensuite, pour tout Lighter Shaders** | Dans l'application de bureau, choisissez **See Every Step → Shader Pack → Build Again**, puis **Copy and Install**. Cela prend quelques minutes avec un pack de PKP1.4 ou plus récent, et plus longtemps avec un pack plus ancien. |

L'application appelle cette page **App Settings** à partir de PKP1.4.1, **This App** dans PKP1.4,
et **System** avant cela.

</details>

<a id="performance"></a>
## Performances

Mesuré sur nos propres consoles, en mode portable, avec Pokopia 3.0.0. Vos résultats dépendent de vos réglages, de vos fréquences et de l'endroit où vous jouez.

**Nouveau dans PKP1.5**

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-15-pack-dark.svg">
  <img alt="Taille d'un pack de shaders complet : 4,15 Go avant PKP1.5, et 0,97 Go dans PKP1.5" src="docs/img/perf-15-pack-light.svg">
</picture>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-15-lighter-dark.svg">
  <img alt="Temps graphique par image sur une Switch V2 avec Lighter Shaders : 41,8 ms avec le réglage désactivé, et 34,5 ms avec le réglage activé" src="docs/img/perf-15-lighter-light.svg">
</picture>

Moins de temps graphique ne veut pas toujours dire plus d'images. Là où le processeur est la limite, la fréquence d'images reste la même.

**Résolution 3D (3D Resolution)** (mesurée avec PKP1.4.3)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-143-upscaling-dark.svg">
  <img alt="Fréquence d'images moyenne sur une Switch V2 en 1280x720 et en 960x540 avec la mise à l'échelle par défaut. Sans bouger : 23,5 et 31,0 fps. En tournant la caméra : 23,1 et 28,2. Deuxième endroit : 21,4 et 28,7" src="docs/img/perf-143-upscaling-light.svg">
</picture>

Une image 3D plus petite va plus vite, et **Upscaling** (mise à l'échelle) la rend plus nette.

**Fréquences** (mesurées avec PKP1.4)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-14-clocks-dark.svg">
  <img alt="Fréquence d'images moyenne selon les fréquences. Fréquences normales : Switch V1 22,2 et Switch Lite 23,8 fps. Mémoire à 1600 MHz seulement : 22,5 et 24,6. CPU à 1785 MHz seulement : 22,2 et 24,5. Fréquences recommandées : 29,4 et 28,4" src="docs/img/perf-14-clocks-light.svg">
</picture>

Nous recommandons 1224 MHz pour le CPU, 768 MHz pour le GPU et 1600 MHz pour la mémoire. PKP2NX ne fait pas d'overclocking. Il vous faut un outil séparé pour les fréquences, et c'est à vos propres risques.

Comment nous avons mesuré, le temps de démarrage, la génération d'images, le coût de chaque réglage et les données plus anciennes : **[guide des performances (en anglais)](docs/performance.md)**.

<a id="help-and-guides"></a>
## Aide et guides

Bloqué ? Demandez sur le **[Discord](https://discord.pkp2nx.com)**, ou [signalez un bug](../../issues). Les rapports de bugs, les résultats de tests et les images de votre île y sont les bienvenus. Les demandes de fichiers du jeu ou de clés ne le sont pas.

| Guide (en anglais) | À quoi il sert |
|---|---|
| [Guide d'installation pour débutants](docs/setup-guide.md) | Le custom firmware, la carte SD et la première installation |
| [Application de bureau](docs/gui.md) · [Notes pour l'ordinateur](docs/computer-notes.md) | Chaque page de l'application, et comment la lancer sous Windows, Linux ou Mac |
| [Application pour téléphone (bêta)](docs/phone-app.md) | Construire le pack de shaders sur un téléphone Android |
| [Réglages et mods](docs/settings.md) | Ce que fait chaque réglage et chaque mod, et les fréquences recommandées |
| [Link Play et Cloud Islands](docs/cloud-islands.md) | Jouer ensemble à la maison |
| [Transférer votre sauvegarde](docs/save-transfer.md) | Depuis un émulateur, une version PC ou une autre console, et dans l'autre sens |
| [Guide des vidéos](docs/movies.md) | Obtenir ffmpeg sous Linux et Mac |
| [Packs de langue](docs/language-packs.md) | Traductions de fans de la communauté (non incluses, non testées par PKP2NX) |
| [Limites connues](docs/known-limits.md) | Ce qui ne fonctionne pas encore, et ce qui n'est pas testé |
| [FAQ](docs/faq.md) | Questions et problèmes courants |

<details>
<summary><strong>Pour les moddeurs, testeurs et développeurs</strong></summary>

Cette partie n'existe que dans le [README anglais](README.md#help-and-guides).

</details>

## Site

| Page | Contenu |
|---|---|
| [Guide d'installation](https://pkp2nx.com/install) · [Configuration requise](https://pkp2nx.com/requirements) | Pas à pas, avec la liste des téléchargements de chaque version |
| [Fonctionnalités](https://pkp2nx.com/features) · [Performances](https://pkp2nx.com/performance) | Ce qu'ajoute PKP2NX, et toutes les mesures |
| [Guide du jeu Pokopia](https://pkp2nx.com/guide) | Un guide gratuit pour les joueurs : compétences, habitats, fabrication, nourriture, îles et événements |
| [Aide](https://pkp2nx.com/help) · [Tests](https://pkp2nx.com/testing) | Des réponses, et des tests à refaire sur votre console |

## FAQ

<a id="rebuild-141"></a>**Dois-je reconstruire le pack de shaders pour PKP1.5 ?**
Non. Mais pour profiter de tout **Lighter Shaders**, ajoutez les nouveaux shaders une fois : dans l'application de bureau, ouvrez **See Every Step → Shader Pack** et choisissez **Build Again** (reconstruire), puis revenez à la première page et choisissez **Copy and Install**. Si votre pack vient de PKP1.4 ou d'une version plus récente, cela prend quelques minutes. Un pack plus ancien prend plus de temps. Si vous l'avez construit avant PKP1.4.1, cela ajoute aussi **SGSR 1** et **Catmull-Rom**, et **Bilinear + Sharpening**, le réglage par défaut, rend alors vraiment l'image plus nette sous 1280x720.

**Une mise à jour a empiré les choses. Comment revenir en arrière ?**
**App Settings → Updates → Undo Last Update** remet les fichiers précédents, tant que vous
n'avez pas sélectionné **Keep This Update**. Si l'application ne démarre pas du tout,
ouvrez l'application séparée **PKP2NX Rescue** dans le menu homebrew.

**Ça marche sur la station d'accueil ? Sur une OLED ?**
Sur la station d'accueil : oui. OLED : elle a la même puce
et la même mémoire que la Switch V2 et devrait donc fonctionner pareil, mais nous ne
l'avons pas essayée. Nous testons sur Switch V1, V2 et Lite.

**Ça marche sur le firmware d'origine ?**
Non. Le jeu s'installe comme un NSP non signé, ce qui demande Atmosphère avec
les patchs de signature.

**Où trouver le jeu, les clés ou un dump ?**
Pas ici. N'utilisez que des dumps de jeux que vous possédez, sur une console
qui vous appartient. Les demandes de fichiers du jeu, de clés ou de dumps sont
fermées.

**Qu'est-ce que PKPal, et est-ce compatible avec PKP2NX ?**
PKPal est un projet distinct du même développeur, pour Linux, Android, Windows
et macOS. Les deux fonctionnent ensemble : PKPal prend en charge les sauvegardes
standard de PKP2NX (faites d'abord une copie de votre sauvegarde), et à partir
de PKP1.4-pre1 et de PKPal 1.0.0-pre1, vous pouvez vous rendre visite via Link
Play sur votre réseau domestique. Testé entre une Switch V1 et un téléphone
Android, dans les deux sens, avec une version de développement. Vous n'avez
besoin que de celui qui correspond à l'appareil sur lequel vous jouez. Sur quoi
PKPal est basé, et son site : [PKPal sur la page d'aide](https://pkp2nx.com/help#faq-14-pkpal)
(en anglais).

Plus de réponses : [FAQ](docs/faq.md) (en anglais) et [Aide sur le site](https://pkp2nx.com/help).

## Soutenir le projet

Si PKP2NX fonctionne chez vous, **mettez une étoile au projet** (le bouton ☆ Star en haut à droite de cette page) et parlez-en à un ami qui joue à Pokopia. C'est gratuit, et cela aide d'autres joueurs à le trouver.

## Mentions légales

PKP2NX s'adresse aux personnes qui possèdent le jeu. Le dump que vous utilisez doit provenir d'un jeu que vous possédez, et la console doit être la vôtre.

PKP2NX ne contient aucun fichier du jeu, aucune clé, aucun certificat ni aucun
code de Nintendo. Vos clés restent sur votre PC et ne servent qu'à empaqueter
le titre. Ce que vous construisez à partir de votre dump (titres, packs de
shaders, packs de vidéos) contient des données du jeu : ne le partagez pas.

La prise en charge des Cloud Islands hébergées par vous sert strictement au
jeu privé en réseau local, sur du matériel que vous contrôlez ; elle ne se
connecte pas aux services en ligne officiels de Nintendo et ne contourne pas
les bannissements de console. Gardez les serveurs Nintendo bloqués sur
l'emuMMC (`127.0.0.1 *nintendo*`).

Les questions sur l'obtention de jeux, de clés ou de dumps seront fermées.

PKP2NX est un projet indépendant. Il n'est ni affilié à, ni approuvé, ni
sponsorisé par Nintendo, Creatures Inc., GAME FREAK inc. ou The Pokémon
Company. Nintendo Switch est une marque de Nintendo. Pokémon, Pokopia et les
autres noms de jeux et de sociétés sont des marques de leurs propriétaires
respectifs ; ils ne sont utilisés ici que pour indiquer avec quels jeux PKP2NX
fonctionne. Les captures d'écran montrent les écrans de réglages de PKP2NX
lui-même, dessinés avec une police libre ; elles ne contiennent aucun visuel
du jeu.

## Crédits

Les projets sur lesquels PKP2NX s'appuie sont listés dans le [README anglais](README.md#credits).

## Licence

GPL-3.0-or-later, voir [LICENSE](LICENSE). Les détails sont dans le [README anglais](README.md#license).
