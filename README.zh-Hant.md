<!-- i18n source: 3ad0a0e883eeca9bff7334d652aeec227331785895409fccfb1410a126e381b8 -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/badge/release-latest-2ea44f)](../../releases/latest)
[![Downloads](https://img.shields.io/badge/downloads-all%20releases-blue)](../../releases)
[![Star this project](https://img.shields.io/badge/%E2%98%86-star%20this%20project-gold)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> 本文是[英文 README](README.md) 中寫給玩家的部分的翻譯。如有出入，以英文為準。技術部分（建置、模組、技術細節、致謝、授權）只在[英文 README](README.md) 中。

PKP2NX 使用你自己的遊戲 dump，讓 **Pokopia** 在 Switch 1 上原生執行。
它以 traumzip 的 [Ounce2NX](https://github.com/traumzip/Ounce2NX) 為基礎起步，只為 Pokopia
（3.0.0 和 2.0.1a）製作，並加入了 Switch 1 的 Link Play（`ldn_mitm`）、
自行架設的區域網路 Cloud Islands、模組（3.0.0）、存檔編輯器，以及在主機上直接更新。
遊戲內活動也能用，用遊戲內建 Settings 選單裡的時光旅行（3.0.0）甚至可以回到過去的活動。你必須擁有這款
遊戲並提供自己的 dump；本專案不包含任何遊戲資料。

**最新版本：[PKP1.3.2](../../releases/latest)** ·
**網站：[pkp2nx.com](https://pkp2nx.com/)** ·
**[回報問題](../../issues)**

如果 PKP2NX 對你有用，請**幫本專案按個星星**（本頁右上角的 ☆ Star 按鈕）。
這是免費的，還能幫助其他 Pokopia 玩家找到 PKP2NX。


## 網站

| 頁面 | 內容 |
|---|---|
| [安裝指南](https://pkp2nx.com/install) | 逐步說明，以及每個版本的下載清單 |
| [系統需求](https://pkp2nx.com/requirements) | 主機和電腦需要什麼 |
| [功能](https://pkp2nx.com/features) | PKP2NX 增加了什麼，附設定應用程式的截圖 |
| [Pokopia 遊戲攻略](https://pkp2nx.com/guide) | 免費玩家攻略：技能、棲息地、製作、食物、活動 |
| [說明與常見問題](https://pkp2nx.com/help) | 常見問題和故障的解答 |
| [效能](https://pkp2nx.com/performance) | 每次測量結果，附圖表和所用設定 |
| [測試](https://pkp2nx.com/testing) | 可在你的主機上重複的測試，以及如何回報 |


<a id="whats-new-in-pkp131"></a>
## 社群

歡迎加入 NX2NX1 Discord：[discord.pkp2nx.com](https://discord.pkp2nx.com)。這是一個關於將 NX2（Switch 2）遊戲移植到 NX1（Switch 1）的學習與研究伺服器，主要面向像本專案這樣的 Ounce2NX 分支（fork）。歡迎提交錯誤回報、測試結果和分支展示。你需要自己合法取得的遊戲副本。伺服器內禁止發布遊戲檔案、金鑰、dump 以及盜版請求。

### 幫助 PKP2NX 成長

- **加入 Discord**:取得安裝協助、新版本公告,還能和其他玩家交流。
- **給專案加星**:在 GitHub 上點擊本頁右上角的 ☆ Star 按鈕。
- **告訴朋友**:如果朋友在 Switch 1 上玩 Pokopia,把 [pkp2nx.com](https://pkp2nx.com/) 傳給他們。
- **分享你的成果**:在 Discord 發一張你在 PKP2NX 上執行的島嶼截圖或影片。
- **提交測試結果或錯誤回報**([方法](https://pkp2nx.com/testing))。每份回報都會讓下一個版本更好。

## PKP1.3.2 新內容

PKP1.3.2 可以在 Switch 上安裝（PKP2NX 應用程式，**System → Updates**），也可以用桌面應用程式安裝，
不需要重新建置任何東西。還在用 PKP1.2.3 或更早的版本？請先用桌面應用程式做一次
[PKP1.3 的步驟](#updating-to-pkp13)，這樣你的存檔才能變大。

- **社群語言包**：以 RomFS 模組形式製作的粉絲翻譯，可以複製到遊戲的 `langpack` 資料夾。
  PKP2NX 不附帶任何翻譯。參見 [docs/language-packs.md](docs/language-packs.md)。
- **用你自己的禮物檔案領取 Mystery Gift**（需開啟 Online events）。PKP2NX 不包含任何禮物。
- **Copy to the console 會先檢查傾印**，拒絕沒有複製完成的傾印（[#2](../../issues/2)）。
- **Testing 分頁**（[#4](../../issues/4)）：Learn all moves 也會解鎖 Jump、Dive 和食物加成；
  新增 **Unlock emotes and photo styles** 和 **Complete the catalog**（食譜、圖鑑、棲息地、料理）。
  請先備份存檔。
- 兩個應用程式裡都有 Discord 伺服器的**社群連結**。

PKP2NX 開發者還沒有在主機上試過其中任何一項：由玩家來測試。如果出了問題，請傳送你的記錄檔。

完整清單（英文）：[CHANGELOG.md](CHANGELOG.md#pkp132)。

<a id="updating-to-pkp13"></a>
## 更新到 PKP1.3

PKP1.3 讓你的存檔可以依遊戲需要變大，而不是停在 64 MiB——這正是存檔滿了之後
儲存失敗的原因（[#5](../../issues/5)）。新的大小寫在已安裝的標題裡，所以
**請重新建置一次標題並再次安裝**。你的存檔會保留。但還是請先用 **JKSV** 備份。

| 你使用的是 | 這樣做 |
|---|---|
| **電腦應用程式 1.2.3 或更新版本**（Windows、Linux、Mac） | 開啟應用程式並接受更新。開啟 **Games → Pokopia**（從 PKP1.4-pre2 起為 **Dump**），建置 **title**（它會顯示為未完成），按 **Copy the title only**，然後在 Switch 上用你的 NSP 安裝器安裝 `/switch/pkp2nx/install/Pokopia.nsp`。 |
| **早於 1.2.3 的電腦應用程式** | 從 [Releases](../../releases/latest) 下載應用程式，開啟後照同樣步驟操作。 |
| **只用 Switch**（System → Updates） | 它會提示這次更新需要電腦：照電腦應用程式的步驟做一次即可。之後的更新又可以在 Switch 上安裝。 |
| **命令列** | `git pull`、`make game PROFILE=games/pokopia`、`sdftp.py push-settings` 和 `push-game games/pokopia`，然後安裝標題。 |
| **第一次使用 PKP2NX** | 不需額外操作：[快速開始](#quick-start)建置的標題已經包含這個修正。 |


## PKP1.3 新內容

- **存檔可以依遊戲需要變大**（見上文），載入和儲存時使用的記憶體也更少。
- 遊戲內建 **Settings** 裡的 **Testing 分頁**保留，**預設關閉**：開啟
  **Testing features** 才看得到。包括 Building time skip、Finish crafting
  now、Auto-stack、Weather、Text speed、Time of day、
  Faster walking、Complete item list、Learn all moves、Max friendship、Unlock emotes and photo styles、Complete the catalog、
  Longer days 和 Add an item。使用前請用 JKSV 備份，回報問題時請附上記錄檔
  （`/switch/pkp2nx/games/pokopia/logs/last.log`）。
- **存檔編輯器**：招式輪盤和反應輪盤、Dive 和食物加成，以及單獨解鎖圖鑑項目。
- 修正：Text speed、Faster walking 和 Longer days 現在能正確建置和開啟；
  Mac 上的 ffmpeg 偵測（[#3](../../issues/3)）；FTP 複製不再因
  "File exists" 而中斷。

完整清單（英文）：[CHANGELOG.md](CHANGELOG.md#pkp13)。


### 你需要準備

- 一台裝有 Atmosphère、簽章修補和 NSP 安裝器的 Switch 1
- 韌體：PKP2NX 在 22.5.0 上測試。我們用 19.0.1 試過的那一台主機上，
  遊戲無法啟動
- 你自己的遊戲 dump：`exefs` 和 `romfs` 資料夾，或一個 `.nup` 檔案。
  盡量使用 3.0.0 版本：2.0.1a 沒有模組、遊戲 Settings 裡的額外分頁，也不能在主機上直接更新
- 你主機的金鑰（`prod.keys`）
- 一台電腦：Windows x64（備用方案是 WSL2 下的 Linux）、Linux，或 Apple 晶片的 Mac
- 把檔案複製到 SD 卡的方法：Switch 上的 FTP 應用程式、USB 或讀卡機
- ffmpeg，一個免費程式，應用程式用它來壓縮 Pokopia 的影片：見
  [影片指南](docs/movies.md)（大約 5 分鐘）。在 Windows 上，PKP1.2.2 及之後
  版本內建 ffmpeg：可以略過這一步。


<a id="quick-start"></a>
### 快速開始

1. 從 [Releases](../../releases/latest) 或
   [安裝指南](https://pkp2nx.com/install)下載電腦應用程式：
   `PKP2NX-windows-x86_64.zip`（Windows）、`PKP2NX-x86_64.AppImage`（Linux）
   或 `PKP2NX-macos-arm64.zip`（Apple 晶片的 Mac）。開啟它（各系統的說明見下文）。
2. 在 **Setup** 中選擇你的金鑰檔案。
3. 在 **Console** 中選擇連到 SD 卡的方式（FTP、USB 或 SD 卡資料夾），並測試連線。
4. 在 **Games**（從 PKP1.4-pre2 起為 **Dump**）中開啟你的遊戲並照步驟操作：選擇 dump，建置標題，建置著色器包
   和影片包，把所有檔案複製到主機。影片包需要 ffmpeg：
   **[影片指南](docs/movies.md)** 說明了如何取得（在 Windows 上，PKP1.2.2
   及之後版本內建）。
5. 在 Switch 上用你的 NSP 安裝器安裝 `/switch/pkp2nx/install/<Name>.nsp`
   （PKP1.2 之前的安裝在資料夾改名前是 `/switch/ounce2nx/install/`）。
   然後從主畫面啟動遊戲。

每個遊戲的設定都在 homebrew 選單裡的 **PKP2NX** 應用程式中；從 PKP1.2 起，
同一個應用程式也負責安裝之後的更新（**System → Updates**）。第一次接觸自製
系統？請先閱讀[**新手完整設定指南**](docs/setup-guide.md)（英文）。從模擬器、
電腦版或另一台主機轉移存檔：**[Moving your save](docs/save-transfer.md)**。
自己手動複製檔案：[docs/usage.md](docs/usage.md#copying-by-hand)。
社群語言包（愛好者翻譯，PKP2NX 未測試，不隨附）：
[docs/language-packs.md](docs/language-packs.md)（英文）。

<details>
<summary><strong>Windows 說明</strong></summary>

1. 從 [Releases](../../releases) 下載 `PKP2NX-windows-x86_64.zip`，解壓縮到
   只含 ASCII 字元的簡單路徑（例如 `C:\PKP2NX`，路徑中不要有空格或中文等
   非 ASCII 字元）。
2. 執行 `bin\pkp2nx-gui.exe`。如果 Windows Defender SmartScreen 警告這是
   未簽章的應用程式，按 **其他資訊** -> **仍要執行**。
3. 在 **Console** 中使用 **FTP**、**USB (MTP)** 或 **SD 卡資料夾**。

</details>

<details>
<summary><strong>透過 WSL2 使用 Windows（備用方案）</strong></summary>

如果 Windows 應用程式有問題，可以改在裝有 Ubuntu 的 WSL2 中執行 Linux AppImage。

- 視窗需要 OpenGL 驅動程式：
  `sudo apt install libgl1-mesa-dri`
- 檔案選擇視窗需要 zenity：`sudo apt install zenity`。沒有它就要手動輸入
  路徑。像 `D:\switch\prod.keys` 這樣的 Windows 路徑也可以。
- 重新編碼影片需要 ffmpeg：`sudo apt install ffmpeg`（[影片指南](docs/movies.md)）
- WSL2 只能使用電腦一半的記憶體。如果建置著色器包時記憶體不足，在 WSL 設定中
  給 WSL2 更多記憶體，然後用 `wsl --shutdown` 重新啟動它。
- 把 dump 放在 Linux 檔案系統裡，例如你的家目錄。從 `/mnt/c` 讀取很慢。
- USB 複製在 Linux 上測試過，在 WSL2 中沒有。

</details>

<details>
<summary><strong>Linux 說明</strong></summary>

先讓 AppImage 可執行（只需一次），然後啟動：

```bash
chmod +x PKP2NX-x86_64.AppImage
./PKP2NX-x86_64.AppImage
```

</details>

<details>
<summary><strong>macOS（Apple 晶片）說明</strong></summary>

> 需要 macOS 13 或更新版本的 Apple 晶片 Mac（arm64）。當 GitHub 沒有空閒的
> Mac 建置機時，Mac 版下載可能比 Windows 和 Linux 檔案晚一點出現。目前還沒有
> 人在真正的 Mac 上回報過：歡迎回報。

1. 從 [Releases](../../releases) 下載 `PKP2NX-macos-arm64.zip` 並解壓縮
   （`PKP2NX.app` 會在 `~/Downloads` 或 `/Applications` 中）。
2. 因為應用程式只有臨時（ad-hoc）簽章，第一次開啟前，請在終端機裡清除一次
   macOS 的隔離標記：

   ```bash
   xattr -cr ~/Downloads/PKP2NX.app
   ```

   *（如果你把 `PKP2NX.app` 移到了 `/Applications`，請改為執行
   `xattr -cr /Applications/PKP2NX.app`。）*
3. 開啟 `PKP2NX.app`。在 **Console** 中使用 **FTP** 或 **SD 卡資料夾**
   （macOS 沒有內建用於 USB 複製的 MTP 驅動程式）。

</details>


## 常見問題

**怎麼更新 PKP2NX？**
在 homebrew 選單中開啟 PKP2NX 應用程式，然後進入 **System → Updates**。它不需
電腦就能安裝已簽章的更新。如果你是從 PKP1.1 升級，請先用電腦應用程式安裝一次
PKP1.2。**PKP1.3 是例外**：它需要用電腦應用程式重新建置一次標題
（[更新到 PKP1.3](#updating-to-pkp13)）。

**PKP1.3 需要我做什麼嗎？**
需要，只做一次：用電腦應用程式重新建置標題並再次安裝，這樣存檔就能超過
64 MiB。你的存檔會保留。各種情況的步驟：[更新到 PKP1.3](#updating-to-pkp13)。

**儲存失敗，顯示 "not enough free storage space"。**
這就是 PKP1.3 取消的 64 MiB 限制（[#5](../../issues/5)）。先用 JKSV 備份，
然後照上文更新並重新建置標題。

**更新後情況變糟了，怎麼退回？**
**System → Updates → Undo last update** 會還原之前的檔案，直到你按下
**Keep this update** 為止。如果設定應用程式完全打不開，請在 homebrew 選單中
開啟獨立的 **PKP2NX Rescue** 應用程式。

**遊戲黑畫面後回到 HOME 選單。**
從 PKP1.2.1 起，SD 卡上缺少遊戲檔案時 Switch 會提示你：在電腦應用程式中再執行
一次 **Copy to the console**。如果只是一直黑畫面，代表主機上還沒有著色器包：
建置並複製它。

**遊戲時鐘或活動差了幾個小時。**
把 Mods 選單 Time 分頁中的 **Time zone** 一列設為你主機的時區
（PKP1.2 及之後版本，遊戲版本 3.0.0）。

**能在底座模式下執行嗎？OLED 版呢？**
兩者都未測試。已在 Switch V1 和 Switch Lite 的掌機模式下測試。

**原廠系統能用嗎？**
不能。遊戲以未簽章的 NSP 安裝，需要帶簽章修補的 Atmosphère。

**為什麼需要我主機的金鑰？**
只用於在你的電腦上打包標題（NSP）。永遠不要分享你的金鑰。

**在哪裡能拿到遊戲、金鑰或 dump？**
這裡沒有。只使用你擁有的遊戲的 dump，並在你自己的主機上使用。索取遊戲檔案、
金鑰或 dump 的請求會被關閉。

**PKPal 是什麼？能和 PKP2NX 一起用嗎？**
PKPal 是同一位開發者的另一個獨立專案，適用於 Linux、Android、Windows 和 macOS。
兩者可以搭配使用：PKPal 支援來自 PKP2NX 的標準存檔（請先備份存檔）；從
PKP1.4-pre1 和 PKPal 1.0.0-pre1 起，可以在家用網路中透過 Link Play 互相拜訪。
已用開發版本在 Switch V1 和 Android 手機之間雙向測試。你只需要適合自己遊玩裝置的
那一個。PKPal 以什麼專案為基礎，以及它的網站：
[說明頁面上的 PKPal](https://pkp2nx.com/help#faq-14-pkpal)（英文）。

更多解答：[網站上的說明與常見問題](https://pkp2nx.com/help)和
[docs/faq.md](docs/faq.md)（英文）。


## 法律聲明

只使用你擁有的遊戲的 dump，並在你自己的主機上使用。

PKP2NX 不包含任何遊戲檔案、金鑰、憑證或任天堂的程式碼。你的金鑰留在你的電腦上，
只用於打包標題。你用自己的 dump 建置出來的東西（標題、著色器包、影片包）包含
遊戲資料，所以不要分享。

自行架設的 Cloud Islands 只用於在你控制的硬體上進行私人區域網路遊戲；它不會
連線任天堂官方線上服務，也不會繞過主機封鎖。請在 emuMMC 上保持封鎖任天堂
伺服器（`127.0.0.1 *nintendo*`）。

詢問如何取得遊戲、金鑰或 dump 的問題會被關閉。

PKP2NX 是一個獨立專案，與 Nintendo、Creatures Inc.、GAME FREAK inc. 或
The Pokémon Company 沒有關聯，也未獲得其認可或贊助。Nintendo Switch 是
Nintendo 的商標。Pokémon、Pokopia 以及其他遊戲和公司名稱是其各自所有者的
商標；這裡使用它們只是為了說明 PKP2NX 適用於哪些遊戲。截圖顯示的是 PKP2NX
自己的設定畫面，使用開源字型繪製；其中不含遊戲美術。
