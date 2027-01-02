<!-- i18n source: f6899ace70f65ee94db935d28c67dba46f5e5c7f872a9b0d2dfc8295c9345c7e -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/github/v/release/jerbanpls/pkp2nx-rw?display_name=release&label=release&color=2ea44f)](../../releases/latest)
[![Total downloads](https://img.shields.io/github/downloads/jerbanpls/pkp2nx-rw/total?label=total%20downloads&color=blue)](../../releases)
[![Star this project](https://img.shields.io/github/stars/jerbanpls/pkp2nx-rw?label=%E2%98%86%20stars&color=gold&style=flat)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> 本文是[英文 README](README.md) 中寫給玩家的部分的翻譯。如有出入，以英文為準。技術部分（建置、模組、技術細節、致謝、授權）只在[英文 README](README.md) 中。

**用你自己的遊戲，在 Switch 1 上玩 Pokopia。** PKP2NX 免費、開源，並且只為這一款遊戲製作。你必須擁有這款遊戲並提供自己的 dump。本專案不包含任何遊戲資料。

**下載：[PKP1.5](../../releases/latest)** · **[快速開始](#quick-start)** ·
**[在 Discord 上求助](https://discord.pkp2nx.com)** · **[pkp2nx.com](https://pkp2nx.com/)**

<p align="center">
  <img alt="PKPal2NX 標誌" src="docs/img/logo.png" width="640">
</p>

**本頁內容：** [為什麼選擇 PKP2NX](#why-pkp2nx) · [開始使用](#getting-started) · [應用程式介紹](#the-apps) · [新內容](#whats-new-in-pkp15) · [更新](#updating-to-pkp15) · [效能](#performance) · [說明與指南](#help-and-guides) · [常見問題](#faq)

<a id="why-pkp2nx"></a>
## 為什麼選擇 PKP2NX

PKP2NX 的全部工作都用在 Switch 1 上的 Pokopia。這為你帶來以下內容。

| | 你能得到什麼 |
|---|---|
| **在主機上執行** | 遊戲直接在你的 Switch 1 上執行，從 HOME 選單啟動。沒有任何內容是串流的。 |
| **模組就在遊戲自己的設定裡** | 小地圖、建造鏡頭、以居民身分遊玩，還有 20 多個其他模組。在你開啟之前它們都是關閉的，**Vanilla Mode** 則讓遊戲保持原樣。 |
| **在家一起玩** | 透過家用 Wi-Fi 使用 Link Play，並在你自己的伺服器上使用 Cloud Islands。兩者都在 Switch 上的 PKP2NX 應用程式裡設定。 |
| **愛護你的存檔** | 在主機上備份和還原。存檔編輯器（測試版）會先備份，並且可以復原每一處變更。 |
| **可以撤回的更新** | 直接在主機上安裝經過簽章的更新。**Undo Last Update** 和獨立的 Rescue 應用程式可以恢復舊版本。 |
| **重視隱私的設計** | 沒有帳號，也沒有追蹤。[哪些內容會連上網路，以及何時連線（英文）](PRIVACY.md)。 |
| **公開速度資料** | 我們公布測量結果，並附上所用的主機、時脈和設定，[好的壞的都有（英文）](docs/performance.md)。 |
| **在真實主機上測試** | 一台 Switch V1、一台 Switch V2 和一台 Switch Lite。[我們沒有測試的內容（英文）](docs/known-limits.md)。 |

<a id="getting-started"></a>
## 開始使用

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
   請參閱[適用於你的系統的說明](docs/computer-notes.md)（英文）。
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

<a id="the-apps"></a>
## 應用程式介紹

要玩遊戲，你需要前兩個。手機應用程式是選用的。模組和作弊功能在遊戲自己的 **Settings** 選單裡，不在這些應用程式裡。

| 應用程式 | 在哪裡執行 | 用來做什麼 |
|---|---|---|
| **桌面應用程式** | Windows、Mac 或 Linux | 用你自己的 dump 準備 Pokopia，建立著色器包，並把所有內容複製到你的 Switch。它還可以在電腦上保留存檔備份的副本。**從這裡開始。** |
| **PKP2NX 應用程式** | 你的 Switch | 安裝遊戲標題，變更畫面設定，備份和編輯存檔，設定 Link Play 和 Cloud Islands，並取得更新。 |
| **[手機應用程式（測試版）](docs/phone-app.md)** | Android | 在手機上建立著色器包，這樣電腦就不用做最耗時的一步。製作遊戲標題仍需要用一次電腦。 |

<details>
<summary><strong>查看三個應用程式的圖片</strong></summary>

Switch 應用程式和桌面應用程式的圖片來自在電腦上搭配測試用 SD 卡執行的應用程式，而不是主機。手機應用程式的圖片來自真實的 Android 手機。

| 遊戲的執行方式 | 畫面設定 |
|---|---|
| ![遊戲執行方式的三個選項：Prioritize Performance、Prioritize Graphics 和 Custom](docs/img/switch-run.png) | ![畫面設定：3D 解析度、畫面放大、FPS 上限和動態解析度，每項都有簡短說明](docs/img/switch-picture.png) |

| Switch 上的存檔 | 電腦上的存檔 |
|---|---|
| ![Switch 上的 Saves 頁面：Back up now，以及三個備份的清單](docs/img/switch-saves.png) | ![桌面應用程式的 Saves 頁面：把備份複製到電腦，或複製回 Switch](docs/img/pc-saves.png) |

**手機應用程式逐步示範**（[英文指南](docs/phone-app.md)）：

| 選擇你的 dump | 建立著色器包 | 儲存到 SD 卡 | 之後加入新的著色器 |
|---|---|---|---|
| ![手機應用程式的第一頁：你需要準備什麼，以及選擇 dump 資料夾的按鈕](docs/img/phone-start.png) | ![正在建立著色器包的手機應用程式，顯示進度和 Stop 按鈕](docs/img/phone-build.png) | ![手機應用程式中已完成並儲存到 SD 卡的著色器包](docs/img/phone-save.png) | ![手機應用程式提示可以向已完成的包加入新的著色器](docs/img/phone-add.png) |

| 較輕的著色器與陰影 | 第 4 個 CPU 核心 |
|---|---|
| ![Lighter Shaders、紋理細節和陰影設定](docs/img/switch-more.png) | ![RAM 壓縮和第 4 個 CPU 核心](docs/img/switch-cpu.png) |

| 實驗性功能（預設關閉） | 出了問題？ |
|---|---|
| ![實驗性設定，已選取 Frame generation](docs/img/switch-exp.png) | ![說明頁面：上次執行、目前正在執行的內容和重設](docs/img/switch-wrong.png) |

| 準備遊戲 | 複製到 Switch |
|---|---|
| ![正在建立著色器包的桌面應用程式](docs/img/pc-prepare.png) | ![準備好複製遊戲的桌面應用程式](docs/img/pc-copy.png) |

</details>

<a id="whats-new-in-pkp15"></a>
## PKP1.5 新內容

- **著色器包小得多**：完整的包從 4.15 GB 變成 0.97 GB，所有著色器都還在裡面。[詳細說明（英文）](docs/faq.md#can-the-shader-pack-be-smaller)。
- **Lighter Shaders（較輕的著色器）做得更多**：圖形晶片的工作更少。新玩家預設開啟。如果你已經在玩，則維持你原來的設定。[它的作用（英文）](docs/settings.md#lighter-shaders)。
- **可以試用的新模組**：建造、移動、收納、拍照等，見下方清單。
- **Vanilla Mode（原版模式）**：照原樣遊玩 Pokopia。在 **Extras** 中開啟，或在桌面應用程式的 **Settings → Open Setup** 中開啟。
- **在 Android 手機上建立著色器包（測試版）**：[手機應用程式（英文）](docs/phone-app.md)用你自己的 dump 建立著色器包。
- **活動一直到 2027 年底**：**Time** 分頁中新增了遊戲內建行事曆裡的五個活動。

<details>
<summary><strong>所有新模組，以及如何開啟</strong></summary>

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

</details>

所有變更以及舊版本的全部內容都在[更新日誌](CHANGELOG.md#pkp15)（英文）中。

### PKP1.5 的已知問題

- **在 Windows 上從 PKP1.4.4 更新**：PKP1.4.4 仍然使用舊的更新程式。如果它顯示「the app did not close」，請再次選擇 **Update Now**。如果防毒軟體占用檔案，更新可能中途停止。這時請[下載新應用程式](../../releases/latest)，並解壓縮覆蓋到應用程式的資料夾。
- **較小的著色器包**：你的 Switch 可能會保留大的包，直到你下一次更新。只要 **PKP2NX Rescue** 還能恢復 PKP1.5 之前的版本，那個版本就需要它。
- **新模組**：它們是新的，所以請先備份存檔。如果有什麼不正常，請告訴我們。
- **遊戲版本 3.0.1：** 尚不支援。目前請繼續使用 3.0.0。

**正在進行：** 支援遊戲版本 3.0.1，以及提高熱鬧城鎮中的畫格率。發布前計畫可能會有變動。

<a id="updating-to-pkp15"></a><a id="updating-to-pkp144"></a><a id="updating-to-pkp143"></a><a id="updating-to-pkp142"></a><a id="updating-to-pkp141"></a>
## 更新到 PKP1.5

你的存檔、設定和著色器都會保留。

1. **備份存檔**：在 Switch 上的 PKP2NX 應用程式中，進入 **Saves → Back Up Now**。
2. **更新 Switch**：進入 **App Settings → Updates → Check for Update**。如果更新已關閉，請先選擇 **Turn Updates On / Off**。更新後開啟一次應用程式。
3. **更新電腦**：開啟桌面應用程式並接受它的更新。
4. **取得較小的包**：啟動一次遊戲。然後在桌面應用程式中選擇 **Copy and Install**。

<details>
<summary><strong>從 PKP1.4.3 或更早版本，或從遊戲版本 2.0.1a 更新</strong></summary>

| 你使用的是 | 這樣做 |
|---|---|
| **PKP1.4.1 至 PKP1.4.3** | 步驟相同。**在 Windows 上，請從[發布頁面](../../releases)下載新的桌面應用程式**，並解壓縮到一個新資料夾。**Update Now** 按鈕從 PKP1.4.4 起在 Windows 上可用。 |
| **PKP1.4** | 在 Switch 上開啟 PKP2NX 應用程式，進入 **This App → Updates**。如果更新已關閉，請先選擇 **Turn Updates On / Off**，再選擇 **Check for Update**。在 Mac 和 Linux 上開啟桌面應用程式並接受更新。**在 Windows 上，請從**[發布頁面](../../releases)**下載新的桌面應用程式**，並解壓縮到新的資料夾。從 PKP1.4.4 開始，**Update Now** 按鈕可以在 Windows 上使用。 |
| **PKP1.3 到 PKP1.3.2** | 在 Switch 上開啟 PKP2NX 應用程式，進入 **System → Updates**。如果更新已關閉，請先選擇 **Turn Updates On / Off**，再選擇 **Check for Update**。在 Mac 和 Linux 上開啟桌面應用程式並接受更新。**在 Windows 上，請從**[發布頁面](../../releases)**下載新的桌面應用程式**，並解壓縮到新的資料夾。從 PKP1.4.4 開始，**Update Now** 按鈕可以在 Windows 上使用。 |
| **PKP1.3 到 PKP1.3.2，並且使用 Link Play** | 先完成上一列的步驟。然後在桌面應用程式中選擇 **Prepare Pokopia** 和 **Copy and Install**。在 Switch 上開啟 PKP2NX 應用程式，選擇 **Install**。一起遊玩的每台主機都要這樣做：裝有舊標題的主機看不到裝有新標題的主機。 |
| **PKP1.2.3 或更早版本** | <a id="updating-to-pkp13"></a>請先照 [PKP1.3 的步驟](https://pkp2nx.com/install#update-13)操作一次。這些步驟會重新建置標題，讓你的存檔能超過 64 MiB。 |
| **遊戲版本 2.0.1a** | 更新桌面應用程式，然後把遊戲重新複製到主機。在主機上直接更新需要遊戲版本 3.0.0。 |
| **更新之後，想要完整的 Lighter Shaders** | 在桌面應用程式中選擇 **See Every Step → Shader Pack → Build Again**，然後選擇 **Copy and Install**。使用 PKP1.4 或更新版本的包只需幾分鐘，更舊的包需要更長時間。 |

這個頁面在 PKP1.4.1 及之後的應用程式中叫 **App Settings**，在 PKP1.4 中叫 **This App**，更早的版本中叫 **System**。

</details>

<a id="performance"></a>
## 效能

在我們自己的主機上以手提模式測量，使用 Pokopia 3.0.0。你的結果取決於你的設定、時脈以及在遊戲中的位置。

**PKP1.5 新增**

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-15-pack-dark.svg">
  <img alt="完整著色器包的大小：PKP1.5 之前為 4.15 GB，PKP1.5 中為 0.97 GB" src="docs/img/perf-15-pack-light.svg">
</picture>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-15-lighter-dark.svg">
  <img alt="在 Switch V2 上使用 Lighter Shaders 時每個畫格的圖形處理時間：關閉時 41.8 ms，開啟時 34.5 ms" src="docs/img/perf-15-lighter-light.svg">
</picture>

圖形處理時間減少並不總是代表畫格更多。在處理器是瓶頸的地方，畫格率維持不變。

**3D 解析度（3D Resolution）**（使用 PKP1.4.3 測量）

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-143-upscaling-dark.svg">
  <img alt="Switch V2 上的平均畫格率，分別為 1280x720，以及使用預設畫面放大的 960x540。站立不動：23.5 和 31.0 fps。轉動鏡頭：23.1 和 28.2。第二個地點：21.4 和 28.7" src="docs/img/perf-143-upscaling-light.svg">
</picture>

較小的 3D 畫面執行更快，而 **Upscaling**（畫面放大）會讓它看起來更清晰。

**時脈**（使用 PKP1.4 測量）

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-14-clocks-dark.svg">
  <img alt="不同時脈下的平均畫格率。一般時脈：Switch V1 為 22.2，Switch Lite 為 23.8 fps。僅記憶體 1600 MHz：22.5 和 24.6。僅 CPU 1785 MHz：22.2 和 24.5。建議時脈：29.4 和 28.4" src="docs/img/perf-14-clocks-light.svg">
</picture>

我們建議 CPU 1224 MHz、GPU 768 MHz、記憶體 1600 MHz。PKP2NX 不會超頻。你需要另外的時脈工具，風險自負。

我們的測量方法、啟動時間、畫格生成、每項設定的負擔以及舊資料：**[效能指南（英文）](docs/performance.md)**。

<a id="help-and-guides"></a>
## 說明與指南

遇到困難？請在 **[Discord](https://discord.pkp2nx.com)** 上提問，或[回報問題](../../issues)。歡迎在那裡分享問題回報、測試結果和你的島嶼圖片。不接受索取遊戲檔案或金鑰的請求。

| 指南（英文） | 有什麼幫助 |
|---|---|
| [新手安裝指南](docs/setup-guide.md) | 自製韌體、SD 卡和首次安裝 |
| [桌面應用程式](docs/gui.md) · [電腦說明](docs/computer-notes.md) | 應用程式的每個頁面，以及如何在 Windows、Linux 或 Mac 上啟動 |
| [手機應用程式（測試版）](docs/phone-app.md) | 在 Android 手機上建立著色器包 |
| [設定與模組](docs/settings.md) | 每項設定和模組的作用，以及建議時脈 |
| [Link Play 與 Cloud Islands](docs/cloud-islands.md) | 在家一起玩 |
| [轉移存檔](docs/save-transfer.md) | 從模擬器、PC 版本或另一台主機轉入，以及轉回 |
| [影片指南](docs/movies.md) | 在 Linux 和 Mac 上取得 ffmpeg |
| [語言包](docs/language-packs.md) | 社群玩家製作的翻譯（不包含在內，PKP2NX 未測試） |
| [已知限制](docs/known-limits.md) | 哪些功能還不能用，哪些尚未測試 |
| [常見問題](docs/faq.md) | 常見問題和故障 |

<details>
<summary><strong>寫給模組作者、測試者和開發者</strong></summary>

這部分只在[英文 README](README.md#help-and-guides) 中。

</details>

## 網站

| 頁面 | 內容 |
|---|---|
| [安裝指南](https://pkp2nx.com/install) · [系統需求](https://pkp2nx.com/requirements) | 逐步說明，以及每個版本的下載清單 |
| [功能](https://pkp2nx.com/features) · [效能](https://pkp2nx.com/performance) | PKP2NX 增加了什麼，以及每次測量結果 |
| [Pokopia 遊戲攻略](https://pkp2nx.com/guide) | 免費玩家攻略：技能、棲息地、製作、食物、島嶼和活動 |
| [說明](https://pkp2nx.com/help) · [測試](https://pkp2nx.com/testing) | 問題解答，以及可在你的主機上重複的測試 |

<a id="faq"></a>
## 常見問題

<a id="rebuild-141"></a>**PKP1.5 需要重新建立著色器包嗎？**
不需要。但要獲得完整的 **Lighter Shaders**，請加入一次新的著色器：在桌面應用程式中開啟 **See Every Step → Shader Pack**，選擇 **Build Again**（重新建立），然後回到首頁，選擇 **Copy and Install**。如果你的包來自 PKP1.4 或更新版本，只需幾分鐘。更舊的包需要更長時間。如果你上次建立是在 PKP1.4.1 之前，這還會加入 **SGSR 1** 和 **Catmull-Rom**，並讓預設的 **Bilinear + Sharpening** 在低於 1280x720 時真正銳化畫面。

**更新後情況變糟了，怎麼退回？**
**App Settings → Updates → Undo Last Update** 會還原之前的檔案，直到你選擇
**Keep This Update** 為止。如果應用程式完全打不開，請在 homebrew 選單中開啟獨立的
**PKP2NX Rescue** 應用程式。

**能在底座模式下執行嗎？OLED 版呢？**
底座模式：可以。OLED：晶片和記憶體與 Switch V2 相同，執行情況應該一樣，但我們還沒有試過。我們在 Switch V1、V2 和 Lite 上測試。

**原廠系統能用嗎？**
不能。遊戲以未簽章的 NSP 安裝，需要帶簽章修補的 Atmosphère。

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

更多解答：[常見問題](docs/faq.md)（英文）和[網站上的說明](https://pkp2nx.com/help)。

## 支持本專案

如果 PKP2NX 對你有用，請**幫本專案按個星星**（本頁右上角的 ☆ Star 按鈕），並告訴玩 Pokopia 的朋友。這是免費的，還能幫助其他玩家找到它。

## 法律聲明

PKP2NX 是給擁有這款遊戲的人使用的。你使用的 dump 必須來自你擁有的遊戲，主機也必須是你自己的。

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

## 致謝

PKP2NX 所依託的專案列在[英文 README](README.md#credits) 中。

## 授權

GPL-3.0-or-later，見 [LICENSE](LICENSE)。詳情見[英文 README](README.md#license)。
