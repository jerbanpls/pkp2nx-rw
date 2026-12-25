<!-- i18n source: 3ad0a0e883eeca9bff7334d652aeec227331785895409fccfb1410a126e381b8 -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/badge/release-latest-2ea44f)](../../releases/latest)
[![Downloads](https://img.shields.io/badge/downloads-all%20releases-blue)](../../releases)
[![Star this project](https://img.shields.io/badge/%E2%98%86-star%20this%20project-gold)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> Ceci est une traduction des parties du [README anglais](README.md) destinées aux joueurs. En cas de différence, le texte anglais fait foi. Les parties techniques (compilation, mods, détails techniques, crédits, licence) ne sont que dans le [README anglais](README.md).

PKP2NX fait tourner **Pokopia** en natif sur une Switch 1, à partir de
votre propre dump du jeu. Il est né à partir d'[Ounce2NX](https://github.com/traumzip/Ounce2NX)
de traumzip, est conçu uniquement pour Pokopia (3.0.0 et 2.0.1a) et ajoute le Link Play sur
Switch 1 (`ldn_mitm`), des Cloud Islands en réseau local hébergées par vous,
des mods (3.0.0), un éditeur de sauvegarde et des mises à jour depuis la console. Les
événements du jeu fonctionnent aussi, et le voyage dans le temps du menu Settings du
jeu (3.0.0) peut même vous ramener à des événements passés. Vous devez posséder le jeu
et fournir votre propre dump ; aucune donnée du jeu n'est incluse.

**Dernière version : [PKP1.3.2](../../releases/latest)** ·
**Site : [pkp2nx.com](https://pkp2nx.com/)** ·
**[Signaler un bug](../../issues)**

Si PKP2NX fonctionne chez vous, **mettez une étoile au projet** (le bouton
☆ Star en haut à droite de cette page). C'est gratuit, et cela aide d'autres
joueurs de Pokopia à trouver PKP2NX.


## Site

| Page | Contenu |
|---|---|
| [Guide d'installation](https://pkp2nx.com/install) | Pas à pas, et la liste des téléchargements de chaque version |
| [Configuration requise](https://pkp2nx.com/requirements) | Ce qu'il faut côté console et côté PC |
| [Fonctionnalités](https://pkp2nx.com/features) | Ce qu'ajoute PKP2NX, avec des images de l'application de réglages |
| [Guide du jeu Pokopia](https://pkp2nx.com/guide) | Un guide gratuit : compétences, habitats, fabrication, nourriture, événements |
| [Aide et FAQ](https://pkp2nx.com/help) | Réponses aux questions et problèmes courants |
| [Performances](https://pkp2nx.com/performance) | Toutes les mesures, avec graphiques et réglages utilisés |
| [Tests](https://pkp2nx.com/testing) | Des tests à refaire sur votre console, et comment les signaler |


<a id="whats-new-in-pkp131"></a>
## Communauté

Rejoignez le Discord NX2NX1 sur [discord.pkp2nx.com](https://discord.pkp2nx.com) : un serveur d'étude et de recherche sur le portage de jeux NX2 (Switch 2) vers la NX1 (Switch 1), principalement pour les forks d'Ounce2NX comme celui-ci. Les rapports de bugs, les résultats de tests et les présentations de forks sont les bienvenus. Il vous faut votre propre copie du jeu, obtenue légalement. Les fichiers du jeu, les clés, les dumps et les demandes de piratage y sont interdits.

### Aider PKP2NX à grandir

- **Rejoins le Discord** pour de l'aide à l'installation, les annonces de versions et d'autres joueurs avec qui discuter.
- **Mets une étoile au projet** sur GitHub (le bouton ☆ Star en haut à droite de cette page).
- **Parles-en à un ami** qui joue à Pokopia sur Switch 1 : envoie-lui [pkp2nx.com](https://pkp2nx.com/).
- **Montre ce que tu as fait :** une capture ou un clip de ton île sous PKP2NX, sur le Discord.
- **Envoie un résultat de test ou un rapport de bug** ([comment](https://pkp2nx.com/testing)). Chaque rapport améliore la prochaine version.

## Nouveautés de PKP1.3.2

PKP1.3.2 s'installe sur la Switch (app PKP2NX, **System → Updates**) ou avec
l'application de bureau, sans rien reconstruire. Encore sur PKP1.2.3 ou plus
ancien ? Faites d'abord une fois les [étapes de PKP1.3](#updating-to-pkp13)
avec l'application de bureau, pour que votre sauvegarde puisse grandir.

- **Packs de langue de la communauté :** une traduction de fans faite comme mod
  RomFS peut être copiée dans le dossier `langpack` du jeu. PKP2NX ne fournit
  aucune traduction. Voir [docs/language-packs.md](docs/language-packs.md).
- **Mystery Gift à partir de vos propres fichiers de cadeau**, avec Online
  events activé. PKP2NX ne contient aucun cadeau.
- **Copy to the console vérifie d'abord le dump** et refuse celui dont la
  copie ne s'est jamais terminée ([#2](../../issues/2)).
- **Onglet Testing** ([#4](../../issues/4)) : Learn all moves débloque aussi
  Jump, Dive et les bonus de nourriture ; nouvelles lignes **Unlock emotes
  and photo styles** et **Complete the catalog** (recettes, Pokédex,
  habitats, cuisine). Sauvegardez d'abord votre partie.
- **Lien vers la communauté** du serveur Discord dans les deux applications.

Les développeurs de PKP2NX n'ont encore rien essayé de tout cela sur une
console : ce sont les joueurs qui testent. En cas de problème, envoyez votre
journal.

Liste complète (en anglais) : [CHANGELOG.md](CHANGELOG.md#pkp132).

<a id="updating-to-pkp13"></a>
## Passer à PKP1.3

PKP1.3 laisse votre sauvegarde grandir selon les besoins du jeu au lieu de
s'arrêter à 64 Mio, ce qui faisait échouer les sauvegardes une fois pleines
([#5](../../issues/5)). Les nouvelles tailles font partie du titre installé :
**reconstruisez le titre une fois et réinstallez-le**. Votre sauvegarde est
conservée. Faites quand même d'abord une copie avec **JKSV**.

| Vous utilisez | Faites ceci |
|---|---|
| **Application PC 1.2.3 ou plus récente** (Windows, Linux, Mac) | Lancez l'application et acceptez la mise à jour. Ouvrez **Games → Pokopia** (**Dump** à partir de PKP1.4-pre2), construisez le **title** (il apparaît comme non fait), appuyez sur **Copy the title only**, puis installez `/switch/pkp2nx/install/Pokopia.nsp` sur la Switch avec votre installateur NSP. |
| **Application PC antérieure à 1.2.3** | Téléchargez l'application dans [Releases](../../releases/latest), lancez-la, puis mêmes étapes. |
| **Seulement la Switch** (System → Updates) | Elle indique que cette mise à jour demande le PC : faites une fois les étapes de l'application PC. Les mises à jour suivantes s'installent de nouveau sur la Switch. |
| **Ligne de commande** | `git pull`, `make game PROFILE=games/pokopia`, `sdftp.py push-settings` et `push-game games/pokopia`, puis installez le titre. |
| **Nouveau sur PKP2NX** | Rien de plus : le [Démarrage rapide](#quick-start) construit le titre avec la correction. |


## Nouveautés de PKP1.3

- **Votre sauvegarde peut grandir** selon les besoins du jeu (voir plus haut),
  et moins de mémoire est utilisée au chargement et à la sauvegarde.
- **L'onglet Testing** dans le menu **Settings** du jeu reste, **désactivé par
  défaut** : activez **Testing features** pour le voir. Building time skip,
  Finish crafting now, Auto-stack, Weather, Text speed,
  Time of day, Faster walking, Complete item list, Learn all moves, Max
  friendship, Unlock emotes and photo styles, Complete the catalog, Longer days et Add an item. Faites une copie avec JKSV avant de
  les utiliser, et joignez votre journal
  (`/switch/pkp2nx/games/pokopia/logs/last.log`) à vos rapports.
- **Éditeur de sauvegarde :** roues de capacités et de réactions, Dive et
  bonus de nourriture, et déblocage d'entrées du catalogue une par une.
- Corrections : Text speed, Faster walking et Longer days sont maintenant
  compilés et activés correctement ; détection de ffmpeg sur Mac
  ([#3](../../issues/3)) ; les copies FTP ne s'arrêtent plus sur "File exists".

Liste complète (en anglais) : [CHANGELOG.md](CHANGELOG.md#pkp13).


### Ce qu'il vous faut

- Une Switch 1 avec Atmosphère, les patchs de signature et un installateur NSP
- Firmware : PKP2NX est testé sur la version 22.5.0. Sur la seule console
  essayée avec la 19.0.1, le jeu n'a pas démarré
- Votre propre dump du jeu : ses dossiers `exefs` et `romfs`, ou un fichier `.nup`.
  Prenez si possible la version 3.0.0 : avec la 2.0.1a, il n'y a ni mods, ni
  onglets supplémentaires dans le menu Settings du jeu, ni mises à jour depuis la
  console
- Les clés de votre console (`prod.keys`)
- Un PC sous Windows x64 (Linux sous WSL2 en solution de repli), Linux, ou un Mac avec puce Apple
- Un moyen de copier des fichiers sur la carte SD : une application FTP sur la
  Switch, l'USB ou un lecteur de cartes
- ffmpeg, un programme gratuit que l'application utilise pour réduire les
  vidéos de Pokopia : voir le [guide des vidéos](docs/movies.md) (environ
  5 minutes). Sous Windows, PKP1.2.2 et plus récents fournissent leur propre
  ffmpeg : sautez cette étape.


<a id="quick-start"></a>
### Démarrage rapide

1. Téléchargez l'application PC dans [Releases](../../releases/latest) ou sur
   le [guide d'installation](https://pkp2nx.com/install) :
   `PKP2NX-windows-x86_64.zip` (Windows), `PKP2NX-x86_64.AppImage` (Linux) ou
   `PKP2NX-macos-arm64.zip` (Mac avec puce Apple). Lancez-la (notes pour
   chaque système plus bas).
2. Dans **Setup**, choisissez votre fichier de clés.
3. Dans **Console**, choisissez comment atteindre la carte SD (FTP, USB ou un
   dossier de carte SD) et testez la connexion.
4. Dans **Games** (**Dump** à partir de PKP1.4-pre2), ouvrez votre jeu et suivez ses étapes : choisir le dump,
   construire le titre, construire le pack de shaders et le pack de vidéos,
   tout copier sur la console. Le pack de vidéos demande ffmpeg : le
   **[guide des vidéos](docs/movies.md)** explique comment l'obtenir (sous
   Windows, PKP1.2.2 et plus récents fournissent le leur).
5. Sur la Switch, installez `/switch/pkp2nx/install/<Name>.nsp` avec votre
   installateur NSP (sur une installation antérieure à PKP1.2,
   `/switch/ounce2nx/install/` tant que le dossier n'est pas renommé). Puis
   lancez le jeu depuis le menu HOME.

Les réglages de chaque jeu sont dans l'application **PKP2NX** du menu
homebrew ; depuis PKP1.2, cette même application installe les mises à jour
suivantes (**System → Updates**). Nouveau dans le custom firmware ? Lisez
d'abord le **[guide d'installation pour débutants](docs/setup-guide.md)** (en
anglais). Transférer une sauvegarde depuis un émulateur, une version PC ou une
autre console : **[Moving your save](docs/save-transfer.md)**. Copier les
fichiers vous-même : [docs/usage.md](docs/usage.md#copying-by-hand).
Packs de langue de la communauté (traductions de fans, non testés par
PKP2NX, non inclus) : [docs/language-packs.md](docs/language-packs.md) (en anglais).

<details>
<summary><strong>Notes pour Windows</strong></summary>

1. Téléchargez `PKP2NX-windows-x86_64.zip` dans [Releases](../../releases) et
   extrayez-le vers un chemin simple, en caractères ASCII uniquement (par
   exemple `C:\PKP2NX`, sans espaces ni accents dans le chemin).
2. Lancez `bin\pkp2nx-gui.exe`. Si Windows Defender SmartScreen avertit d'une
   application non signée, cliquez sur **Informations complémentaires** -> **Exécuter quand même**.
3. Utilisez **FTP**, **USB (MTP)** ou un **dossier de carte SD** dans **Console**.

</details>

<details>
<summary><strong>Windows via WSL2 (solution de repli)</strong></summary>

Si l'application Windows pose problème, lancez plutôt l'AppImage Linux dans
WSL2 avec Ubuntu.

- La fenêtre a besoin des pilotes OpenGL :
  `sudo apt install libgl1-mesa-dri`
- Les fenêtres de choix de fichier ont besoin de zenity :
  `sudo apt install zenity`. Sans lui, vous tapez le chemin. Un chemin Windows
  comme `D:\switch\prod.keys` fonctionne aussi.
- Le réencodage des vidéos demande ffmpeg : `sudo apt install ffmpeg` ([guide des vidéos](docs/movies.md))
- WSL2 reçoit la moitié de la mémoire de votre PC. Si la construction du pack
  de shaders manque de mémoire, donnez-en plus à WSL2 dans les paramètres WSL
  et redémarrez-le avec `wsl --shutdown`.
- Gardez votre dump dans le système de fichiers Linux, par exemple dans votre
  dossier personnel. Lire depuis `/mnt/c` est lent.
- La copie USB est testée sous Linux, pas dans WSL2.

</details>

<details>
<summary><strong>Notes pour Linux</strong></summary>

Rendez l'AppImage exécutable une fois, puis lancez-la :

```bash
chmod +x PKP2NX-x86_64.AppImage
./PKP2NX-x86_64.AppImage
```

</details>

<details>
<summary><strong>Notes pour macOS (puce Apple)</strong></summary>

> Nécessite un Mac avec puce Apple (arm64) sous macOS 13 ou plus récent. Le
> téléchargement Mac peut arriver un peu après les fichiers Windows et Linux,
> quand GitHub n'a pas de machine Mac libre. Personne n'a encore fait de
> retour sur un vrai Mac : vos retours sont les bienvenus.

1. Téléchargez `PKP2NX-macos-arm64.zip` dans [Releases](../../releases) et
   décompressez-le (`PKP2NX.app` arrive dans `~/Downloads` ou `/Applications`).
2. L'application n'ayant qu'une signature ad-hoc, retirez une fois la
   quarantaine macOS dans le Terminal avant la première ouverture :

   ```bash
   xattr -cr ~/Downloads/PKP2NX.app
   ```

   *(Si vous avez déplacé `PKP2NX.app` dans `/Applications`, lancez plutôt
   `xattr -cr /Applications/PKP2NX.app`.)*
3. Ouvrez `PKP2NX.app`. Utilisez **FTP** ou un **dossier de carte SD** dans
   **Console** (macOS n'a pas de pilote MTP intégré pour la copie USB).

</details>


## FAQ

**Comment mettre à jour PKP2NX ?**
Ouvrez l'application PKP2NX dans le menu homebrew, puis **System → Updates**.
Elle installe les mises à jour signées sans le PC. Si vous venez de PKP1.1,
installez d'abord PKP1.2 une fois avec l'application PC. **PKP1.3 est
l'exception :** il faut l'application PC une fois pour reconstruire le titre
([Passer à PKP1.3](#updating-to-pkp13)).

**Dois-je faire quelque chose pour PKP1.3 ?**
Oui, une fois : reconstruisez le titre avec l'application PC et réinstallez-le,
pour que votre sauvegarde puisse dépasser 64 Mio. Votre sauvegarde est
conservée. Étapes selon votre installation : [Passer à PKP1.3](#updating-to-pkp13).

**Ma sauvegarde a échoué avec "not enough free storage space".**
C'est la limite de 64 Mio que PKP1.3 supprime ([#5](../../issues/5)). Faites
une copie avec JKSV, puis mettez à jour et reconstruisez le titre comme
ci-dessus.

**Une mise à jour a empiré les choses. Comment revenir en arrière ?**
**System → Updates → Undo last update** remet les fichiers précédents, tant que
vous n'avez pas appuyé sur **Keep this update**. Si l'application de réglages
ne démarre pas du tout, ouvrez l'application séparée **PKP2NX Rescue** dans le
menu homebrew.

**Le jeu affiche un écran noir et revient au menu HOME.**
Depuis PKP1.2.1, la Switch vous prévient quand des fichiers du jeu manquent sur
la carte SD : relancez **Copy to the console** dans l'application PC. Si
l'écran reste simplement noir, la console n'a pas encore de pack de shaders :
construisez-le et copiez-le.

**L'horloge du jeu ou un événement commence avec des heures de décalage.**
Réglez la ligne **Time zone** de l'onglet Time du menu Mods sur le fuseau
horaire de votre console (PKP1.2 et plus récents, version 3.0.0 du jeu).

**Ça marche sur la station d'accueil ? Sur une OLED ?**
Ni l'un ni l'autre n'est testé. C'est testé en mode portable sur une Switch V1
et une Switch Lite.

**Ça marche sur le firmware d'origine ?**
Non. Le jeu s'installe comme un NSP non signé, ce qui demande Atmosphère avec
les patchs de signature.

**Pourquoi ai-je besoin des clés de ma console ?**
Seulement pour empaqueter le titre (NSP) sur votre PC. Ne partagez jamais vos
clés.

**Où trouver le jeu, les clés ou un dump ?**
Pas ici. N'utilisez que des dumps de jeux que vous possédez, sur une console
qui vous appartient. Les demandes de fichiers du jeu, de clés ou de dumps sont
fermées.

**Qu'est-ce que PKPal, et est-ce compatible avec PKP2NX ?**
PKPal est un projet distinct de la même personne, pour Linux, Android, Windows
et macOS. Les deux fonctionnent ensemble : PKPal prend en charge les sauvegardes
standard de PKP2NX (faites d'abord une copie de votre sauvegarde), et à partir
de PKP1.4-pre1 et de PKPal 1.0.0-pre1, vous pouvez vous rendre visite via Link
Play sur votre réseau domestique. Testé entre une Switch V1 et un téléphone
Android, dans les deux sens, avec une version de développement. Vous n'avez
besoin que de celui qui correspond à l'appareil sur lequel vous jouez. Sur quoi
PKPal est basé, et son site : [PKPal sur la page d'aide](https://pkp2nx.com/help#faq-14-pkpal)
(en anglais).

Plus de réponses : [Aide et FAQ sur le site](https://pkp2nx.com/help) et
[docs/faq.md](docs/faq.md) (en anglais).


## Mentions légales

N'utilisez que des dumps de jeux que vous possédez, sur une console qui vous
appartient.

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
