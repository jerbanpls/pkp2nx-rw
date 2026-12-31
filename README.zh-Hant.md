<!-- i18n source: 4926f71548599d68cd2e4ced3a2234158ed75f6d11dffab963053f8171b04530 -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/badge/release-latest-2ea44f)](../../releases/latest)
[![Downloads](https://img.shields.io/badge/downloads-all%20releases-blue)](../../releases)
[![Star this project](https://img.shields.io/badge/%E2%98%86-star%20this%20project-gold)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> 本文是[英文 README](README.md) 中寫給玩家的部分的翻譯。如有出入，以英文為準。技術部分（建置、模組、技術細節、致謝、授權）只在[英文 README](README.md) 中。

PKP2NX 使用你自己的遊戲 dump，讓 **Pokopia** 在 Switch 1 上原生執行。它只為 Pokopia
（遊戲版本 3.0.0 和 2.0.1a）製作，並加入了家用 Wi-Fi 上的 Link Play、自行架設的 Cloud Islands、
模組、存檔備份、存檔編輯器，以及在主機上直接更新。你必須擁有這款遊戲並提供自己的 dump。
本專案不包含任何遊戲資料。

PKP2NX 以 traumzip 的 [Ounce2NX](https://github.com/traumzip/Ounce2NX) 為基礎起步，
之後已重寫為自己的程式碼。

<p align="center">
  <img alt="PKPal2NX 標誌" src="docs/img/logo.png" width="640">
</p>

**最新版本：[PKP1.5](../../releases/latest)** ·
**網站：[pkp2nx.com](https://pkp2nx.com/)** ·
**[回報問題](../../issues)**

如果 PKP2NX 對你有用，請**幫本專案按個星星**（本頁右上角的 ☆ Star 按鈕）。
這是免費的，還能幫助其他 Pokopia 玩家找到 PKP2NX。

## 應用程式介紹

PKP2NX 有三個應用程式。要玩遊戲，你需要前兩個。手機應用程式是選用的。

| 應用程式 | 在哪裡執行 | 用來做什麼 |
|---|---|---|
| **桌面應用程式** | Windows、Mac 或 Linux | 用你自己的 dump 準備 Pokopia，建立著色器包，並把所有內容複製到你的 Switch。它還可以在電腦上保留存檔備份的副本。**從這裡開始。** |
| **PKP2NX 應用程式** | 你的 Switch | 安裝遊戲標題，變更畫面設定，備份和編輯存檔，設定 Link Play 和 Cloud Islands，並取得更新。 |
| **[手機應用程式（測試版）](docs/phone-app.md)** | Android | 在手機上建立著色器包，這樣電腦就不用做最耗時的一步。製作遊戲標題仍需要用一次電腦。 |

模組和作弊功能在遊戲自己的 **Settings** 選單裡，不在這些應用程式裡。

更多（英文）：[桌面應用程式](docs/gui.md) · [Switch 設定](docs/settings.md) · [手機應用程式](docs/phone-app.md)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/switch-home-dark.png">
  <img alt="Switch 上的 PKP2NX 應用程式，有 Graphics Settings、Saves、Extras、Something Wrong 和 App Settings 幾個方塊" src="docs/img/switch-home.png">
</picture>

## 網站

| 頁面 | 內容 |
|---|---|
| [安裝指南](https://pkp2nx.com/install) | 逐步說明，以及每個版本的下載清單 |
| [系統需求](https://pkp2nx.com/requirements) | 主機和電腦需要什麼 |
| [功能](https://pkp2nx.com/features) | PKP2NX 增加了什麼，附兩個應用程式的截圖 |
| [Pokopia 遊戲攻略](https://pkp2nx.com/guide) | 免費玩家攻略：技能、棲息地、製作、食物、活動 |
| [說明與常見問題](https://pkp2nx.com/help) | 常見問題和故障的解答 |
| [效能](https://pkp2nx.com/performance) | 每次測量結果，附圖表和所用設定 |
| [測試](https://pkp2nx.com/testing) | 可在你的主機上重複的測試，以及如何回報 |

## 社群

歡迎加入 NX2NX1 Discord：[discord.pkp2nx.com](https://discord.pkp2nx.com)。這是一個關於將 NX2（Switch 2）遊戲移植到 NX1（Switch 1）的學習與研究伺服器，主要面向像本專案這樣的 Ounce2NX 分支（fork）。歡迎提交錯誤回報、測試結果和分支展示。你需要自己合法取得的遊戲副本。伺服器內禁止發布遊戲檔案、金鑰、dump 以及盜版請求。

### 幫助 PKP2NX 成長

- **加入 Discord**:取得安裝協助、新版本公告,還能和其他玩家交流。
- **給專案加星**:在 GitHub 上點擊本頁右上角的 ☆ Star 按鈕。
- **告訴朋友**:如果朋友在 Switch 1 上玩 Pokopia,把 [pkp2nx.com](https://pkp2nx.com/) 傳給他們。
- **分享你的成果**:在 Discord 發一張你在 PKP2NX 上執行的島嶼截圖或影片。
- **提交測試結果或錯誤回報**([方法](https://pkp2nx.com/testing))。每份回報都會讓下一個版本更好。

## PKP1.5 新內容

- **著色器包小得多**：大小約為原來的四分之一，所有著色器都還在裡面。完整的包從 4.15 GB 變成 0.97 GB。新的包一開始就是小的。如果你有舊的包，桌面應用程式會在你下次複製到 Switch 時把它變小。[詳細說明（英文）](docs/faq.md#can-the-shader-pack-be-smaller)。
- **Lighter Shaders（較輕的著色器）做得更多**：光照和最終畫面現在讓圖形晶片的工作更少。新玩家預設開啟。如果你已經在玩，則維持你原來的設定。[它的作用和原因（英文）](docs/settings.md#lighter-shaders)。
- **Vanilla Mode（原版模式）**：照原樣遊玩 Pokopia，沒有模組、作弊功能或額外的分頁。在 **Extras** 中開啟，或在桌面應用程式的 **Settings → Open Setup** 中開啟。
- **在 Android 手機上建立著色器包（測試版）**：沒有電腦來完成最耗時的一步？新的 PKP2NX 手機應用程式用你自己的轉儲建立著色器包。它沒有網路權限，也從不要求主機金鑰。但打包遊戲的安裝檔（NSP）仍需要用一次電腦。[使用方法（英文）](docs/phone-app.md)。
- **活動一直到 2027 年底**：**Time** 分頁中新增了遊戲內建行事曆裡的五個活動。最先到來的是一月的 Hide-and-Sneak Contest。
- **Windows 上的更新更安全**：當防毒軟體占用檔案時，應用程式不再中途停止。
- **較小的修正**：當 Switch 沒有接收資料時，USB 複製會更早提醒你；使用遊戲版本 2.0.1a 複製時不再中斷；Extra Memory 在 8 GB 主機上更安全。

### 可以試用的新模組

它們預設全部關閉。在遊戲中開啟 **Settings → Testing**，先開啟 **Testing Features**，再開啟你想要的模組。它們需要遊戲版本 3.0.0。[每個模組的作用（英文）](docs/settings.md)。

| 用途 | 模組 |
|---|---|
| **建造** | Building Camera, Free Building, Undo Last Block, Look-At Info |
| **移動** | Auto-Run, Minimap, Resident Finder, Pokedex Teleport, Go Home When Stuck |
| **記錄** | Daily Checklist, Achievements, What's Missing, Item Finder, Legendary Tracker |
| **收納** | Cheaters Chest, Bigger Portal Pod, Bigger Stacks |
| **畫面與顏色** | Free Photo Camera, Hide Screen Info, Camera Distance, Color Presets, Colorblind Assist |
| **趣味** | Play as a Resident, Resident Battle, Your Own Music |
| **作弊** | Free Crafting, Gathering Boost, Longer Food Power-Ups |

**Bigger Stacks**：在使用 Link Play 之前，或在沒有 PKP2NX 的情況下使用該存檔之前，請先關閉它，並確認沒有超過 99 的堆疊。遊戲本身會把更大的堆疊減到 99。

<details>
<summary><b>PKP1.4.1 至 PKP1.4.4 新內容</b></summary>

#### PKP1.4.4

- **Windows 桌面應用程式更新**：**Update Now** 按鈕從此版本開始可以使用。你現在的應用程式還不能用它，所以請再[手動下載一次新的應用程式](#updating-to-pkp144)。
- **在 Switch 上製作 Frame Generation 檔案**：現在 PKP2NX 應用程式也能製作這些檔案，不需要電腦應用程式。你仍然需要自己的 Lossless Scaling 中的 Lossless.dll。[步驟（英文）](docs/settings.md#experimental-frame-generation-lsfg)。
- **關閉應用程式時的錯誤**：如果從 HOME 選單上的專用圖示開啟 PKP2NX 應用程式，關閉時有時會出現錯誤。此問題已修正。
- **USB 滑鼠瞄準**：以前標記的方塊不在游標處。現在應該就在游標下方。

#### PKP1.4.3

- **一鍵支援 Link Play**：在 Switch 上開啟 PKP2NX 應用程式，進入 **Extras → Link Play Support**，選擇 **Install**（安裝），然後重新啟動主機。Link Play 所需的程式，也就是 spacemeowx2 的 **ldn_mitm**，現在已隨 PKP2NX 提供。
- **輕鬆設定 Cloud Islands**：如果你有自己的島嶼伺服器，進入 **Extras → Cloud Islands → Your Island Server**，選擇 **Find It for Me**（幫我尋找）。不需要複製檔案，也不需要重新啟動。
- **較低 3D Resolution（3D 解析度）下畫面更清晰**：遊戲以低於 1280x720 的尺寸繪製時，地面和牆壁能保留更多細節。
- **新玩家的所有模組預設關閉**：在遊戲的 **Settings → Mods** 中選擇你想要的模組。如果你已經在玩，你的模組設定維持不變。
- **Box Tabs 現在可以使用了**：這個模組為收納箱增加額外的頁面。以前它從未真正開啟過。

#### PKP1.4.1

- **更流暢的 Frame Generation（畫格生成）**：現在幾乎每個額外的畫格都能顯示到螢幕上。在我們的 Switch V1
  測試中，以前有一半會遺失。此功能仍在實驗階段，預設為關閉。
- **更好的畫面放大（Upscaling）**：兩個新選項讓較低的 **3D Resolution**（3D 解析度）看起來更清晰：
  邊緣最銳利的 **SGSR 1**，以及 **Catmull-Rom**。**Bilinear + Sharpening** 現在真的會銳化畫面。
  [速度和取得方法](docs/settings.md#upscaling)（英文）。
- **完整的存檔編輯器**：**PokoHexNX (Beta)** 現在位於 **Extras** 和 **Saves** 中。你可以修改包包、居民、
  招式、升級和收藏，每項變更都能復原。它會先備份你的存檔，還可以替你把變更放進遊戲。
- **更清楚的名稱**：**Picture** 現在叫 **Graphics Settings**，**This App** 叫 **App Settings**，
  **Steady Speed** 叫 **Prioritize Performance**，**Always Sharp** 叫 **Prioritize Graphics**。
- **USB 滑鼠（實驗性）**：主機插入底座時，可以用 USB 滑鼠作為遊戲中的指標。請先把兩個 Joy-Con 從主機上取下。
- **Custom 保持選取**：選擇 **Custom** 後，應用程式不再顯示成其他選項。
- **修正三個遊戲錯誤**：雪花派對的烹飪鍋現在可以馬上使用，巨蔓藤博士的飾品可以再次取下，100,000 分的拍照挑戰在英文版中會顯示正確的數字。

</details>

<details>
<summary><b>PKP1.4 新內容</b></summary>

- **為 Pokopia 重寫**：最初來自 Ounce2NX 的程式碼，現在已經是我們自己的程式碼，專為這一款遊戲編寫。
  過程中也修正了許多隱藏的錯誤。
- **全新外觀**：兩個應用程式都有了新設計，支援淺色和深色模式。桌面應用程式的首頁一律顯示你的下一步。
- **存檔頁面**：在 Switch 上就能備份、還原和刪除存檔，不需要其他應用程式。
- **內建安裝器**：PKP2NX 應用程式可以安裝桌面應用程式製作的標題，不再需要另外的安裝器。
- **第 4 個 CPU 核心共享（選用）**：在我們的 Switch Lite 和 Switch V1 上，每秒影格數提高約 5%，
  兩台都超頻到 CPU 1224 MHz、GPU 845 MHz。預設關閉。
- **Lighter Shaders（較輕的著色器，選用）**：關閉陰影時，圖形晶片的工作量更少。預設關閉。
  [它的作用和原因](docs/settings.md#lighter-shaders)（英文）。
- **啟動更快，著色器建置更快**：一台 Switch Lite 進入標題畫面約需 74 秒，以前是 112 秒。
  在一台小型 Windows 筆記型電腦上，建置著色器的時間減少了約 40%。
- **載入畫面與略過標題畫面**：為啟動過程選一張圖片，或直接進入你的存檔。

</details>

所有變更、修正和已知問題都在[更新日誌](CHANGELOG.md#pkp15)（英文）中。

### PKP1.5 的已知問題

- **在 Windows 上從 PKP1.4.4 更新**：PKP1.4.4 仍然使用舊的更新程式。如果它顯示「the app did not close」，請再次選擇 **Update Now**。如果防毒軟體占用檔案，更新可能中途停止。這時請[下載新應用程式](../../releases/latest)，並解壓縮覆蓋到應用程式的資料夾。
- **較小的著色器包**：你的 Switch 可能會保留大的包，直到你下一次更新。只要 **PKP2NX Rescue** 還能恢復 PKP1.5 之前的版本，那個版本就需要它。
- **新模組**：它們是新的，所以請先備份存檔。如果有什麼不正常，請告訴我們。
- **遊戲版本 3.0.1：** 尚不支援。目前請繼續使用 3.0.0。

### 正在進行的工作

- **遊戲版本 3.0.1：** 我們正在為它準備 PKP2NX。
- **效能：** 我們正在努力提高熱鬧城鎮中的畫格率。

發布前計畫可能會有變動。

<a id="updating-to-pkp15"></a><a id="updating-to-pkp144"></a><a id="updating-to-pkp143"></a><a id="updating-to-pkp142"></a><a id="updating-to-pkp141"></a>
## 更新到 PKP1.5

你的存檔、設定和著色器都會保留。請先備份存檔：在 PKP2NX 應用程式中，進入 **Saves → Back Up Now**。

| 你使用的是 | 這樣做 |
|---|---|
| **PKP1.4.4** | 在 Switch 上開啟 PKP2NX 應用程式，進入 **App Settings → Updates → Check for Update**。如果更新已關閉，請先選擇 **Turn Updates On / Off**。更新後開啟一次應用程式。在電腦上開啟桌面應用程式並接受它的更新。 |
| **PKP1.4.1 至 PKP1.4.3** | 步驟相同。**在 Windows 上，請從[發布頁面](../../releases)下載新的桌面應用程式**，並解壓縮到一個新資料夾。**Update Now** 按鈕從 PKP1.4.4 起在 Windows 上可用。 |
| **PKP1.4** | 在 Switch 上開啟 PKP2NX 應用程式，進入 **This App → Updates**。如果更新已關閉，請先選擇 **Turn Updates On / Off**，再選擇 **Check for Update**。在 Mac 和 Linux 上開啟桌面應用程式並接受更新。**在 Windows 上，請從**[發布頁面](../../releases)**下載新的桌面應用程式**，並解壓縮到新的資料夾。從 PKP1.4.4 開始，**Update Now** 按鈕可以在 Windows 上使用。 |
| **PKP1.3 到 PKP1.3.2** | 在 Switch 上開啟 PKP2NX 應用程式，進入 **System → Updates**。如果更新已關閉，請先選擇 **Turn Updates On / Off**，再選擇 **Check for Update**。在 Mac 和 Linux 上開啟桌面應用程式並接受更新。**在 Windows 上，請從**[發布頁面](../../releases)**下載新的桌面應用程式**，並解壓縮到新的資料夾。從 PKP1.4.4 開始，**Update Now** 按鈕可以在 Windows 上使用。 |
| **PKP1.3 到 PKP1.3.2，並且使用 Link Play** | 先完成上一列的步驟。然後在桌面應用程式中選擇 **Prepare Pokopia** 和 **Copy and Install**。在 Switch 上開啟 PKP2NX 應用程式，選擇 **Install**。一起遊玩的每台主機都要這樣做：裝有舊標題的主機看不到裝有新標題的主機。 |
| **PKP1.2.3 或更早版本** | <a id="updating-to-pkp13"></a>請先照 [PKP1.3 的步驟](https://pkp2nx.com/install#update-13)操作一次。這些步驟會重新建置標題，讓你的存檔能超過 64 MiB。 |
| **遊戲版本 2.0.1a** | 更新桌面應用程式，然後把遊戲重新複製到主機。在主機上直接更新需要遊戲版本 3.0.0。 |
| **更新之後，想要較小的包** | 在 Switch 上啟動一次遊戲。然後在桌面應用程式中選擇 **Copy and Install**。 |
| **更新之後，想要完整的 Lighter Shaders** | 在桌面應用程式中選擇 **See Every Step → Shader Pack → Build Again**，然後選擇 **Copy and Install**。使用 PKP1.4 或更新版本的包只需幾分鐘，更舊的包需要更長時間。 |
| **第一次使用 PKP2NX** | 從[快速開始](#quick-start)開始。 |

這個頁面在 PKP1.4.1 及之後的應用程式中叫 **App Settings**，在 PKP1.4 中叫 **This App**，更早的版本中叫 **System**。

### 你需要準備

- 一台裝有 Atmosphère 和簽章修補的 Switch 1
- 韌體 22.5.0，這是 PKP2NX 測試所用的版本。我們用 19.0.1 試過的那一台主機上，遊戲無法啟動
- 你自己的遊戲 dump：`exefs` 和 `romfs` 資料夾，或一個 `.nup` 檔案。盡量使用 3.0.0 版本。
  模組、額外的設定分頁和在主機上直接更新都不能用於 2.0.1a
- 你主機的金鑰（`prod.keys`）。金鑰只留在你的電腦上
- 一台 Windows（64 位元）或 Linux 電腦，或 Apple 晶片的 Mac
- 把檔案複製到 SD 卡的方法：Switch 上的 FTP 應用程式、USB 傳輸線或讀卡機
- 在 Linux 和 Mac 上：ffmpeg，一個用來壓縮遊戲影片的免費程式
  （[影片指南](docs/movies.md)）。Windows 應用程式內建 ffmpeg

你不需要另外的 NSP 安裝器。

<a id="quick-start"></a>
### 快速開始

1. **取得桌面應用程式**：從 [Releases](../../releases/latest) 或
   [安裝指南](https://pkp2nx.com/install)下載：`PKP2NX-windows-x86_64.zip`（Windows）、
   `PKP2NX-x86_64.AppImage`（Linux）或 `PKP2NX-macos-arm64.zip`（Apple 晶片的 Mac）。
   各系統的說明見下文。
2. **選擇金鑰檔案**：進入 **Settings → Open Setup**。
3. **連接 Switch**：開啟 **Connection**，選擇 Wi-Fi（FTP）、USB 傳輸線或 SD 卡資料夾，
   然後選擇 **Test the Connection**。
4. **加入 dump**：在首頁選擇 **Choose the Folder**。

   **想在 Android 手機上建立著色器包？** 不要選擇 **Prepare Pokopia**，請改為依照
   [手機應用程式指南（英文）](docs/phone-app.md)操作。

5. **準備遊戲**：選擇 **Prepare Pokopia**。這會製作標題、著色器包和影片包。第一次可能需要幾個小時。
   你可以中途停止，之後再繼續。
6. **複製**：選擇 **Copy and Install**。
7. **安裝**：在 Switch 上，從 homebrew 選單開啟 PKP2NX 應用程式，選擇 **Install**。
   然後從 HOME 選單啟動 Pokopia。

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/pc-home-dark.png">
  <img alt="桌面應用程式的首頁。大方塊顯示下一步，下方列出四個步驟" src="docs/img/pc-home.png">
</picture>

第一次接觸自製系統？請先閱讀[**新手設定指南**](docs/setup-guide.md)（英文）。要從模擬器、電腦版
或另一台主機轉移存檔？請看[**轉移存檔**](docs/save-transfer.md)（英文）。想自己手動複製檔案，請看
[docs/usage.md](docs/usage.md#copying-by-hand)（英文）。

<details>
<summary><strong>Windows 說明</strong></summary>

1. 從 [Releases](../../releases) 下載 `PKP2NX-windows-x86_64.zip`，解壓縮到
   只含 ASCII 字元的簡單路徑（例如 `C:\PKP2NX`，路徑中不要有空格或中文等
   非 ASCII 字元）。
2. 執行 `bin\pkp2nx-gui.exe`。如果 Windows Defender SmartScreen 警告這是
   未簽章的應用程式，按 **其他資訊** -> **仍要執行**。
3. 在 **Connection** 中使用 **Wi-Fi (FTP)**、**USB Cable**（USB 傳輸線）或
   **SD Card Folder**（SD 卡資料夾）。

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
   （把 `PKP2NX.app` 放到 `~/Downloads` 或 `/Applications` 中）。
2. 因為應用程式只有臨時（ad-hoc）簽章，第一次開啟前，請在終端機裡清除一次
   macOS 的隔離標記：

   ```bash
   xattr -cr ~/Downloads/PKP2NX.app
   ```

   *（如果你把 `PKP2NX.app` 移到了 `/Applications`，請改為執行
   `xattr -cr /Applications/PKP2NX.app`。）*
3. 開啟 `PKP2NX.app`。在 **Connection** 中使用 **Wi-Fi (FTP)** 或
   **SD Card Folder**（SD 卡資料夾）
   （macOS 沒有內建用於 USB 複製的 MTP 驅動程式）。

</details>

## 常見問題

**怎麼更新 PKP2NX？**
在 homebrew 選單中開啟 PKP2NX 應用程式，然後進入 **App Settings → Updates**（PKP1.4 中是
**This App**，更早的版本中是 **System**）。它不需電腦就能安裝已簽章的更新。如果你是從 PKP1.2.3
或更早版本升級，需要用一次桌面應用程式：見[更新到 PKP1.5](#updating-to-pkp15)。

<a id="rebuild-141"></a>**PKP1.5 需要重新建立著色器包嗎？**
不需要。但要獲得完整的 **Lighter Shaders**，請加入一次新的著色器：在桌面應用程式中開啟 **See Every Step → Shader Pack**，選擇 **Build Again**（重新建立），然後回到首頁，選擇 **Copy and Install**。如果你的包來自 PKP1.4 或更新版本，只需幾分鐘。更舊的包需要更長時間。如果你上次建立是在 PKP1.4.1 之前，這還會加入 **SGSR 1** 和 **Catmull-Rom**，並讓預設的 **Bilinear + Sharpening** 在低於 1280x720 時真正銳化畫面。

**儲存失敗，顯示 "not enough free storage space"。**
這是 PKP1.3 之前的 64 MiB 限制（[#5](../../issues/5)）。先用 JKSV 備份，然後照
[PKP1.3 的步驟](https://pkp2nx.com/install#update-13)操作。

**更新後情況變糟了，怎麼退回？**
**App Settings → Updates → Undo Last Update** 會還原之前的檔案，直到你選擇
**Keep This Update** 為止。如果應用程式完全打不開，請在 homebrew 選單中開啟獨立的
**PKP2NX Rescue** 應用程式。

**遊戲黑畫面後回到 HOME 選單。**
SD 卡上缺少遊戲檔案時，Switch 會提示你：在桌面應用程式中再次選擇 **Copy and Install**。
如果只是一直黑畫面，代表主機上還沒有著色器包：選擇 **Prepare Pokopia**，然後再複製一次。

**遊戲時鐘或活動差了幾個小時。**
把 Mods 選單 Time 分頁中的 **Time zone** 一列設為你主機的時區（遊戲版本 3.0.0）。

**能在底座模式下執行嗎？OLED 版呢？**
底座模式：可以。OLED：晶片和記憶體與 Switch V2 相同，執行情況應該一樣，但我們還沒有試過。我們在 Switch V1、V2 和 Lite 上測試。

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
