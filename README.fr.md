<!-- i18n source: 01f936b1d2d123632bb63118e36483cce600db3bc4e83449400d4d02832aa5f6 -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/badge/release-latest-2ea44f)](../../releases/latest)
[![Downloads](https://img.shields.io/badge/downloads-all%20releases-blue)](../../releases)
[![Star this project](https://img.shields.io/badge/%E2%98%86-star%20this%20project-gold)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> Ceci est une traduction des parties du [README anglais](README.md) destinées aux joueurs. En cas de différence, le texte anglais fait foi. Les parties techniques (compilation, mods, détails techniques, crédits, licence) ne sont que dans le [README anglais](README.md).

PKP2NX fait tourner **Pokopia** en natif sur une Switch 1, à partir de votre propre dump
du jeu. Il est conçu uniquement pour Pokopia (versions 3.0.0 et 2.0.1a du jeu). Il ajoute
le Link Play sur votre Wi-Fi domestique, des Cloud Islands hébergées par vous, des mods,
des copies de sauvegarde, un éditeur de sauvegarde et des mises à jour directement sur la
console. Vous devez posséder le jeu et fournir votre propre dump. Aucune donnée du jeu
n'est incluse.

PKP2NX est né à partir d'[Ounce2NX](https://github.com/traumzip/Ounce2NX) de traumzip et
a depuis été réécrit avec son propre code.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/switch-home-dark.png">
  <img alt="L'application PKP2NX sur la Switch, avec des tuiles pour Graphics Settings, Saves, Extras, Something Wrong et App Settings" src="docs/img/switch-home.png">
</picture>

**Dernière version : [PKP1.4.4](../../releases/latest)** ·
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
| [Fonctionnalités](https://pkp2nx.com/features) | Ce qu'ajoute PKP2NX, avec des images des deux applications |
| [Guide du jeu Pokopia](https://pkp2nx.com/guide) | Un guide gratuit : compétences, habitats, fabrication, nourriture, événements |
| [Aide et FAQ](https://pkp2nx.com/help) | Réponses aux questions et problèmes courants |
| [Performances](https://pkp2nx.com/performance) | Toutes les mesures, avec graphiques et réglages utilisés |
| [Tests](https://pkp2nx.com/testing) | Des tests à refaire sur votre console, et comment les signaler |

## Communauté

Rejoignez le Discord NX2NX1 sur [discord.pkp2nx.com](https://discord.pkp2nx.com) : un serveur d'étude et de recherche sur le portage de jeux NX2 (Switch 2) vers la NX1 (Switch 1), principalement pour les forks d'Ounce2NX comme celui-ci. Les rapports de bugs, les résultats de tests et les présentations de forks sont les bienvenus. Il vous faut votre propre copie du jeu, obtenue légalement. Les fichiers du jeu, les clés, les dumps et les demandes de piratage y sont interdits.

### Aider PKP2NX à grandir

- **Rejoins le Discord** pour de l'aide à l'installation, les annonces de versions et d'autres joueurs avec qui discuter.
- **Mets une étoile au projet** sur GitHub (le bouton ☆ Star en haut à droite de cette page).
- **Parles-en à un ami** qui joue à Pokopia sur Switch 1 : envoie-lui [pkp2nx.com](https://pkp2nx.com/).
- **Montre ce que tu as fait :** une capture ou un clip de ton île sous PKP2NX, sur le Discord.
- **Envoie un résultat de test ou un rapport de bug** ([comment](https://pkp2nx.com/testing)). Chaque rapport améliore la prochaine version.

## Nouveautés de PKP1.4.4

- **Mises à jour de l'application de bureau sous Windows :** Le bouton **Update Now** fonctionne à
  partir de cette version. Votre application actuelle ne peut pas encore l'utiliser : [téléchargez
  la nouvelle](#updating-to-pkp144) une dernière fois.
- **Fichiers de Frame Generation sur la Switch :** L'application PKP2NX peut maintenant les créer
  elle-même, sans application sur l'ordinateur. Il vous faut toujours le fichier Lossless.dll de
  votre propre copie de Lossless Scaling. [Étapes (en
  anglais)](docs/settings.md#experimental-frame-generation-lsfg).
- **Erreur à la fermeture de l'application :** Si vous ouvriez l'application PKP2NX avec sa propre
  icône du menu HOME, une erreur s'affichait parfois à la fermeture. C'est corrigé.
- **Visée avec une souris USB :** Le bloc marqué était décalé par rapport au curseur. Il devrait
  maintenant être juste dessous.

### Nouveautés de PKP1.4.3

- **Link Play en un seul bouton :** Sur la Switch, ouvrez l'application PKP2NX, allez dans **Extras →
  Link Play Support**, choisissez **Install** (installer), puis redémarrez la console. Le programme
  nécessaire à Link Play, **ldn_mitm** de spacemeowx2, est maintenant fourni avec PKP2NX.
- **Configuration facile de Cloud Islands :** Si vous avez votre propre serveur d'îles, allez dans
  **Extras → Cloud Islands → Your Island Server** et choisissez **Find It for Me** (le trouver pour
  moi). Aucun fichier à copier, aucun redémarrage.
- **Image plus nette avec une 3D Resolution (résolution 3D) plus basse :** Le sol et les murs gardent
  plus de détails quand le jeu est dessiné en dessous de 1280x720.
- **Tous les mods sont désactivés au départ pour les nouveaux joueurs :** Choisissez les vôtres dans le
  jeu, dans **Settings → Mods**. Si vous jouez déjà, vos mods restent tels quels.
- **Box Tabs fonctionne maintenant :** Ce mod ajoute des pages aux boîtes de rangement. Avant, il ne
  s'activait jamais.

### Nouveautés de PKP1.4.2

- **Option Ventilateur retirée :** si vous aviez choisi une vitesse dans
  **Extras → Fan**, faites la mise à jour, puis ouvrez l'application PKP2NX une fois.
  [Pourquoi (en anglais)](CHANGELOG.md#pkp142).

### Nouveautés de PKP1.4.1

- **Frame Generation (génération d'images) plus fluide :** presque toutes les images
  supplémentaires arrivent maintenant à l'écran. Dans notre test sur une Switch V1, la moitié
  était perdue auparavant. La fonction reste expérimentale et désactivée par défaut.
- **Meilleure mise à l'échelle (Upscaling) :** deux nouveaux choix rendent plus nette une
  **3D Resolution** (résolution 3D) plus basse : **SGSR 1**, avec les contours les plus nets, et
  **Catmull-Rom**. **Bilinear + Sharpening** accentue maintenant vraiment la netteté de l'image.
  [Vitesse et comment les obtenir](docs/settings.md#upscaling) (en anglais).
- **Éditeur de sauvegarde complet :** **PokoHexNX (Beta)** se trouve maintenant dans **Extras** et
  **Saves**. Modifiez votre sac, les habitants, les capacités, les améliorations et la
  collection, avec la possibilité d'annuler chaque modification. Il copie d'abord votre
  sauvegarde et peut mettre vos modifications dans le jeu pour vous.
- **Noms plus clairs :** **Picture** s'appelle maintenant **Graphics Settings**, **This App**
  devient **App Settings**, **Steady Speed** devient **Prioritize Performance**, et **Always
  Sharp** devient **Prioritize Graphics**.
- **Souris USB (expérimental) :** utilisez une souris USB comme pointeur du jeu lorsque la console
  est dans sa station d'accueil. Détachez d'abord les deux Joy-Con de la console.
- **Custom reste sélectionné :** l'application n'affiche plus un autre choix après la sélection
  de **Custom**.
- **Trois bugs du jeu corrigés :** vous pouvez cuisiner tout de suite à la marmite de la fête des
  flocons de neige, vous pouvez de nouveau retirer les accessoires du professeur Bouldeneu, et le défi photo à 100 000 points affiche le bon nombre en anglais.

<details>
<summary><b>Nouveautés de PKP1.4</b></summary>

- **Réécrit pour Pokopia :** le code qui a commencé comme Ounce2NX est maintenant le
  nôtre, fait pour ce seul jeu. De nombreux bugs cachés ont été corrigés au passage.
- **Nouvelle apparence :** les deux applications ont un nouveau design, avec des modes
  clair et sombre. La première page de l'application de bureau affiche toujours votre
  prochaine étape.
- **Page Saves :** copiez, restaurez et supprimez des sauvegardes sur votre Switch sans
  autre application.
- **Installateur intégré :** l'application PKP2NX installe le titre construit par votre
  application de bureau ; vous n'avez donc plus besoin d'un installateur séparé.
- **Partage du 4e cœur du processeur (4th CPU core sharing, facultatif) :** environ 5 %
  d'images par seconde en plus sur notre Switch Lite et notre Switch V1, toutes deux
  overclockées à 1224 MHz pour le CPU et 845 MHz pour le GPU. Désactivé par défaut.
- **Shaders allégés (Lighter Shaders, facultatif) :** moins de travail pour la puce
  graphique, avec les ombres désactivées. Désactivé par défaut.
  [Ce que ça fait et pourquoi](docs/settings.md#lighter-shaders) (en anglais).
- **Démarrage et construction des shaders plus rapides :** une Switch Lite a atteint
  l'écran titre en environ 74 secondes au lieu de 112. La construction des shaders a pris
  environ 40 % de temps en moins sur un petit portable Windows.
- **Écran de chargement et passage de l'écran titre :** choisissez une image pour le
  démarrage, ou allez directement à votre sauvegarde.

</details>

Tous les changements, corrections et problèmes connus sont dans le
[changelog](CHANGELOG.md#pkp144) (en anglais).

### Problèmes connus dans PKP1.4.4

- **Frame Generation (génération d'images) :** La fonction reste expérimentale. Les boutons
  réagissent un peu plus tard lorsqu'elle est activée.
- **Souris USB :** Essayée uniquement avec une Razer Naga Trinity, et avant la correction de la
  visée. Les autres souris ne sont pas testées. Si la vôtre ne fonctionne pas, merci de nous dire de
  quel modèle il s'agit.
- **Version 3.0.1 du jeu :** Pas encore prise en charge. Restez en 3.0.0 pour l'instant.

### En cours

- **Version 3.0.1 du jeu :** Nous préparons PKP2NX pour cette version.
- **Performances :** Nous travaillons à une fréquence d'images plus élevée dans les villes
  animées.

Ces projets peuvent changer avant la sortie.

<a id="updating-to-pkp144"></a><a id="updating-to-pkp143"></a><a id="updating-to-pkp142"></a><a id="updating-to-pkp141"></a>
## Passer à PKP1.4.4

Votre sauvegarde, vos réglages et votre pack de shaders terminé sont conservés. Faites
quand même d'abord une copie de votre sauvegarde avec **JKSV**
(menu homebrew → JKSV → Pokopia → Back Up).

| Vous avez | Faites ceci |
|---|---|
| **PKP1.4.1, PKP1.4.2, PKP1.4.3** | Sur la Switch, ouvrez l'application PKP2NX et allez dans **App Settings → Updates**. Si les mises à jour sont désactivées, choisissez d'abord **Turn Updates On / Off**. Choisissez ensuite **Check for Update**. Après la mise à jour, ouvrez l'application une fois. Sur Mac et Linux, ouvrez l'application de bureau et acceptez sa mise à jour. **Sous Windows, téléchargez la nouvelle application de bureau** depuis la [page des versions](../../releases) et extrayez-la dans un nouveau dossier. Le bouton **Update Now** fonctionne sous Windows à partir de PKP1.4.4. |
| **PKP1.4** | Sur la Switch, ouvrez l'application PKP2NX et allez dans **This App → Updates**. Si les mises à jour sont désactivées, choisissez d'abord **Turn Updates On / Off**. Choisissez ensuite **Check for Update**. Sur Mac et Linux, ouvrez l'application de bureau et acceptez sa mise à jour. **Sous Windows, téléchargez la nouvelle application de bureau** depuis la [page des versions](../../releases) et extrayez-la dans un nouveau dossier. Le bouton **Update Now** fonctionne sous Windows à partir de PKP1.4.4. |
| **PKP1.3 à PKP1.3.2** | Sur la Switch, ouvrez l'application PKP2NX et allez dans **System → Updates**. Si les mises à jour sont désactivées, choisissez d'abord **Turn Updates On / Off**. Choisissez ensuite **Check for Update**. Sur Mac et Linux, ouvrez l'application de bureau et acceptez sa mise à jour. **Sous Windows, téléchargez la nouvelle application de bureau** depuis la [page des versions](../../releases) et extrayez-la dans un nouveau dossier. Le bouton **Update Now** fonctionne sous Windows à partir de PKP1.4.4. |
| **PKP1.3 à PKP1.3.2, et vous utilisez le Link Play** | Faites l'étape ci-dessus. Ensuite, dans l'application de bureau, sélectionnez **Prepare Pokopia** et **Copy and Install**. Sur la Switch, ouvrez l'application PKP2NX et sélectionnez **Install**. Faites-le sur chaque console avec laquelle vous jouez : une console avec l'ancien titre ne peut pas voir une console avec le nouveau. |
| **PKP1.2.3 ou plus ancien** | <a id="updating-to-pkp13"></a>Suivez d'abord une fois les [étapes de PKP1.3](https://pkp2nx.com/install#update-13). Elles reconstruisent le titre pour que votre sauvegarde puisse dépasser 64 Mio. |
| **Version 2.0.1a du jeu** | Mettez à jour l'application de bureau, puis copiez de nouveau le jeu sur la console. Les mises à jour depuis la console demandent la version 3.0.0 du jeu. |
| **N'importe laquelle, après la mise à jour** | **Recommandé, mais pas obligatoire :** [reconstruisez le pack de shaders](#rebuild-141) pour une image plus nette en dessous de 1280x720. |
| **Nouveau sur PKP2NX** | Commencez par le [Démarrage rapide](#quick-start). |

L'application appelle cette page **App Settings** à partir de PKP1.4.1, **This App** dans PKP1.4,
et **System** avant cela.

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
   Apple). Les notes pour chaque système sont plus bas.
2. **Choisissez votre fichier de clés :** allez dans **Settings → Open Setup**.
3. **Connectez votre Switch :** ouvrez **Connection**, choisissez le Wi-Fi (FTP), un câble
   USB ou un dossier de carte SD, puis sélectionnez **Test the Connection**.
4. **Ajoutez votre dump :** sur la première page, sélectionnez **Choose the Folder**.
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

<details>
<summary><strong>Notes pour Windows</strong></summary>

1. Téléchargez `PKP2NX-windows-x86_64.zip` dans [Releases](../../releases) et
   extrayez-le vers un chemin simple, en caractères ASCII uniquement (par
   exemple `C:\PKP2NX`, sans espaces ni accents dans le chemin).
2. Lancez `bin\pkp2nx-gui.exe`. Si Windows Defender SmartScreen avertit d'une
   application non signée, cliquez sur **Informations complémentaires** -> **Exécuter quand même**.
3. Dans **Connection**, utilisez **Wi-Fi (FTP)**, **USB Cable** (câble USB) ou
   **SD Card Folder** (dossier de carte SD).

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
3. Ouvrez `PKP2NX.app`. Dans **Connection**, utilisez **Wi-Fi (FTP)** ou
   **SD Card Folder** (dossier de carte SD ; macOS n'a pas de pilote MTP intégré pour la copie USB).

</details>

## FAQ

**Comment mettre à jour PKP2NX ?**
Ouvrez l'application PKP2NX dans le menu homebrew, puis allez dans **App Settings → Updates**
(**This App** dans PKP1.4, **System** avant cela). Elle installe les mises à jour signées sans
ordinateur. Si vous venez de PKP1.2.3 ou plus ancien, il vous faut l'application de bureau
une fois : voir [Passer à PKP1.4.4](#updating-to-pkp144).

<a id="rebuild-141"></a>**Dois-je reconstruire le pack de shaders pour PKP1.4.4 ?**
Non, mais nous le recommandons si vous utilisez **Prioritize Performance** (le choix par défaut) ou une **3D
Resolution** inférieure à 1280x720. Cela ajoute **SGSR 1** et **Catmull-Rom**, et **Bilinear + Sharpening**, le
choix par défaut, rend alors vraiment l'image plus nette. Dans l'application de bureau, ouvrez **See Every Step →
Shader Pack**, sélectionnez **Build Again** (reconstruire), revenez à la première page et sélectionnez **Copy and
Install**. Si votre pack a été construit avec PKP1.4, seuls trois petits shaders sont
nouveaux ; avec un pack plus ancien, c'est plus long. Avec **Prioritize Graphics**, ce n'est pas nécessaire. Si vous
avez supprimé le dossier de travail des shaders, tout est reconstruit, ce qui peut prendre des heures.
Si vous avez déjà reconstruit le pack avec PKP1.4.1, inutile de recommencer.

**Ma sauvegarde a échoué avec "not enough free storage space".**
C'est la limite de 64 Mio d'avant PKP1.3 ([#5](../../issues/5)). Faites une copie avec
JKSV, puis suivez les [étapes de PKP1.3](https://pkp2nx.com/install#update-13).

**Une mise à jour a empiré les choses. Comment revenir en arrière ?**
**App Settings → Updates → Undo Last Update** remet les fichiers précédents, tant que vous
n'avez pas sélectionné **Keep This Update**. Si l'application ne démarre pas du tout,
ouvrez l'application séparée **PKP2NX Rescue** dans le menu homebrew.

**Le jeu affiche un écran noir et revient au menu HOME.**
La Switch vous prévient quand des fichiers du jeu manquent sur la carte SD : sélectionnez
de nouveau **Copy and Install** dans l'application de bureau. Si l'écran reste simplement
noir, la console n'a pas encore de pack de shaders : sélectionnez **Prepare Pokopia**, puis
copiez de nouveau.

**L'horloge du jeu ou un événement commence avec des heures de décalage.**
Réglez la ligne **Time zone** de l'onglet Time du menu Mods sur le fuseau
horaire de votre console (version 3.0.0 du jeu).

**Ça marche sur la station d'accueil ? Sur une OLED ?**
Sur la station d'accueil : oui, selon un membre du Discord qui y joue de longues
heures sans erreur. Nous ne l'avons pas testé nous-mêmes. OLED : elle a la même puce
et la même mémoire que la Switch V2 et devrait donc fonctionner pareil, mais nous ne
l'avons pas essayée. Nous testons en mode portable sur Switch V1, V2 et Lite.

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
PKPal est un projet distinct du même développeur, pour Linux, Android, Windows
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
