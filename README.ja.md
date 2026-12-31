<!-- i18n source: 4926f71548599d68cd2e4ced3a2234158ed75f6d11dffab963053f8171b04530 -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/badge/release-latest-2ea44f)](../../releases/latest)
[![Downloads](https://img.shields.io/badge/downloads-all%20releases-blue)](../../releases)
[![Star this project](https://img.shields.io/badge/%E2%98%86-star%20this%20project-gold)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> これは[英語の README](README.md) のうち、プレイヤー向けの部分の翻訳です。内容が食い違う場合は英語版が正です。技術的な部分（ビルド、Mod、技術詳細、クレジット、ライセンス）は[英語の README](README.md) にだけあります。

PKP2NX は、あなた自身のゲームのダンプから **Pokopia** を Switch 1 でネイティブに
動かします。Pokopia 専用（ゲームのバージョン 3.0.0 と 2.0.1a）です。家庭内 Wi-Fi での
Link Play、自分で立てる Cloud Islands、Mod、セーブのバックアップ、セーブエディター、
本体上でのアップデートを追加します。ゲームを所有し、自分のダンプを用意する必要が
あります。ゲームのデータは一切含まれていません。

PKP2NX は traumzip 氏の [Ounce2NX](https://github.com/traumzip/Ounce2NX) を土台に始まり、
その後、独自のコードとして書き直されました。

<p align="center">
  <img alt="PKPal2NXのロゴ" src="docs/img/logo.png" width="640">
</p>

**最新リリース：[PKP1.5](../../releases/latest)** ·
**ウェブサイト：[pkp2nx.com](https://pkp2nx.com/)** ·
**[バグを報告](../../issues)**

PKP2NX が動いたら、ぜひ**このプロジェクトにスターを**付けてください（このページ
右上の ☆ Star ボタン）。無料で、ほかの Pokopia プレイヤーが PKP2NX を見つける
助けになります。

## アプリについて

PKP2NX には 3 つのアプリがあります。遊ぶには最初の 2 つが必要です。スマホアプリは任意です。

| アプリ | 動く場所 | できること |
|---|---|---|
| **デスクトップアプリ** | Windows、Mac、Linux | ご自身のダンプから Pokopia を準備し、シェーダーパックを作り、すべてを Switch へコピーします。セーブのバックアップのコピーをパソコンに保存することもできます。**まずはここから。** |
| **PKP2NX アプリ** | お使いの Switch | ゲームのタイトルのインストール、グラフィック設定の変更、セーブのバックアップと編集、Link Play と Cloud Islands の設定、アップデートを行います。 |
| **[スマホアプリ（ベータ）](docs/phone-app.md)** | Android | シェーダーパックをスマホで作るので、いちばん時間のかかる手順をパソコンで行う必要がありません。ただし、ゲームのタイトルを作るために、パソコンが一度は必要です。 |

Mod とチートは、これらのアプリではなく、ゲーム内の **Settings** メニューにあります。

詳しくは（英語）：[デスクトップアプリ](docs/gui.md) · [Switch の設定](docs/settings.md) · [スマホアプリ](docs/phone-app.md)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/switch-home-dark.png">
  <img alt="Switch の PKP2NX アプリ。Graphics Settings、Saves、Extras、Something Wrong、App Settings のタイルが並んでいる" src="docs/img/switch-home.png">
</picture>

## ウェブサイト

| ページ | 内容 |
|---|---|
| [インストールガイド](https://pkp2nx.com/install) | 手順と、各リリースのダウンロード一覧 |
| [必要なもの](https://pkp2nx.com/requirements) | 本体と PC に必要なもの |
| [機能](https://pkp2nx.com/features) | PKP2NX が追加するもの（両方のアプリの画像つき） |
| [Pokopia 攻略ガイド](https://pkp2nx.com/guide) | 無料の攻略ガイド：スキル、すみか、クラフト、食べ物、イベント |
| [ヘルプと FAQ](https://pkp2nx.com/help) | よくある質問とトラブルへの答え |
| [パフォーマンス](https://pkp2nx.com/performance) | すべての計測結果（グラフと使った設定つき） |
| [テスト](https://pkp2nx.com/testing) | 自分の本体で試せるテストと報告のしかた |

## コミュニティ

NX2NX1 の Discord にご参加ください: [discord.pkp2nx.com](https://discord.pkp2nx.com)。NX2（Switch 2）のゲームを NX1（Switch 1）へ移植することについて学び、調べるためのサーバーで、主にこのような Ounce2NX のフォーク向けです。バグ報告、テスト結果、フォークの紹介を歓迎します。ご自身で合法的に入手したゲームのコピーが必要です。ゲームファイル、キー、ダンプ、海賊版の要求は禁止です。

### PKP2NX を育てるために

- **Discord に参加**:インストールのヘルプ、新バージョンのお知らせ、ほかのプレイヤーとの交流ができます。
- **プロジェクトにスターを**:GitHub のこのページ右上の ☆ Star ボタンを押してください。
- **友達に伝える**:Switch 1 で Pokopia を遊ぶ友達に [pkp2nx.com](https://pkp2nx.com/) を送ってください。
- **作ったものを見せる**:PKP2NX で動く島のスクリーンショットや動画を Discord に投稿してください。
- **テスト結果やバグ報告を送る**([方法](https://pkp2nx.com/testing))。報告のたびに次のバージョンが良くなります。

## PKP1.5 の新機能

- **シェーダーパックが大幅に小さく**：サイズは約4分の1で、すべてのシェーダーが入ったままです。フルパックは4.15 GBから0.97 GBになりました。新しいパックは最初から小さく作られます。古いパックがある場合は、次にSwitchへコピーするときにデスクトップアプリが小さくします。[詳細（英語）](docs/faq.md#can-the-shader-pack-be-smaller)。
- **Lighter Shaders（軽いシェーダー）がさらに軽く**：ライティングと最終画面の処理で、グラフィックチップの負担が減りました。新しいプレイヤーは最初からオンです。すでに遊んでいる方の設定は変わりません。[できることと理由（英語）](docs/settings.md#lighter-shaders)。
- **Vanilla Mode（オリジナルモード）**：Mod、チート、追加のタブなしで、Pokopiaを元のまま遊べます。**Extras** でオンにします。デスクトップアプリでは **Settings → Open Setup** にあります。
- **Androidスマホでシェーダーパックを作成（ベータ）**：時間のかかる手順のためのパソコンがない方へ。新しいPKP2NXスマホアプリが、ご自身のダンプからパックを作ります。インターネットには接続せず、本体のキーを求めることもありません。ただし、ゲームのタイトル（NSP）を作るために、パソコンが一度は必要です。[使い方（英語）](docs/phone-app.md)。
- **2027年末までのイベント**：ゲーム内カレンダーのイベント5つを **Time** タブに追加しました。最初は1月のHide-and-Sneak Contestです。
- **Windowsでの更新がより安全に**：ウイルス対策ソフトがファイルを使用中でも、アプリが途中で止まらなくなりました。
- **その他の修正**：Switchがデータを受け取っていないとき、USBコピーが早めにお知らせします。ゲームバージョン2.0.1aでのコピーが止まらなくなり、8 GBの本体でExtra Memoryがより安全になりました。

### 試せる新しいMod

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

<details>
<summary><b>PKP1.4.1からPKP1.4.4までの新機能</b></summary>

#### PKP1.4.4

- **Windows でのデスクトップアプリの更新**：**Update Now** ボタンは、このバージョンから動作します。今お使いのアプリではまだ使えないため、もう一度だけ[新しいアプリをダウンロード](#updating-to-pkp144)してください。
- **Switch で Frame Generation のファイルを作成**：PKP2NX アプリだけでも作れるようになりました。パソコンのアプリは不要です。お持ちの Lossless Scaling の Lossless.dll は引き続き必要です。[手順（英語）](docs/settings.md#experimental-frame-generation-lsfg)。
- **アプリを閉じるときのエラー**：HOME メニューの専用アイコンから PKP2NX アプリを開いた場合、閉じるときにエラーが出ることがありました。修正しました。
- **USB マウスの照準**：選ばれるブロックがカーソルからずれていました。カーソルの真下になるように修正しました。

#### PKP1.4.3

- **ボタン 1 つで Link Play に対応**：Switch で PKP2NX アプリを開き、**Extras → Link Play Support** で **Install**（インストール）を選び、本体を再起動します。Link Play に必要なプログラム、spacemeowx2 氏の **ldn_mitm** が PKP2NX に付属するようになりました。
- **Cloud Islands の設定が簡単に**：自分の島サーバーがある場合は、**Extras → Cloud Islands → Your Island Server** で **Find It for Me**（自動で探す）を選びます。ファイルのコピーも再起動もいりません。
- **低い 3D Resolution（3D 解像度）でもよりはっきりした画面に**：1280x720 より小さく描画するときも、地面や壁の細かい部分がより多く残ります。
- **新しいプレイヤーはすべての Mod がオフで始まります**：使いたいものをゲーム内の **Settings → Mods** で選んでください。すでに遊んでいる場合、Mod の設定は変わりません。
- **Box Tabs が動くようになりました**：収納ボックスにページを追加する Mod です。これまでは一度もオンになりませんでした。

#### PKP1.4.1

- **よりなめらかな Frame Generation（フレーム生成）**：追加フレームのほぼすべてが画面に表示される
  ようになりました。Switch V1 での私たちのテストでは、以前は半分が失われていました。この機能はまだ
  試験的なもので、初期設定ではオフです。
- **より良いアップスケーリング（Upscaling）**：低い **3D Resolution**（3D 解像度）をよりくっきり
  見せる選択肢が 2 つ増えました。輪郭が最もシャープな **SGSR 1** と、**Catmull-Rom** です。
  **Bilinear + Sharpening** は、実際に映像をシャープにするようになりました。
  [速度と入手方法](docs/settings.md#upscaling)（英語）。
- **本格的なセーブエディター**：**PokoHexNX (Beta)** が **Extras** と **Saves** に入りました。バッグ、
  住民、わざ、アップグレード、コレクションを変更でき、どの変更も元に戻せます。最初にセーブデータを
  バックアップし、変更をゲームに反映することもできます。
- **わかりやすい名前**：**Picture** は **Graphics Settings** に、**This App** は **App Settings** に、
  **Steady Speed** は **Prioritize Performance** に、**Always Sharp** は **Prioritize Graphics** に
  変わりました。
- **USB マウス（試験的）**：本体をドックに置いた状態で、USB マウスをゲームのポインターとして使えます。先に両方の Joy-Con を本体から取り外してください。
- **Custom の選択がそのまま残る**：**Custom** を選んだ後に、アプリが別の選択肢を表示することは
  なくなりました。
- **ゲームのバグを 3 つ修正**：雪の結晶パーティーの料理用の鍋ですぐに料理できます。モジャンボはかせのアクセサリーも、また外せるようになりました。また、100,000 点の
  写真チャレンジが、英語表示で正しい数字を示すようになりました。

</details>

<details>
<summary><b>PKP1.4 の新機能</b></summary>

- **Pokopia のために書き直し**：Ounce2NX から始まったコードは、このゲーム専用に作った
  独自のコードになりました。その過程で、隠れていたバグも数多く修正しました。
- **新しい見た目**：両方のアプリのデザインが新しくなり、ライトモードとダークモードに
  対応しました。デスクトップアプリの最初のページには、いつも次にやることが表示されます。
- **セーブのページ**：ほかのアプリを使わずに、Switch 上でセーブデータをバックアップ、
  復元、削除できます。
- **インストーラーを内蔵**：デスクトップアプリで作ったタイトルを PKP2NX アプリが
  インストールするので、別のインストーラーは不要になりました。
- **4 番目の CPU コアの共有（任意）**：手元の Switch Lite と Switch V1 では、1 秒あたりの
  フレーム数が約 5% 増えました。どちらも CPU 1224 MHz、GPU 845 MHz にオーバークロック
  しています。初期設定ではオフです。
- **Lighter Shaders（軽いシェーダー、任意）**：影をオフにしているときに、グラフィックス
  チップの負担を減らします。初期設定ではオフです。
  [何をするのか、その理由](docs/settings.md#lighter-shaders)（英語）。
- **起動とシェーダーのビルドを高速化**：Switch Lite でタイトル画面が出るまでの時間が、
  112 秒から約 74 秒になりました。小型の Windows ノート PC では、シェーダーのビルド時間が
  約 40% 短くなりました。
- **ロード画面とタイトル画面のスキップ**：起動中に表示する画像を選んだり、セーブデータへ
  直接進んだりできます。

</details>

すべての変更、修正、既知の問題は[変更履歴](CHANGELOG.md#pkp15)（英語）にあります。

### PKP1.5 の既知の問題

- **WindowsでPKP1.4.4から更新する場合**：PKP1.4.4の更新プログラムはまだ古いものです。「the app did not close」と表示されたら、もう一度 **Update Now** を選んでください。ウイルス対策ソフトがファイルを使用していると、更新が途中で止まることがあります。その場合は[新しいアプリをダウンロード](../../releases/latest)し、アプリのフォルダーに上書きで展開してください。
- **小さいシェーダーパック**：Switchには、次の更新まで大きいパックが残ることがあります。**PKP2NX Rescue** でPKP1.5より前のバージョンに戻せる間は、そのバージョンに必要なためです。
- **新しいMod**：新しい機能なので、先にセーブをバックアップしてください。うまく動かないものがあれば教えてください。
- **ゲームのバージョン 3.0.1：** まだ対応していません。今のところ 3.0.0 のままにしてください。

### 作業中

- **ゲームのバージョン 3.0.1：** PKP2NX を対応させる準備をしています。
- **パフォーマンス：** にぎやかな街でのフレームレートを上げる作業をしています。

リリースまでに予定が変わることがあります。

<a id="updating-to-pkp15"></a><a id="updating-to-pkp144"></a><a id="updating-to-pkp143"></a><a id="updating-to-pkp142"></a><a id="updating-to-pkp141"></a>
## PKP1.5 へのアップデート

セーブ、設定、シェーダーはそのまま残ります。先にセーブをバックアップしてください。PKP2NXアプリで **Saves → Back Up Now** を開きます。

| 使っているもの | やること |
|---|---|
| **PKP1.4.4** | SwitchでPKP2NXアプリを開き、**App Settings → Updates → Check for Update** に進みます。更新がオフの場合は、先に **Turn Updates On / Off** を選びます。更新後にアプリを一度開いてください。パソコンではデスクトップアプリを開き、更新を受け入れます。 |
| **PKP1.4.1からPKP1.4.3** | 同じ手順です。**Windowsでは、[リリースページ](../../releases)から新しいデスクトップアプリをダウンロード**し、新しいフォルダーに展開してください。**Update Now** ボタンは、WindowsではPKP1.4.4から使えます。 |
| **PKP1.4** | Switch で PKP2NX アプリを開き、**This App → Updates** を選びます。アップデートがオフの場合は、先に **Turn Updates On / Off** を選びます。次に **Check for Update** を選びます。Mac と Linux では、デスクトップアプリを開いてアップデートを受け入れます。**Windows では、新しいデスクトップアプリを**[リリースページ](../../releases)からダウンロードし、新しいフォルダーに展開してください。**Update Now** ボタンは、Windows では PKP1.4.4 から動作します。 |
| **PKP1.3 から PKP1.3.2** | Switch で PKP2NX アプリを開き、**System → Updates** を選びます。アップデートがオフの場合は、先に **Turn Updates On / Off** を選びます。次に **Check for Update** を選びます。Mac と Linux では、デスクトップアプリを開いてアップデートを受け入れます。**Windows では、新しいデスクトップアプリを**[リリースページ](../../releases)からダウンロードし、新しいフォルダーに展開してください。**Update Now** ボタンは、Windows では PKP1.4.4 から動作します。 |
| **PKP1.3 から PKP1.3.2 で、Link Play を使う** | 上の手順を行います。次に、デスクトップアプリで **Prepare Pokopia** と **Copy and Install** を選びます。Switch で PKP2NX アプリを開き、**Install** を選びます。一緒に遊ぶすべての本体で行ってください。古いタイトルの本体からは、新しいタイトルの本体が見えません。 |
| **PKP1.2.3 以前** | <a id="updating-to-pkp13"></a>先に [PKP1.3 の手順](https://pkp2nx.com/install#update-13)を一度行ってください。タイトルをビルドし直して、セーブデータが 64 MiB を超えられるようにします。 |
| **ゲームのバージョン 2.0.1a** | デスクトップアプリをアップデートしてから、ゲームをもう一度本体にコピーします。本体上でのアップデートには、ゲームのバージョン 3.0.0 が必要です。 |
| **更新後、小さいパックにするには** | Switchでゲームを一度起動します。その後、デスクトップアプリで **Copy and Install** を選びます。 |
| **更新後、Lighter Shadersをすべて使うには** | デスクトップアプリで **See Every Step → Shader Pack → Build Again** を選び、次に **Copy and Install** を選びます。PKP1.4以降のパックなら数分で終わり、古いパックではもっと時間がかかります。 |
| **PKP2NX を初めて使う** | [クイックスタート](#quick-start)から始めてください。 |

このページの名前は、PKP1.4.1 以降のアプリでは **App Settings**、PKP1.4 では **This App**、
それより前では **System** です。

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
   `PKP2NX-macos-arm64.zip`（Apple シリコンの Mac）。各システムの注意点は下にあります。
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

<details>
<summary><strong>Windows の注意点</strong></summary>

1. [Releases](../../releases) から `PKP2NX-windows-x86_64.zip` をダウンロード
   し、ASCII 文字だけの簡単なパスに展開します（例：`C:\PKP2NX`。パスに
   スペースや日本語などの文字を入れないでください）。
2. `bin\pkp2nx-gui.exe` を実行します。Windows Defender SmartScreen が署名の
   ないアプリだと警告したら、**詳細情報** -> **実行** をクリックします。
3. **Connection** で **Wi-Fi (FTP)**、**USB Cable**（USB ケーブル）、または
   **SD Card Folder**（SD カードのフォルダー）を使います。

</details>

<details>
<summary><strong>WSL2 経由の Windows（代わりの方法）</strong></summary>

Windows アプリがうまく動かないときは、Ubuntu を入れた WSL2 で Linux の
AppImage を動かします。

- ウィンドウには OpenGL ドライバーが必要です：
  `sudo apt install libgl1-mesa-dri`
- ファイル選択画面には zenity が必要です：`sudo apt install zenity`。ない
  場合はパスを入力します。`D:\switch\prod.keys` のような Windows のパスも
  使えます。
- ムービーの再エンコードには ffmpeg が必要です：`sudo apt install ffmpeg`（[ムービーガイド](docs/movies.md)）
- WSL2 が使えるのは PC のメモリの半分です。シェーダーパックのビルドでメモリが
  足りなくなったら、WSL の設定で WSL2 にもっと割り当て、`wsl --shutdown` で
  再起動します。
- ダンプは Linux のファイルシステム（たとえばホームフォルダー）に置いて
  ください。`/mnt/c` からの読み込みは遅くなります。
- USB でのコピーは Linux でテストしていますが、WSL2 ではしていません。

</details>

<details>
<summary><strong>Linux の注意点</strong></summary>

AppImage に一度だけ実行権限を付けてから起動します：

```bash
chmod +x PKP2NX-x86_64.AppImage
./PKP2NX-x86_64.AppImage
```

</details>

<details>
<summary><strong>macOS（Apple シリコン）の注意点</strong></summary>

> macOS 13 以降の Apple シリコン Mac（arm64）が必要です。GitHub に空いている
> Mac のビルドマシンがないと、Mac 版は Windows 版や Linux 版より少し遅れて
> 出ることがあります。実際の Mac での報告はまだありません。報告を歓迎します。

1. [Releases](../../releases) から `PKP2NX-macos-arm64.zip` をダウンロードして
   展開します（`PKP2NX.app` を `~/Downloads` または `/Applications` に置きます）。
2. アプリはアドホック署名しかないため、初めて開く前に一度だけ、ターミナルで
   macOS の検疫属性を消します：

   ```bash
   xattr -cr ~/Downloads/PKP2NX.app
   ```

   *（`PKP2NX.app` を `/Applications` に移した場合は、代わりに
   `xattr -cr /Applications/PKP2NX.app` を実行します。）*
3. `PKP2NX.app` を開きます。**Connection** で **Wi-Fi (FTP)** または
   **SD Card Folder**（SD カードのフォルダー）を使います（macOS には USB コピー用の MTP ドライバーが内蔵
   されていません）。

</details>

## FAQ

**PKP2NX はどうやってアップデートしますか？**
ホームブリューメニューで PKP2NX アプリを開き、**App Settings → Updates**（PKP1.4 では
**This App**、それより前は **System**）を選びます。署名済みのアップデートを PC なしで
インストールします。PKP1.2.3 以前からの場合は、デスクトップアプリが一度だけ必要です。
[PKP1.5 へのアップデート](#updating-to-pkp15)を見てください。

<a id="rebuild-141"></a>**PKP1.5のためにシェーダーパックを作り直す必要はありますか？**
いいえ。ただし **Lighter Shaders** をすべて使うには、新しいシェーダーを一度追加してください。デスクトップアプリで **See Every Step → Shader Pack** を開いて **Build Again**（もう一度作成）を選び、最初のページに戻って **Copy and Install** を選びます。パックがPKP1.4以降のものなら数分で終わります。それより古いパックはもっと時間がかかります。最後に作成したのがPKP1.4.1より前なら、**SGSR 1** と **Catmull-Rom** も追加され、標準の **Bilinear + Sharpening** が1280x720未満で実際に画面をくっきりさせるようになります。

**"not enough free storage space" と出て保存に失敗しました。**
それは PKP1.3 より前にあった 64 MiB の上限です（[#5](../../issues/5)）。JKSV で
バックアップしてから、[PKP1.3 の手順](https://pkp2nx.com/install#update-13)を行ってください。

**アップデートで悪くなりました。どう戻せますか？**
**App Settings → Updates → Undo Last Update** で前のファイルに戻せます（**Keep This Update** を
選ぶまで）。アプリがまったく起動しないときは、ホームブリューメニューの別アプリ
**PKP2NX Rescue** を開いてください。

**ゲームが黒い画面になって HOME メニューに戻ります。**
SD カードにゲームのファイルが足りないときは、Switch が知らせます。デスクトップアプリで
**Copy and Install** をもう一度選んでください。ただ黒い画面のままなら、本体にまだ
シェーダーパックがありません。**Prepare Pokopia** を選んでから、もう一度コピーしてください。

**ゲームの時計やイベントが何時間もずれて始まります。**
Mods メニューの Time タブにある **Time zone** の行を、本体のタイムゾーンに
合わせてください（ゲームのバージョン 3.0.0）。

**TV モードで動きますか？ 有機 EL モデルでは？**
TV モード：はい。有機 EL モデル：Switch V2 とチップと
メモリが同じなので同じように動くはずですが、まだ試していません。私たちは Switch V1、V2、
Lite でテストしています。

**改造していない純正ファームウェアで動きますか？**
いいえ。ゲームは署名のない NSP としてインストールされるため、署名パッチ入りの
Atmosphère が必要です。

**なぜ本体のキーが必要なのですか？**
PC でタイトル（NSP）をパックするためだけです。キーは絶対に共有しないで
ください。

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

ほかの答え：[ウェブサイトのヘルプと FAQ](https://pkp2nx.com/help)と
[docs/faq.md](docs/faq.md)（英語）。

## 法的事項

自分が所有するゲームのダンプだけを、自分の本体で使ってください。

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
