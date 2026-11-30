<p align="center"><img src="docs/d2n/logo.png" alt="D2N" width="160"></p>

# D2N — Mario Kart World on Android, online on Nextendo

**🇫🇷 Français** · [🇬🇧 English below](#-english)

> Projet personnel et non officiel. Il n'est affilié ni à Nintendo, ni à Nextendo, ni à l'équipe de Banana Native.

> [!IMPORTANT]
> ### 💬 Support : uniquement sur le Discord de DEN
>
> D2N est un projet **personnel et indépendant**. Toute l'aide, les questions et les bugs se passent uniquement sur le **[Discord de DEN](https://discord.gg/YjdS6wrbUj)**. Merci de ne pas demander d'aide pour D2N à l'équipe de Nextendo ni à celle de Banana Native.

## 🎯 Le but

Jouer à **Mario Kart World en ligne sur [Nextendo](https://nextendo.network)**, directement sur une console portable ou un téléphone **Android**.

D2N réunit deux projets :

- **[Banana Native](https://github.com/moceure/BananaNative)**, qui fait tourner le jeu **nativement** sur Android : ce n'est pas un émulateur, le code du jeu s'exécute directement sur le processeur du téléphone ;
- **la partie en ligne de [DEN](https://github.com/Dmr77680/Den2)**, mon application compatible Nextendo, qui relie le jeu au réseau Nextendo.

## 🏁 La finalité

Une application **dédiée à un seul jeu**, Mario Kart World, et donc la plus légère possible :

- une seule configuration à soigner, optimisée pour les consoles portables Android ;
- des courses en ligne stables : ce que le jeu prépare la première fois sur un circuit est gardé, pour ne plus bloquer en pleine session (Nextendo coupe la connexion au moindre blocage long) ;
- les réglages qui comptent, rien de plus.

## ✅ Ce qui fonctionne

- Connexion à Nextendo depuis l'application (tu te connectes dans ton navigateur : D2N ne voit jamais ton mot de passe).
- Recherche de joueurs, courses en ligne complètes.
- 30 images par seconde stables, et 60 avec la génération d'images de Lossless Scaling (optionnelle, il faut ton propre fichier `Lossless.dll`).
- Testé sur **Retroid Pocket 6** (Snapdragon 8 Gen 2, 12 Go de RAM).

## 🔑 Prérequis

1. **Ta propre copie de Mario Kart World**, version **1.8.0**, sauvegardée depuis ta console. D2N ne fournit aucun fichier du jeu.
2. **Un appareil Android** avec une puce récente (de la classe du Snapdragon 8 Gen 2) et **12 Go de RAM**. Les appareils de 8 Go démarrent en mode « petite mémoire » (expérimental, non garanti).
3. **Un compte Nextendo gratuit**, créé sur [nextendo.network](https://nextendo.network) et lié à ton compte Discord, comme demandé par Nextendo.

## 📥 Installation

1. Télécharge **`D2N-test.apk`** dans l'onglet [Releases](../../releases) et installe-le.
2. Ajoute ton jeu, puis laisse l'application **préparer les shaders** une fois (ou utilise un pack de shaders déjà préparé pour la version 1.8.0).
3. Dans les **Paramètres**, section **Nextendo**, connecte-toi, puis active **« Jouer en ligne sur Nextendo »**.
4. Lance le jeu et va dans le mode en ligne.

**Conseil :** la première fois sur un circuit, le jeu se fige quelques secondes, le temps de préparer ses graphismes. C'est gardé ensuite, même après une mise à jour. Fais quelques courses hors ligne avant de jouer en ligne : ces circuits seront déjà prêts.

## ☕ Soutien

D2N est gratuit. Si tu veux me soutenir, c'est facultatif : [Ko-fi](https://ko-fi.com/dmrfrance).

## 📜 Crédits et licence

- **Banana Native** de moceure et ses contributeurs : le cœur qui fait tourner le jeu sur Android. Son README d'origine est conservé dans [README.banana-native.md](README.banana-native.md).
- **DEN** : la partie en ligne Nextendo.
- **Nextendo** : le réseau en ligne alternatif.

D2N est distribué sous licence **GPL-3.0-or-later**, comme Banana Native (voir [LICENSE](LICENSE) et [android/NOTICE.md](android/NOTICE.md)). Le code source complet est dans ce dépôt. Mario Kart World et Nintendo Switch 2 sont des marques de Nintendo ; aucun fichier du jeu n'est distribué ici.

---

## 🇬🇧 English

> Personal, unofficial project. Not affiliated with Nintendo, Nextendo or the Banana Native team.

> [!IMPORTANT]
> **Support is on the [DEN Discord](https://discord.gg/YjdS6wrbUj) only.** Please don't ask the Nextendo or Banana Native teams for help with D2N.

### 🎯 Goal

Play **Mario Kart World online on [Nextendo](https://nextendo.network)**, right on an **Android** handheld or phone.

D2N brings two projects together:

- **[Banana Native](https://github.com/moceure/BananaNative)**, which runs the game **natively** on Android: not an emulator, the game's code runs directly on the device's CPU;
- **the online part of [DEN](https://github.com/Dmr77680/Den2)**, my Nextendo-compatible app, which connects the game to the Nextendo network.

### 🏁 Purpose

An app **dedicated to a single game**, Mario Kart World, so it can stay as light as possible:

- one setup to polish, tuned for Android handhelds;
- stable online races: what the game prepares the first time on a course is kept, so it no longer freezes mid-session (Nextendo drops the connection on any long freeze);
- the settings that matter, nothing more.

### ✅ What works

- Signing in to Nextendo from the app (you sign in in your browser: D2N never sees your password).
- Matchmaking and full online races.
- A steady 30 fps, and 60 with Lossless Scaling frame generation (optional, needs your own `Lossless.dll`).
- Tested on the **Retroid Pocket 6** (Snapdragon 8 Gen 2, 12 GB of RAM).

### 🔑 Requirements

1. **Your own copy of Mario Kart World**, version **1.8.0**, dumped from your console. D2N ships no game files.
2. **An Android device** with a recent chip (Snapdragon 8 Gen 2 class) and **12 GB of RAM**. 8 GB devices start in a low-memory mode (experimental, not guaranteed).
3. **A free Nextendo account**, made on [nextendo.network](https://nextendo.network) and linked to your Discord account, as Nextendo requires.

### 📥 Install

1. Download **`D2N-test.apk`** from [Releases](../../releases) and install it.
2. Add your game, then let the app **prepare the shaders** once (or use a shader pack already prepared for version 1.8.0).
3. In **Settings**, **Nextendo** section, sign in, then turn on **"Play online on Nextendo"**.
4. Start the game and go online.

**Tip:** the first time on a course the game freezes for a few seconds while it prepares its graphics. They are kept afterwards, even across updates. Race a few courses offline before playing online: they will be ready.

### ☕ Support the project

D2N is free. If you'd like to support me, it's entirely optional: [Ko-fi](https://ko-fi.com/dmrfrance).

### 📜 Credits and license

- **Banana Native** by moceure and its contributors: the core that runs the game on Android. Its original README is kept in [README.banana-native.md](README.banana-native.md).
- **DEN**: the Nextendo online part.
- **Nextendo**: the alternative online network.

D2N is licensed under **GPL-3.0-or-later**, like Banana Native (see [LICENSE](LICENSE) and [android/NOTICE.md](android/NOTICE.md)). The complete source code is in this repository. Mario Kart World and Nintendo Switch 2 are trademarks of Nintendo; no game files are distributed here.
