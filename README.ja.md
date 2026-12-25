<!-- i18n source: 3ad0a0e883eeca9bff7334d652aeec227331785895409fccfb1410a126e381b8 -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/badge/release-latest-2ea44f)](../../releases/latest)
[![Downloads](https://img.shields.io/badge/downloads-all%20releases-blue)](../../releases)
[![Star this project](https://img.shields.io/badge/%E2%98%86-star%20this%20project-gold)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> これは[英語の README](README.md) のうち、プレイヤー向けの部分の翻訳です。内容が食い違う場合は英語版が正です。技術的な部分（ビルド、Mod、技術詳細、クレジット、ライセンス）は[英語の README](README.md) にだけあります。

PKP2NX は、あなた自身のゲームのダンプから **Pokopia** を Switch 1 で
ネイティブに動かします。traumzip 氏の [Ounce2NX](https://github.com/traumzip/Ounce2NX) を
土台に始まったもので、Pokopia 専用（3.0.0 と 2.0.1a）です。Switch 1 での Link Play
（`ldn_mitm`）、自分で立てるローカルネットワークの Cloud Islands、Mod（3.0.0）、
セーブエディター、本体上でのアップデートを追加します。ゲーム内イベントも
動き、ゲーム自身の Settings メニューのタイムトラベル（3.0.0）で過去のイベントに行くことも
できます。ゲームを所有し、自分のダンプを用意する必要があります。ゲームの
データは一切含まれていません。

**最新リリース：[PKP1.3.2](../../releases/latest)** ·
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
| [機能](https://pkp2nx.com/features) | PKP2NX が追加するもの（設定アプリの画像つき） |
| [Pokopia 攻略ガイド](https://pkp2nx.com/guide) | 無料の攻略ガイド：スキル、すみか、クラフト、食べ物、イベント |
| [ヘルプと FAQ](https://pkp2nx.com/help) | よくある質問とトラブルへの答え |
| [パフォーマンス](https://pkp2nx.com/performance) | すべての計測結果（グラフと使った設定つき） |
| [テスト](https://pkp2nx.com/testing) | 自分の本体で試せるテストと報告のしかた |


<a id="whats-new-in-pkp131"></a>
## コミュニティ

NX2NX1 の Discord にご参加ください: [discord.pkp2nx.com](https://discord.pkp2nx.com)。NX2（Switch 2）のゲームを NX1（Switch 1）へ移植することについて学び、調べるためのサーバーで、主にこのような Ounce2NX のフォーク向けです。バグ報告、テスト結果、フォークの紹介を歓迎します。ご自身で合法的に入手したゲームのコピーが必要です。ゲームファイル、キー、ダンプ、海賊版の要求は禁止です。

### PKP2NX を育てるために

- **Discord に参加**:インストールのヘルプ、新バージョンのお知らせ、ほかのプレイヤーとの交流ができます。
- **プロジェクトにスターを**:GitHub のこのページ右上の ☆ Star ボタンを押してください。
- **友達に伝える**:Switch 1 で Pokopia を遊ぶ友達に [pkp2nx.com](https://pkp2nx.com/) を送ってください。
- **作ったものを見せる**:PKP2NX で動く島のスクリーンショットや動画を Discord に投稿してください。
- **テスト結果やバグ報告を送る**([方法](https://pkp2nx.com/testing))。報告のたびに次のバージョンが良くなります。

## PKP1.3.2 の新機能

PKP1.3.2 は Switch 上（PKP2NX アプリの **System → Updates**）でも、デスクトップアプリでも
インストールでき、何も作り直す必要はありません。まだ PKP1.2.3 以前を使っている場合は、
セーブデータが大きくなれるように、先にデスクトップアプリで [PKP1.3 の手順](#updating-to-pkp13)を一度行ってください。

- **コミュニティの言語パック**：RomFS MOD として作られたファン翻訳を、ゲームの `langpack` フォルダーにコピーできます。
  PKP2NX は翻訳を同梱しません。[docs/language-packs.md](docs/language-packs.md) を参照してください。
- **自分のギフトファイルから Mystery Gift**（Online events がオンのとき）。PKP2NX にギフトは含まれません。
- **Copy to the console が先にダンプを確認し**、コピーが最後まで終わらなかったダンプを断ります
  （[#2](../../issues/2)）。
- **Testing タブ**（[#4](../../issues/4)）：Learn all moves が Jump、Dive、食べ物のブーストも解放します。
  新しい行 **Unlock emotes and photo styles** と **Complete the catalog**（レシピ、図鑑、生息地、料理）。
  先にセーブデータをバックアップしてください。
- 両方のアプリに Discord サーバーへの **コミュニティリンク**。

どれもまだ PKP2NX の開発者は本体で試していません。プレイヤーがテストします。問題があればログを送ってください。

すべての変更（英語）：[CHANGELOG.md](CHANGELOG.md#pkp132)。

<a id="updating-to-pkp13"></a>
## PKP1.3 へのアップデート

PKP1.3 では、セーブデータが 64 MiB で止まらず、ゲームが必要とするだけ大きく
なれるようになりました。いっぱいになったセーブの保存が失敗していた原因です
（[#5](../../issues/5)）。新しいサイズはインストール済みのタイトルに含まれる
ため、**タイトルを一度ビルドし直して、もう一度インストール**してください。
セーブデータはそのまま残ります。念のため、先に **JKSV** でバックアップして
ください。

| 使っているもの | やること |
|---|---|
| **デスクトップアプリ 1.2.3 以降**（Windows、Linux、Mac） | アプリを起動してアップデートを受け入れます。**Games → Pokopia**（PKP1.4-pre2 以降は **Dump**）を開き、**title** をビルドし（未完了と表示されます）、**Copy the title only** を押してから、Switch で NSP インストーラーを使って `/switch/pkp2nx/install/Pokopia.nsp` をインストールします。 |
| **1.2.3 より古いデスクトップアプリ** | [Releases](../../releases/latest) からアプリをダウンロードして起動し、同じ手順を行います。 |
| **Switch だけ**（System → Updates） | このアップデートには PC が必要と表示されます。デスクトップアプリの手順を一度だけ行ってください。次回以降のアップデートはまた Switch でインストールできます。 |
| **コマンドライン** | `git pull`、`make game PROFILE=games/pokopia`、`sdftp.py push-settings` と `push-game games/pokopia` のあと、タイトルをインストールします。 |
| **PKP2NX を初めて使う** | 追加の作業はありません。[クイックスタート](#quick-start)で修正済みのタイトルがビルドされます。 |


## PKP1.3 の新機能

- **セーブデータが大きくなれる**ようになりました（上記参照）。読み込みと保存の
  ときに使うメモリも減りました。
- ゲーム自身の **Settings** にある **Testing タブ**は残り、**初期設定ではオフ**
  です。**Testing features** をオンにすると表示されます。Building time
  skip、Finish crafting now、Auto-stack、Weather、Text
  speed、Time of day、Faster walking、Complete item list、Learn all moves、
  Max friendship、Unlock emotes and photo styles、Complete the catalog、Longer days、Add an item。使う前に JKSV でバックアップし、
  報告にはログ（`/switch/pkp2nx/games/pokopia/logs/last.log`）を添えてください。
- **セーブエディター**：わざとリアクションのホイール、Dive と食べ物のブースト、
  カタログ項目の個別解放。
- 修正：Text speed、Faster walking、Longer days が正しくビルドされ、オンに
  なるようになりました。Mac での ffmpeg の検出（[#3](../../issues/3)）。FTP
  でのコピーが "File exists" で止まらなくなりました。

すべての変更（英語）：[CHANGELOG.md](CHANGELOG.md#pkp13)。


### 必要なもの

- Atmosphère、署名パッチ、NSP インストーラーを入れた Switch 1
- ファームウェア：PKP2NX は 22.5.0 で動作確認しています。19.0.1 で試した 1 台では
  ゲームが起動しませんでした
- 自分で用意したゲームのダンプ：`exefs` と `romfs` フォルダー、または `.nup`
  ファイル。できればバージョン 3.0.0 を使ってください。2.0.1a では、Mod、ゲームの
  Settings に追加されるタブ、本体上でのアップデートは使えません
- 本体のキー（`prod.keys`）
- PC：Windows x64（代わりの方法として WSL2 上の Linux）、Linux、または Apple シリコンの Mac
- SD カードにファイルをコピーする方法：Switch の FTP アプリ、USB、または
  カードリーダー
- ffmpeg：アプリが Pokopia のムービーを小さくするのに使う無料のプログラムです。
  [ムービーガイド](docs/movies.md)を見てください（約 5 分）。Windows では
  PKP1.2.2 以降に ffmpeg が付属しているので、この手順は不要です。


<a id="quick-start"></a>
### クイックスタート

1. [Releases](../../releases/latest) または
   [インストールガイド](https://pkp2nx.com/install)からデスクトップアプリを
   ダウンロードします：`PKP2NX-windows-x86_64.zip`（Windows）、
   `PKP2NX-x86_64.AppImage`（Linux）、`PKP2NX-macos-arm64.zip`（Apple
   シリコンの Mac）。起動します（各システムの注意点は下にあります）。
2. **Setup** でキーのファイルを選びます。
3. **Console** で SD カードへのつなぎ方（FTP、USB、SD カードのフォルダー）を
   選び、接続をテストします。
4. **Games**（PKP1.4-pre2 以降は **Dump**）でゲームを開き、手順に従います：ダンプを選び、タイトルをビルドし、
   シェーダーパックとムービーパックをビルドして、すべてを本体にコピーします。
   ムービーパックには ffmpeg が必要です。入手方法は
   **[ムービーガイド](docs/movies.md)** にあります（Windows では PKP1.2.2
   以降に付属）。
5. Switch で、NSP インストーラーを使って `/switch/pkp2nx/install/<Name>.nsp`
   をインストールします（PKP1.2 より前に作った環境では、フォルダー名が変わる
   までは `/switch/ounce2nx/install/`）。そのあと HOME メニューからゲームを
   起動します。

各ゲームの設定は、ホームブリューメニューの **PKP2NX** アプリにあります。
PKP1.2 以降は、同じアプリが次回以降のアップデートもインストールします
（**System → Updates**）。カスタムファームウェアが初めての方は、まず
**[初心者向けセットアップガイド](docs/setup-guide.md)**（英語）を読んで
ください。エミュレーター、PC 版、別の本体からセーブを移すには：
**[Moving your save](docs/save-transfer.md)**。ファイルを手作業でコピーするには：
[docs/usage.md](docs/usage.md#copying-by-hand)。
コミュニティの言語パック（ファン翻訳。PKP2NX では未テスト、同梱なし）：
[docs/language-packs.md](docs/language-packs.md)（英語）。

<details>
<summary><strong>Windows の注意点</strong></summary>

1. [Releases](../../releases) から `PKP2NX-windows-x86_64.zip` をダウンロード
   し、ASCII 文字だけの簡単なパスに展開します（例：`C:\PKP2NX`。パスに
   スペースや日本語などの文字を入れないでください）。
2. `bin\pkp2nx-gui.exe` を実行します。Windows Defender SmartScreen が署名の
   ないアプリだと警告したら、**詳細情報** -> **実行** をクリックします。
3. **Console** で **FTP**、**USB (MTP)**、または **SD カードのフォルダー** を
   使います。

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
   展開します（`PKP2NX.app` が `~/Downloads` または `/Applications` に入ります）。
2. アプリはアドホック署名しかないため、初めて開く前に一度だけ、ターミナルで
   macOS の検疫属性を消します：

   ```bash
   xattr -cr ~/Downloads/PKP2NX.app
   ```

   *（`PKP2NX.app` を `/Applications` に移した場合は、代わりに
   `xattr -cr /Applications/PKP2NX.app` を実行します。）*
3. `PKP2NX.app` を開きます。**Console** で **FTP** または **SD カードの
   フォルダー** を使います（macOS には USB コピー用の MTP ドライバーが内蔵
   されていません）。

</details>


## FAQ

**PKP2NX はどうやってアップデートしますか？**
ホームブリューメニューで PKP2NX アプリを開き、**System → Updates** を選びます。
署名済みのアップデートを PC なしでインストールします。PKP1.1 からの場合は、先に
デスクトップアプリで PKP1.2 を一度インストールしてください。**PKP1.3 は例外**
です。タイトルをビルドし直すために、一度だけデスクトップアプリが必要です
（[PKP1.3 へのアップデート](#updating-to-pkp13)）。

**PKP1.3 のために何かする必要はありますか？**
はい、一度だけ。デスクトップアプリでタイトルをビルドし直して、もう一度
インストールしてください。これでセーブデータが 64 MiB を超えられます。
セーブデータは残ります。環境ごとの手順：[PKP1.3 へのアップデート](#updating-to-pkp13)。

**"not enough free storage space" と出て保存に失敗しました。**
それが PKP1.3 でなくなる 64 MiB の上限です（[#5](../../issues/5)）。JKSV で
バックアップしてから、上のとおりアップデートしてタイトルをビルドし直して
ください。

**アップデートで悪くなりました。どう戻せますか？**
**System → Updates → Undo last update** で前のファイルに戻せます（**Keep
this update** を押すまで）。設定アプリがまったく起動しないときは、ホーム
ブリューメニューの別アプリ **PKP2NX Rescue** を開いてください。

**ゲームが黒い画面になって HOME メニューに戻ります。**
PKP1.2.1 以降は、SD カードにゲームのファイルが足りないと Switch が知らせます。
デスクトップアプリで **Copy to the console** をもう一度実行してください。
ただ黒い画面のままなら、本体にまだシェーダーパックがありません。ビルドして
コピーしてください。

**ゲームの時計やイベントが何時間もずれて始まります。**
Mods メニューの Time タブにある **Time zone** の行を、本体のタイムゾーンに
合わせてください（PKP1.2 以降、ゲームのバージョン 3.0.0）。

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
