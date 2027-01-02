<!-- i18n source: f6899ace70f65ee94db935d28c67dba46f5e5c7f872a9b0d2dfc8295c9345c7e -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/github/v/release/jerbanpls/pkp2nx-rw?display_name=release&label=release&color=2ea44f)](../../releases/latest)
[![Total downloads](https://img.shields.io/github/downloads/jerbanpls/pkp2nx-rw/total?label=total%20downloads&color=blue)](../../releases)
[![Star this project](https://img.shields.io/github/stars/jerbanpls/pkp2nx-rw?label=%E2%98%86%20stars&color=gold&style=flat)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> これは[英語の README](README.md) のうち、プレイヤー向けの部分の翻訳です。内容が食い違う場合は英語版が正です。技術的な部分（ビルド、Mod、技術詳細、クレジット、ライセンス）は[英語の README](README.md) にだけあります。

**自分のゲームから、Switch 1でPokopiaを遊べます。** PKP2NXは無料のオープンソースで、このゲームのためだけに作られています。ゲームを所有し、自分のダンプを用意する必要があります。ゲームのデータは一切含まれていません。

**ダウンロード：[PKP1.5](../../releases/latest)** · **[クイックスタート](#quick-start)** ·
**[Discordで質問する](https://discord.pkp2nx.com)** · **[pkp2nx.com](https://pkp2nx.com/)**

<p align="center">
  <img alt="PKPal2NXのロゴ" src="docs/img/logo.png" width="640">
</p>

**このページの内容：** [PKP2NXの特長](#why-pkp2nx) · [はじめに](#getting-started) · [アプリについて](#the-apps) · [新機能](#whats-new-in-pkp15) · [アップデート](#updating-to-pkp15) · [パフォーマンス](#performance) · [ヘルプとガイド](#help-and-guides) · [FAQ](#faq)

<a id="why-pkp2nx"></a>
## PKP2NXの特長

PKP2NXの開発は、すべてSwitch 1で動くPokopiaのために行われています。できることは次のとおりです。

| | 内容 |
|---|---|
| **本体で動作** | ゲームはSwitch 1本体で動き、HOMEメニューから起動します。ストリーミングではありません。 |
| **ゲーム内の設定にあるMod** | ミニマップ、建築用カメラ、住人としてのプレイ、そのほか20種類以上。自分でオンにするまではオフで、**Vanilla Mode** ではゲームが元のままになります。 |
| **家でいっしょに遊ぶ** | 家庭内Wi-FiでのLink Playと、自分のサーバーでのCloud Islands。どちらもSwitchのPKP2NXアプリで設定します。 |
| **セーブを大切に** | 本体上でバックアップと復元ができます。セーブエディター（ベータ）は先にバックアップを取り、すべての変更を元に戻せます。 |
| **元に戻せるアップデート** | 本体上で直接行える署名付きアップデート。**Undo Last Update** と、独立したRescueアプリで前のバージョンに戻せます。 |
| **プライバシーを重視した設計** | アカウントも追跡もありません。[いつ、何がインターネットに接続するか（英語）](PRIVACY.md)。 |
| **速度についての情報公開** | 計測結果を、使った本体、クロック、設定とともに公開しています。[良い結果も悪い結果も（英語）](docs/performance.md)。 |
| **実際の本体でテスト済み** | Switch V1、Switch V2、Switch Lite。[テストしていないもの（英語）](docs/known-limits.md)。 |

<a id="getting-started"></a>
## はじめに

### 必要なもの

- Atmosphère と署名パッチを入れた Switch 1
- ファームウェア 22.5.0（PKP2NX の動作を確認しているバージョン）。19.0.1 で試した 1 台では
  ゲームが起動しませんでした
- 自分で用意したゲームのダンプ：`exefs` と `romfs` フォルダー、または `.nup` ファイル。
  できればバージョン 3.0.0 を使ってください。2.0.1a では、Mod、追加の設定タブ、本体上での
  アップデートは使えません
- 本体のキー（`prod.keys`）。キーは PC の中に残ります
- Windows（64 ビット）または Linux の PC、または Apple シリコンの Mac
- SD カードにファイルをコピーする方法：Switch の FTP アプリ、USB ケーブル、または
  カードリーダー
- Linux と Mac の場合：ffmpeg。ゲームのムービーを小さくする無料のプログラムです
  （[ムービーガイド](docs/movies.md)）。Windows アプリには付属しています

別の NSP インストーラーは必要ありません。

<a id="quick-start"></a>
### クイックスタート

1. **デスクトップアプリを入手する**：[Releases](../../releases/latest) または
   [インストールガイド](https://pkp2nx.com/install)からダウンロードします：
   `PKP2NX-windows-x86_64.zip`（Windows）、`PKP2NX-x86_64.AppImage`（Linux）、
   `PKP2NX-macos-arm64.zip`（Apple シリコンの Mac）。
   [お使いのシステムの注意点](docs/computer-notes.md)（英語）をご覧ください。
2. **キーのファイルを選ぶ**：**Settings → Open Setup** を開きます。
3. **Switch をつなぐ**：**Connection** を開き、Wi-Fi（FTP）、USB ケーブル、SD カードの
   フォルダーのどれかを選んでから、**Test the Connection** を選びます。
4. **ダンプを追加する**：最初のページで **Choose the Folder** を選びます。

   **シェーダーパックを Android スマホで作りたい場合**：**Prepare Pokopia** は選ばず、
   [スマホアプリのガイド（英語）](docs/phone-app.md)に従ってください。

5. **ゲームを準備する**：**Prepare Pokopia** を選びます。タイトル、シェーダーパック、
   ムービーパックが作られます。初回は何時間もかかることがあります。途中で止めて、あとで
   続けることもできます。
6. **コピーする**：**Copy and Install** を選びます。
7. **インストールする**：Switch のホームブリューメニューから PKP2NX アプリを開き、
   **Install** を選びます。そのあと HOME メニューから Pokopia を起動します。

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/pc-home-dark.png">
  <img alt="デスクトップアプリの最初のページ。大きなタイルに次の手順が表示され、その下に 4 つの手順が並んでいる" src="docs/img/pc-home.png">
</picture>

カスタムファームウェアが初めての方は、まず
**[初心者向けセットアップガイド](docs/setup-guide.md)**（英語）を読んでください。
エミュレーター、PC 版、別の本体からセーブを移すには、
**[セーブデータの移行](docs/save-transfer.md)**（英語）を見てください。ファイルを手作業で
コピーするには、[docs/usage.md](docs/usage.md#copying-by-hand)（英語）を見てください。

<a id="the-apps"></a>
## アプリについて

遊ぶには最初の 2 つが必要です。スマホアプリは任意です。Mod とチートは、これらのアプリではなく、ゲーム内の **Settings** メニューにあります。

| アプリ | 動く場所 | できること |
|---|---|---|
| **デスクトップアプリ** | Windows、Mac、Linux | ご自身のダンプから Pokopia を準備し、シェーダーパックを作り、すべてを Switch へコピーします。セーブのバックアップのコピーをパソコンに保存することもできます。**まずはここから。** |
| **PKP2NX アプリ** | お使いの Switch | ゲームのタイトルのインストール、グラフィック設定の変更、セーブのバックアップと編集、Link Play と Cloud Islands の設定、アップデートを行います。 |
| **[スマホアプリ（ベータ）](docs/phone-app.md)** | Android | シェーダーパックをスマホで作るので、いちばん時間のかかる手順をパソコンで行う必要がありません。ただし、ゲームのタイトルを作るために、パソコンが一度は必要です。 |

<details>
<summary><strong>3つのアプリの画像を見る</strong></summary>

Switchとデスクトップアプリの画像は、テスト用SDカードを使ってパソコン上でアプリを動かしたもので、本体の画面ではありません。スマホアプリの画像は、実際のAndroidスマホのものです。

| ゲームの動かし方 | 画質の設定 |
|---|---|
| ![ゲームの動かし方の3つの選択肢：Prioritize Performance、Prioritize Graphics、Custom](docs/img/switch-run.png) | ![画質の設定：3D解像度、アップスケーリング、FPS上限、動的解像度。それぞれに短い説明つき](docs/img/switch-picture.png) |

| Switchのセーブ | パソコンのセーブ |
|---|---|
| ![SwitchのSavesページ：Back up nowと、3つのバックアップの一覧](docs/img/switch-saves.png) | ![デスクトップアプリのSavesページ：バックアップをパソコンへ、またはSwitchへ戻すコピー](docs/img/pc-saves.png) |

**スマホアプリの手順**（[英語のガイド](docs/phone-app.md)）：

| ダンプを選ぶ | パックを作る | SDカードに保存する | あとで新しいシェーダーを追加する |
|---|---|---|---|
| ![スマホアプリの最初のページ：必要なものと、ダンプのフォルダーを選ぶボタン](docs/img/phone-start.png) | ![シェーダーパックを作成中のスマホアプリ。進行状況とStopボタンがある](docs/img/phone-build.png) | ![完成したパックをSDカードに保存したスマホアプリ](docs/img/phone-save.png) | ![完成したパックに新しいシェーダーを追加できることを示すスマホアプリ](docs/img/phone-add.png) |

| 軽いシェーダーと影 | 4つ目のCPUコア |
|---|---|
| ![Lighter Shaders、テクスチャの細かさ、影の設定](docs/img/switch-more.png) | ![RAM圧縮と4つ目のCPUコア](docs/img/switch-cpu.png) |

| 実験的な機能（初期設定はオフ） | うまく動かないとき |
|---|---|
| ![実験的な設定。Frame generationが選ばれている](docs/img/switch-exp.png) | ![ヘルプページ：前回の起動、現在動いているもの、リセット](docs/img/switch-wrong.png) |

| ゲームの準備 | Switchへのコピー |
|---|---|
| ![シェーダーパックを作成中のデスクトップアプリ](docs/img/pc-prepare.png) | ![ゲームをコピーする準備ができたデスクトップアプリ](docs/img/pc-copy.png) |

</details>

<a id="whats-new-in-pkp15"></a>
## PKP1.5 の新機能

- **シェーダーパックが大幅に小さく**：フルパックは4.15 GBから0.97 GBになりました。すべてのシェーダーが入ったままです。[詳細（英語）](docs/faq.md#can-the-shader-pack-be-smaller)。
- **Lighter Shaders（軽いシェーダー）がさらに軽く**：グラフィックチップの負担が減りました。新しいプレイヤーは最初からオンです。すでに遊んでいる方の設定は変わりません。[できること（英語）](docs/settings.md#lighter-shaders)。
- **試せる新しいMod**：建築、移動、収納、写真など。下の一覧にあります。
- **Vanilla Mode（オリジナルモード）**：Pokopiaを元のまま遊べます。**Extras** でオンにします。デスクトップアプリでは **Settings → Open Setup** にあります。
- **Androidスマホでシェーダーパックを作成（ベータ）**：[スマホアプリ（英語）](docs/phone-app.md)が、ご自身のダンプからパックを作ります。
- **2027年末までのイベント**：ゲーム内カレンダーのイベント5つを **Time** タブに追加しました。

<details>
<summary><strong>すべての新しいModと、オンにする方法</strong></summary>

すべて最初はオフです。ゲーム内で **Settings → Testing** を開き、**Testing Features** をオンにしてから、使いたいものをオンにします。ゲームバージョン3.0.0が必要です。[それぞれの内容（英語）](docs/settings.md)。

| 目的 | Mod |
|---|---|
| **建築** | Building Camera, Free Building, Undo Last Block, Look-At Info |
| **移動** | Auto-Run, Minimap, Resident Finder, Pokedex Teleport, Go Home When Stuck |
| **記録** | Daily Checklist, Achievements, What's Missing, Item Finder, Legendary Tracker |
| **収納** | Cheaters Chest, Bigger Portal Pod, Bigger Stacks |
| **画面と色** | Free Photo Camera, Hide Screen Info, Camera Distance, Color Presets, Colorblind Assist |
| **お楽しみ** | Play as a Resident, Resident Battle, Your Own Music |
| **チート** | Free Crafting, Gathering Boost, Longer Food Power-Ups |

**Bigger Stacks**：Link Playの前や、PKP2NXなしでそのセーブを使う前に、オフにして、99を超えるスタックがないことを確認してください。ゲーム自体が、それより大きいスタックを99に減らします。

</details>

すべての変更点と、以前のバージョンの内容は[変更履歴](CHANGELOG.md#pkp15)（英語）にあります。

### PKP1.5 の既知の問題

- **WindowsでPKP1.4.4から更新する場合**：PKP1.4.4の更新プログラムはまだ古いものです。「the app did not close」と表示されたら、もう一度 **Update Now** を選んでください。ウイルス対策ソフトがファイルを使用していると、更新が途中で止まることがあります。その場合は[新しいアプリをダウンロード](../../releases/latest)し、アプリのフォルダーに上書きで展開してください。
- **小さいシェーダーパック**：Switchには、次の更新まで大きいパックが残ることがあります。**PKP2NX Rescue** でPKP1.5より前のバージョンに戻せる間は、そのバージョンに必要なためです。
- **新しいMod**：新しい機能なので、先にセーブをバックアップしてください。うまく動かないものがあれば教えてください。
- **ゲームのバージョン 3.0.1：** まだ対応していません。今のところ 3.0.0 のままにしてください。

**作業中**：ゲームのバージョン3.0.1への対応と、にぎやかな街でのフレームレートの向上。リリースまでに予定が変わることがあります。

<a id="updating-to-pkp15"></a><a id="updating-to-pkp144"></a><a id="updating-to-pkp143"></a><a id="updating-to-pkp142"></a><a id="updating-to-pkp141"></a>
## PKP1.5 へのアップデート

セーブ、設定、シェーダーはそのまま残ります。

1. **セーブをバックアップする**：SwitchのPKP2NXアプリで **Saves → Back Up Now** を開きます。
2. **Switchを更新する**：**App Settings → Updates → Check for Update** に進みます。更新がオフの場合は、先に **Turn Updates On / Off** を選びます。更新後にアプリを一度開いてください。
3. **パソコンを更新する**：デスクトップアプリを開き、更新を受け入れます。
4. **小さいパックにする**：ゲームを一度起動します。次に、デスクトップアプリで **Copy and Install** を選びます。

<details>
<summary><strong>PKP1.4.3以前、またはゲームバージョン2.0.1aから更新する場合</strong></summary>

| 使っているもの | やること |
|---|---|
| **PKP1.4.1からPKP1.4.3** | 同じ手順です。**Windowsでは、[リリースページ](../../releases)から新しいデスクトップアプリをダウンロード**し、新しいフォルダーに展開してください。**Update Now** ボタンは、WindowsではPKP1.4.4から使えます。 |
| **PKP1.4** | Switch で PKP2NX アプリを開き、**This App → Updates** を選びます。アップデートがオフの場合は、先に **Turn Updates On / Off** を選びます。次に **Check for Update** を選びます。Mac と Linux では、デスクトップアプリを開いてアップデートを受け入れます。**Windows では、新しいデスクトップアプリを**[リリースページ](../../releases)からダウンロードし、新しいフォルダーに展開してください。**Update Now** ボタンは、Windows では PKP1.4.4 から動作します。 |
| **PKP1.3 から PKP1.3.2** | Switch で PKP2NX アプリを開き、**System → Updates** を選びます。アップデートがオフの場合は、先に **Turn Updates On / Off** を選びます。次に **Check for Update** を選びます。Mac と Linux では、デスクトップアプリを開いてアップデートを受け入れます。**Windows では、新しいデスクトップアプリを**[リリースページ](../../releases)からダウンロードし、新しいフォルダーに展開してください。**Update Now** ボタンは、Windows では PKP1.4.4 から動作します。 |
| **PKP1.3 から PKP1.3.2 で、Link Play を使う** | 上の手順を行います。次に、デスクトップアプリで **Prepare Pokopia** と **Copy and Install** を選びます。Switch で PKP2NX アプリを開き、**Install** を選びます。一緒に遊ぶすべての本体で行ってください。古いタイトルの本体からは、新しいタイトルの本体が見えません。 |
| **PKP1.2.3 以前** | <a id="updating-to-pkp13"></a>先に [PKP1.3 の手順](https://pkp2nx.com/install#update-13)を一度行ってください。タイトルをビルドし直して、セーブデータが 64 MiB を超えられるようにします。 |
| **ゲームのバージョン 2.0.1a** | デスクトップアプリをアップデートしてから、ゲームをもう一度本体にコピーします。本体上でのアップデートには、ゲームのバージョン 3.0.0 が必要です。 |
| **更新後、Lighter Shadersをすべて使うには** | デスクトップアプリで **See Every Step → Shader Pack → Build Again** を選び、次に **Copy and Install** を選びます。PKP1.4以降のパックなら数分で終わり、古いパックではもっと時間がかかります。 |

このページの名前は、PKP1.4.1 以降のアプリでは **App Settings**、PKP1.4 では **This App**、
それより前では **System** です。

</details>

<a id="performance"></a>
## パフォーマンス

私たちの本体で、携帯モード、Pokopia 3.0.0で計測しました。結果は、設定、クロック、ゲーム内の場所によって変わります。

**PKP1.5の新しい結果**

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-15-pack-dark.svg">
  <img alt="フルのシェーダーパックのサイズ：PKP1.5より前は4.15 GB、PKP1.5では0.97 GB" src="docs/img/perf-15-pack-light.svg">
</picture>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-15-lighter-dark.svg">
  <img alt="Switch V2でのLighter Shadersの1フレームあたりのグラフィック処理時間：オフで41.8 ms、オンで34.5 ms" src="docs/img/perf-15-lighter-light.svg">
</picture>

グラフィックの処理時間が減っても、フレームが増えるとは限りません。プロセッサーが限界になっている場面では、フレームレートは変わりません。

**3D解像度（3D Resolution）**（PKP1.4.3で計測）

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-143-upscaling-dark.svg">
  <img alt="Switch V2での平均フレームレート。1280x720と、初期設定のアップスケーリングを使った960x540の比較。静止時：23.5と31.0 fps。カメラを回したとき：23.1と28.2。2つ目の場所：21.4と28.7" src="docs/img/perf-143-upscaling-light.svg">
</picture>

3Dの画面を小さく描くと速くなり、**Upscaling**（アップスケーリング）でくっきり見えるようになります。

**クロック**（PKP1.4で計測）

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-14-clocks-dark.svg">
  <img alt="クロック別の平均フレームレート。通常のクロック：Switch V1は22.2、Switch Liteは23.8 fps。メモリのみ1600 MHz：22.5と24.6。CPUのみ1785 MHz：22.2と24.5。おすすめのクロック：29.4と28.4" src="docs/img/perf-14-clocks-light.svg">
</picture>

おすすめは、CPU 1224 MHz、GPU 768 MHz、メモリ1600 MHzです。PKP2NXはオーバークロックを行いません。別のクロック変更ツールが必要で、ご自身の責任で行ってください。

計測の方法、起動時間、フレーム生成、各設定の負荷、以前のデータ：**[パフォーマンスガイド（英語）](docs/performance.md)**。

<a id="help-and-guides"></a>
## ヘルプとガイド

困ったときは、**[Discord](https://discord.pkp2nx.com)** で質問するか、[バグを報告](../../issues)してください。バグ報告、テスト結果、島の画像を歓迎します。ゲームのファイルやキーを求める投稿はお断りします。

| ガイド（英語） | 役に立つ場面 |
|---|---|
| [初心者向けセットアップガイド](docs/setup-guide.md) | カスタムファームウェア、SDカード、最初のインストール |
| [デスクトップアプリ](docs/gui.md) · [パソコン別の注意点](docs/computer-notes.md) | アプリの全ページと、Windows、Linux、Macでの起動方法 |
| [スマホアプリ（ベータ）](docs/phone-app.md) | Androidスマホでシェーダーパックを作る |
| [設定とMod](docs/settings.md) | 各設定とModの内容、おすすめのクロック |
| [Link PlayとCloud Islands](docs/cloud-islands.md) | 家でいっしょに遊ぶ |
| [セーブの移動](docs/save-transfer.md) | エミュレーター、PC版、別の本体からの移動と、その逆 |
| [ムービーガイド](docs/movies.md) | LinuxとMacでffmpegを入手する |
| [言語パック](docs/language-packs.md) | コミュニティのファン翻訳（同梱なし、PKP2NXではテストしていません） |
| [既知の制限](docs/known-limits.md) | まだ動かないものと、テストしていないもの |
| [FAQ](docs/faq.md) | よくある質問とトラブル |

<details>
<summary><strong>Mod制作者、テスター、開発者の方へ</strong></summary>

この部分は[英語のREADME](README.md#help-and-guides)にだけあります。

</details>

## ウェブサイト

| ページ | 内容 |
|---|---|
| [インストールガイド](https://pkp2nx.com/install) · [必要なもの](https://pkp2nx.com/requirements) | 手順と、各リリースのダウンロード一覧 |
| [機能](https://pkp2nx.com/features) · [パフォーマンス](https://pkp2nx.com/performance) | PKP2NXが追加するものと、すべての計測結果 |
| [Pokopia 攻略ガイド](https://pkp2nx.com/guide) | 無料の攻略ガイド：スキル、すみか、クラフト、食べ物、島、イベント |
| [ヘルプ](https://pkp2nx.com/help) · [テスト](https://pkp2nx.com/testing) | 質問への答えと、自分の本体で試せるテスト |

## FAQ

<a id="rebuild-141"></a>**PKP1.5のためにシェーダーパックを作り直す必要はありますか？**
いいえ。ただし **Lighter Shaders** をすべて使うには、新しいシェーダーを一度追加してください。デスクトップアプリで **See Every Step → Shader Pack** を開いて **Build Again**（もう一度作成）を選び、最初のページに戻って **Copy and Install** を選びます。パックがPKP1.4以降のものなら数分で終わります。それより古いパックはもっと時間がかかります。最後に作成したのがPKP1.4.1より前なら、**SGSR 1** と **Catmull-Rom** も追加され、標準の **Bilinear + Sharpening** が1280x720未満で実際に画面をくっきりさせるようになります。

**アップデートで悪くなりました。どう戻せますか？**
**App Settings → Updates → Undo Last Update** で前のファイルに戻せます（**Keep This Update** を
選ぶまで）。アプリがまったく起動しないときは、ホームブリューメニューの別アプリ
**PKP2NX Rescue** を開いてください。

**TV モードで動きますか？ 有機 EL モデルでは？**
TV モード：はい。有機 EL モデル：Switch V2 とチップと
メモリが同じなので同じように動くはずですが、まだ試していません。私たちは Switch V1、V2、
Lite でテストしています。

**改造していない純正ファームウェアで動きますか？**
いいえ。ゲームは署名のない NSP としてインストールされるため、署名パッチ入りの
Atmosphère が必要です。

**ゲーム、キー、ダンプはどこで手に入りますか？**
ここではありません。自分が所有するゲームのダンプだけを、自分の本体で使って
ください。ゲームのファイル、キー、ダンプを求める依頼はクローズします。

**PKPal とは何ですか？ PKP2NX と一緒に使えますか？**
PKPal は同じ開発者による別のプロジェクトで、Linux、Android、Windows、macOS
向けです。2 つは一緒に使えます。PKPal は PKP2NX の標準のセーブデータに対応して
います（先にセーブデータをバックアップしてください）。PKP1.4-pre1 と PKPal
1.0.0-pre1 以降では、家庭内ネットワークの Link Play でお互いを訪問できます。
開発版を使い、Switch V1 と Android スマートフォンの間で双方向にテストしました。
必要なのは、遊ぶ機器に合うほうだけです。PKPal が何をもとにしているか、および
そのウェブサイト：[ヘルプページの PKPal](https://pkp2nx.com/help#faq-14-pkpal)（英語）。

そのほかの回答：[FAQ](docs/faq.md)（英語）と[ウェブサイトのヘルプ](https://pkp2nx.com/help)。

## プロジェクトを応援する

PKP2NXが動いたら、ぜひ**このプロジェクトにスターを**付けて（このページ右上の ☆ Star ボタン）、Pokopiaを遊んでいる友だちに教えてください。無料で、ほかのプレイヤーがPKP2NXを見つける助けになります。

## 法的事項

PKP2NXは、ゲームを所有している方のためのものです。使うダンプは自分が所有するゲームのもので、本体も自分のものでなければなりません。

PKP2NX には、ゲームのファイル、キー、証明書、任天堂のコードは一切含まれて
いません。キーはあなたの PC に残り、タイトルのパックにだけ使われます。ダンプ
から作ったもの（タイトル、シェーダーパック、ムービーパック）にはゲームの
データが含まれるので、共有しないでください。

自分で立てる Cloud Islands への対応は、あなたが管理するハードウェアでの
プライベートなローカルネットワークプレイ専用です。任天堂の公式オンライン
サービスには接続せず、本体の BAN を回避するものでもありません。emuMMC では
任天堂のサーバーをブロックしたままにしてください（`127.0.0.1 *nintendo*`）。

ゲーム、キー、ダンプの入手方法についての質問はクローズします。

PKP2NX は独立したプロジェクトです。Nintendo、Creatures Inc.、GAME FREAK inc.、
The Pokémon Company とは提携しておらず、承認や後援も受けていません。
Nintendo Switch は Nintendo の商標です。Pokémon、Pokopia、その他のゲーム名と
会社名は各所有者の商標であり、ここでは PKP2NX がどのゲームで動くかを示すため
だけに使っています。スクリーンショットは、オープンソースのフォントで描いた
PKP2NX 自身の設定画面で、ゲームのアートは含まれていません。

## クレジット

PKP2NXの土台となったプロジェクトは、[英語のREADME](README.md#credits)に記載しています。

## ライセンス

GPL-3.0-or-later。[LICENSE](LICENSE)をご覧ください。詳細は[英語のREADME](README.md#license)にあります。
