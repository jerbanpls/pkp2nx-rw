<!-- i18n source: 9889860494c8b554444942f35d4708bf5e3390c13befa4429a9ec1fb87c53ab4 -->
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

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/switch-home-dark.png">
  <img alt="Switch の PKP2NX アプリ。Picture、Saves、Extras、Something wrong、This app のタイルが並んでいる" src="docs/img/switch-home.png">
</picture>

**最新リリース：[PKP1.4](../../releases/latest)** ·
**ウェブサイト：[pkp2nx.com](https://pkp2nx.com/)** ·
**[バグを報告](../../issues)**

PKP2NX が動いたら、ぜひ**このプロジェクトにスターを**付けてください（このページ
右上の ☆ Star ボタン）。無料で、ほかの Pokopia プレイヤーが PKP2NX を見つける
助けになります。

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

## PKP1.4 の新機能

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

すべての変更、修正、既知の問題は[変更履歴](CHANGELOG.md#pkp14)（英語）にあります。

### PKP1.4 の既知の問題

- **Frame Generation（フレーム生成）：** 追加フレームの多くが画面に表示されず、動きが本来ほどなめらかになりません。この機能はまだ試験的なもので、初期設定ではオフです。
- **カスタムの画質設定：** **Custom** を選んだ後も、アプリに **Steady Speed** が使用中と表示されることがあります。設定は保存され、正しく働いています。表示だけが間違っています。
- **セーブエディター：** 見つけにくい場所にあります。**Saves** を開き、バックアップを選んでから **Edit a Copy of It** を選んでください。変更した内容で遊ぶには、編集したコピーを復元します。
- **読み込み画面：** Ditto、Light、Dark、Off の選択肢は、**Extras** ページのかなり下にある **Loading Screen** にあります。
- **Mac：** PKP1.4 の Mac 版ダウンロードはまだ準備できていません。

### PKP1.4.1 に向けて作業中

- **よりなめらかな Frame Generation：** 修正を私たちの本体でテストしています。
- **カスタムの画質設定：** 修正済みで、私たちの Switch V1 で動作しています。
- **使いやすいセーブエディター：** **Extras** に専用の場所ができ、手順が減ります。
- **わかりやすい名前：** **Picture** は **Graphics Settings** に、**This App** は **App Settings** に変わります。
- **より良いアップスケーリング：** より軽く、よりきれいな映像になる方法を探しています。
- **マウス対応：** 本体をドックに置いた状態で、ゲーム内で USB マウスを使えるように作業しています。

リリースまでに予定が変わることがあります。

<a id="updating-to-pkp14"></a>
## PKP1.4 へのアップデート

セーブデータ、設定、完成したシェーダーパックはそのまま残ります。念のため、先に **JKSV** で
セーブデータをバックアップしてください（ホームブリューメニュー → JKSV → Pokopia → Back Up）。

| 使っているもの | やること |
|---|---|
| **PKP1.3 以降** | Switch で PKP2NX アプリを開き、**System → Updates** を選びます。Mac と Linux では、デスクトップアプリを開いてアップデートを受け入れます。**Windows では今回だけ、新しいデスクトップアプリを**[リリースページ](../../releases)からダウンロードしてください。以前のバージョンの更新ボタンは Windows では動作しません。 |
| **PKP1.3 以降で、Link Play を使う** | 上の手順を行います。次に、デスクトップアプリで **Prepare Pokopia** と **Copy and Install** を選びます。Switch で PKP2NX アプリを開き、**Install** を選びます。一緒に遊ぶすべての本体で行ってください。古いタイトルの本体からは、新しいタイトルの本体が見えません。 |
| **PKP1.2.3 以前** | <a id="updating-to-pkp13"></a>先に [PKP1.3 の手順](https://pkp2nx.com/install#update-13)を一度行ってください。タイトルをビルドし直して、セーブデータが 64 MiB を超えられるようにします。 |
| **ゲームのバージョン 2.0.1a** | デスクトップアプリをアップデートしてから、ゲームをもう一度本体にコピーします。本体上でのアップデートには、ゲームのバージョン 3.0.0 が必要です。 |
| **PKP2NX を初めて使う** | [クイックスタート](#quick-start)から始めてください。 |

PKP1.4 にしたあとは、アップデートは **This App → Updates** にあります。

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
ホームブリューメニューで PKP2NX アプリを開き、**This App → Updates**（PKP1.4 より前は
**System → Updates**）を選びます。署名済みのアップデートを PC なしでインストールします。
PKP1.2.3 以前からの場合は、デスクトップアプリが一度だけ必要です。
[PKP1.4 へのアップデート](#updating-to-pkp14)を見てください。

**PKP1.4 のためにシェーダーパックをビルドし直す必要はありますか？**
いいえ。完成したシェーダーパックはそのまま使えます。PKP1.4 でビルドしたパックが必要なのは、
任意の設定 **Lighter Shaders** だけです。

**"not enough free storage space" と出て保存に失敗しました。**
それは PKP1.3 より前にあった 64 MiB の上限です（[#5](../../issues/5)）。JKSV で
バックアップしてから、[PKP1.3 の手順](https://pkp2nx.com/install#update-13)を行ってください。

**アップデートで悪くなりました。どう戻せますか？**
**This App → Updates → Undo Last Update** で前のファイルに戻せます（**Keep This Update** を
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
どちらもテストしていません。Switch V1 と Switch Lite の携帯モードで
テストしています。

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
