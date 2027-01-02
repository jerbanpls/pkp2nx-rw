<!-- i18n source: f6899ace70f65ee94db935d28c67dba46f5e5c7f872a9b0d2dfc8295c9345c7e -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/github/v/release/jerbanpls/pkp2nx-rw?display_name=release&label=release&color=2ea44f)](../../releases/latest)
[![Total downloads](https://img.shields.io/github/downloads/jerbanpls/pkp2nx-rw/total?label=total%20downloads&color=blue)](../../releases)
[![Star this project](https://img.shields.io/github/stars/jerbanpls/pkp2nx-rw?label=%E2%98%86%20stars&color=gold&style=flat)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> 本文是[英文 README](README.md) 中面向玩家部分的翻译。如有出入，以英文为准。技术部分（构建、模组、技术细节、致谢、许可证）只在[英文 README](README.md) 中。

**用你自己的游戏，在 Switch 1 上玩 Pokopia。** PKP2NX 免费、开源，并且只为这一款游戏制作。你必须拥有这款游戏并提供自己的 dump。本项目不包含任何游戏数据。

**下载：[PKP1.5](../../releases/latest)** · **[快速开始](#quick-start)** ·
**[在 Discord 上求助](https://discord.pkp2nx.com)** · **[pkp2nx.com](https://pkp2nx.com/)**

<p align="center">
  <img alt="PKPal2NX 标志" src="docs/img/logo.png" width="640">
</p>

**本页内容：** [为什么选择 PKP2NX](#why-pkp2nx) · [开始使用](#getting-started) · [应用介绍](#the-apps) · [新内容](#whats-new-in-pkp15) · [更新](#updating-to-pkp15) · [性能](#performance) · [帮助与指南](#help-and-guides) · [常见问题](#faq)

<a id="why-pkp2nx"></a>
## 为什么选择 PKP2NX

PKP2NX 的全部工作都用在 Switch 1 上的 Pokopia。这为你带来以下内容。

| | 你能得到什么 |
|---|---|
| **在主机上运行** | 游戏直接在你的 Switch 1 上运行，从 HOME 菜单启动。没有任何内容是串流的。 |
| **模组就在游戏自己的设置里** | 小地图、建造镜头、以居民身份游玩，还有 20 多个其他模组。在你开启之前它们都是关闭的，**Vanilla Mode** 则让游戏保持原样。 |
| **在家一起玩** | 通过家庭 Wi-Fi 使用 Link Play，并在你自己的服务器上使用 Cloud Islands。两者都在 Switch 上的 PKP2NX 应用里设置。 |
| **爱护你的存档** | 在主机上备份和恢复。存档编辑器（测试版）会先备份，并且可以撤销每一处更改。 |
| **可以撤回的更新** | 直接在主机上安装经过签名的更新。**Undo Last Update** 和单独的 Rescue 应用可以恢复旧版本。 |
| **注重隐私的设计** | 没有账号，也没有跟踪。[哪些内容会联网，以及何时联网（英文）](PRIVACY.md)。 |
| **公开速度数据** | 我们公布测量结果，并附上所用的主机、频率和设置，[好的坏的都有（英文）](docs/performance.md)。 |
| **在真实主机上测试** | 一台 Switch V1、一台 Switch V2 和一台 Switch Lite。[我们没有测试的内容（英文）](docs/known-limits.md)。 |

<a id="getting-started"></a>
## 开始使用

### 你需要准备

- 一台装有 Atmosphère 和签名补丁的 Switch 1
- 固件 22.5.0，这是 PKP2NX 测试所用的版本。我们用 19.0.1 试过的那一台主机上，游戏无法启动
- 你自己的游戏 dump：`exefs` 和 `romfs` 文件夹，或一个 `.nup` 文件。尽量使用 3.0.0 版本。
  模组、额外的设置标签页和在主机上直接更新都不能用于 2.0.1a
- 你主机的密钥（`prod.keys`）。密钥只留在你的电脑上
- 一台 Windows（64 位）或 Linux 电脑，或 Apple 芯片的 Mac
- 把文件复制到 SD 卡的方法：Switch 上的 FTP 应用、USB 数据线或读卡器
- 在 Linux 和 Mac 上：ffmpeg，一个用来压缩游戏影片的免费程序
  （[影片指南](docs/movies.md)）。Windows 应用自带 ffmpeg

你不需要单独的 NSP 安装器。

<a id="quick-start"></a>
### 快速开始

1. **获取桌面应用**：从 [Releases](../../releases/latest) 或
   [安装指南](https://pkp2nx.com/install)下载：`PKP2NX-windows-x86_64.zip`（Windows）、
   `PKP2NX-x86_64.AppImage`（Linux）或 `PKP2NX-macos-arm64.zip`（Apple 芯片的 Mac）。
   请参阅[适用于你的系统的说明](docs/computer-notes.md)（英文）。
2. **选择密钥文件**：进入 **Settings → Open Setup**。
3. **连接 Switch**：打开 **Connection**，选择 Wi-Fi（FTP）、USB 数据线或 SD 卡文件夹，
   然后选择 **Test the Connection**。
4. **添加 dump**：在首页选择 **Choose the Folder**。

   **想在 Android 手机上构建着色器包？** 不要选择 **Prepare Pokopia**，请改为按照
   [手机应用指南（英文）](docs/phone-app.md)操作。

5. **准备游戏**：选择 **Prepare Pokopia**。这会制作标题、着色器包和影片包。第一次可能需要几个小时。
   你可以中途停止，之后再继续。
6. **复制**：选择 **Copy and Install**。
7. **安装**：在 Switch 上，从 homebrew 菜单打开 PKP2NX 应用，选择 **Install**。
   然后从 HOME 菜单启动 Pokopia。

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/pc-home-dark.png">
  <img alt="桌面应用的首页。大方块显示下一步，下方列出四个步骤" src="docs/img/pc-home.png">
</picture>

第一次接触自制系统？请先阅读[**新手设置指南**](docs/setup-guide.md)（英文）。要从模拟器、电脑版
或另一台主机迁移存档？请看[**迁移存档**](docs/save-transfer.md)（英文）。想自己手动复制文件，请看
[docs/usage.md](docs/usage.md#copying-by-hand)（英文）。

<a id="the-apps"></a>
## 应用介绍

要玩游戏，你需要前两个。手机应用是可选的。模组和作弊功能在游戏自己的 **Settings** 菜单里，不在这些应用里。

| 应用 | 运行在哪里 | 用来做什么 |
|---|---|---|
| **桌面应用** | Windows、Mac 或 Linux | 用你自己的 dump 准备 Pokopia，构建着色器包，并把所有内容复制到你的 Switch。它还可以在电脑上保留存档备份的副本。**从这里开始。** |
| **PKP2NX 应用** | 你的 Switch | 安装游戏标题，更改画面设置，备份和编辑存档，设置 Link Play 和 Cloud Islands，并获取更新。 |
| **[手机应用（测试版）](docs/phone-app.md)** | Android | 在手机上构建着色器包，这样电脑就不用做最耗时的一步。制作游戏标题仍需要用一次电脑。 |

<details>
<summary><strong>查看三个应用的图片</strong></summary>

Switch 应用和桌面应用的图片来自在电脑上配合测试用 SD 卡运行的应用，而不是主机。手机应用的图片来自真实的 Android 手机。

| 游戏的运行方式 | 画面设置 |
|---|---|
| ![游戏运行方式的三个选项：Prioritize Performance、Prioritize Graphics 和 Custom](docs/img/switch-run.png) | ![画面设置：3D 分辨率、画面放大、FPS 上限和动态分辨率，每项都有简短说明](docs/img/switch-picture.png) |

| Switch 上的存档 | 电脑上的存档 |
|---|---|
| ![Switch 上的 Saves 页面：Back up now，以及三个备份的列表](docs/img/switch-saves.png) | ![桌面应用的 Saves 页面：把备份复制到电脑，或复制回 Switch](docs/img/pc-saves.png) |

**手机应用分步演示**（[英文指南](docs/phone-app.md)）：

| 选择你的 dump | 构建着色器包 | 保存到 SD 卡 | 以后添加新的着色器 |
|---|---|---|---|
| ![手机应用的第一页：你需要准备什么，以及选择 dump 文件夹的按钮](docs/img/phone-start.png) | ![正在构建着色器包的手机应用，显示进度和 Stop 按钮](docs/img/phone-build.png) | ![手机应用中已完成并保存到 SD 卡的着色器包](docs/img/phone-save.png) | ![手机应用提示可以向已完成的包添加新的着色器](docs/img/phone-add.png) |

| 更轻的着色器与阴影 | 第 4 个 CPU 核心 |
|---|---|
| ![Lighter Shaders、纹理细节和阴影设置](docs/img/switch-more.png) | ![RAM 压缩和第 4 个 CPU 核心](docs/img/switch-cpu.png) |

| 实验性功能（默认关闭） | 出了问题？ |
|---|---|
| ![实验性设置，已选中 Frame generation](docs/img/switch-exp.png) | ![帮助页面：上次运行、当前正在运行的内容和重置](docs/img/switch-wrong.png) |

| 准备游戏 | 复制到 Switch |
|---|---|
| ![正在构建着色器包的桌面应用](docs/img/pc-prepare.png) | ![准备好复制游戏的桌面应用](docs/img/pc-copy.png) |

</details>

<a id="whats-new-in-pkp15"></a>
## PKP1.5 新内容

- **着色器包小得多**：完整的包从 4.15 GB 变成 0.97 GB，所有着色器都还在里面。[详情（英文）](docs/faq.md#can-the-shader-pack-be-smaller)。
- **Lighter Shaders（更轻的着色器）做得更多**：图形芯片的工作更少。新玩家默认开启。如果你已经在玩，则保持你原来的设置。[它的作用（英文）](docs/settings.md#lighter-shaders)。
- **可以试用的新模组**：建造、移动、收纳、拍照等，见下方列表。
- **Vanilla Mode（原版模式）**：按原样游玩 Pokopia。在 **Extras** 中开启，或在桌面应用的 **Settings → Open Setup** 中开启。
- **在 Android 手机上构建着色器包（测试版）**：[手机应用（英文）](docs/phone-app.md)用你自己的 dump 构建着色器包。
- **活动一直到 2027 年底**：**Time** 标签页中新增了游戏自带日历里的五个活动。

<details>
<summary><strong>所有新模组，以及如何开启</strong></summary>

它们默认全部关闭。在游戏中打开 **Settings → Testing**，先开启 **Testing Features**，再开启你想要的模组。它们需要游戏版本 3.0.0。[每个模组的作用（英文）](docs/settings.md)。

| 用途 | 模组 |
|---|---|
| **建造** | Building Camera, Free Building, Undo Last Block, Look-At Info |
| **移动** | Auto-Run, Minimap, Resident Finder, Pokedex Teleport, Go Home When Stuck |
| **记录** | Daily Checklist, Achievements, What's Missing, Item Finder, Legendary Tracker |
| **收纳** | Cheaters Chest, Bigger Portal Pod, Bigger Stacks |
| **画面与颜色** | Free Photo Camera, Hide Screen Info, Camera Distance, Color Presets, Colorblind Assist |
| **趣味** | Play as a Resident, Resident Battle, Your Own Music |
| **作弊** | Free Crafting, Gathering Boost, Longer Food Power-Ups |

**Bigger Stacks**：在使用 Link Play 之前，或在没有 PKP2NX 的情况下使用该存档之前，请先关闭它，并确认没有超过 99 的堆叠。游戏本身会把更大的堆叠减到 99。

</details>

所有更改以及旧版本的全部内容都在[更新日志](CHANGELOG.md#pkp15)（英文）中。

### PKP1.5 的已知问题

- **在 Windows 上从 PKP1.4.4 更新**：PKP1.4.4 仍然使用旧的更新程序。如果它提示“the app did not close”，请再次选择 **Update Now**。如果杀毒软件占用文件，更新可能中途停止。这时请[下载新应用](../../releases/latest)，并解压覆盖到应用的文件夹。
- **更小的着色器包**：你的 Switch 可能会保留大的包，直到你下一次更新。只要 **PKP2NX Rescue** 还能恢复 PKP1.5 之前的版本，那个版本就需要它。
- **新模组**：它们是新的，所以请先备份存档。如果有什么不正常，请告诉我们。
- **游戏版本 3.0.1：** 尚不支持。目前请继续使用 3.0.0。

**正在进行：** 支持游戏版本 3.0.1，以及提高热闹城镇中的帧率。发布前计划可能会有变化。

<a id="updating-to-pkp15"></a><a id="updating-to-pkp144"></a><a id="updating-to-pkp143"></a><a id="updating-to-pkp142"></a><a id="updating-to-pkp141"></a>
## 更新到 PKP1.5

你的存档、设置和着色器都会保留。

1. **备份存档**：在 Switch 上的 PKP2NX 应用中，进入 **Saves → Back Up Now**。
2. **更新 Switch**：进入 **App Settings → Updates → Check for Update**。如果更新已关闭，请先选择 **Turn Updates On / Off**。更新后打开一次应用。
3. **更新电脑**：打开桌面应用并接受它的更新。
4. **获取更小的包**：启动一次游戏。然后在桌面应用中选择 **Copy and Install**。

<details>
<summary><strong>从 PKP1.4.3 或更早版本，或从游戏版本 2.0.1a 更新</strong></summary>

| 你使用的是 | 这样做 |
|---|---|
| **PKP1.4.1 至 PKP1.4.3** | 步骤相同。**在 Windows 上，请从[发布页面](../../releases)下载新的桌面应用**，并解压到一个新文件夹。**Update Now** 按钮从 PKP1.4.4 起在 Windows 上可用。 |
| **PKP1.4** | 在 Switch 上打开 PKP2NX 应用，进入 **This App → Updates**。如果更新已关闭，请先选择 **Turn Updates On / Off**，再选择 **Check for Update**。在 Mac 和 Linux 上打开桌面应用并接受更新。**在 Windows 上，请从**[发布页面](../../releases)**下载新的桌面应用**，并解压到新的文件夹。从 PKP1.4.4 开始，**Update Now** 按钮可以在 Windows 上使用。 |
| **PKP1.3 到 PKP1.3.2** | 在 Switch 上打开 PKP2NX 应用，进入 **System → Updates**。如果更新已关闭，请先选择 **Turn Updates On / Off**，再选择 **Check for Update**。在 Mac 和 Linux 上打开桌面应用并接受更新。**在 Windows 上，请从**[发布页面](../../releases)**下载新的桌面应用**，并解压到新的文件夹。从 PKP1.4.4 开始，**Update Now** 按钮可以在 Windows 上使用。 |
| **PKP1.3 到 PKP1.3.2，并且使用 Link Play** | 先完成上一行的步骤。然后在桌面应用中选择 **Prepare Pokopia** 和 **Copy and Install**。在 Switch 上打开 PKP2NX 应用，选择 **Install**。一起游玩的每台主机都要这样做：装有旧标题的主机看不到装有新标题的主机。 |
| **PKP1.2.3 或更早版本** | <a id="updating-to-pkp13"></a>请先按 [PKP1.3 的步骤](https://pkp2nx.com/install#update-13)操作一次。这些步骤会重新构建标题，让你的存档能超过 64 MiB。 |
| **游戏版本 2.0.1a** | 更新桌面应用，然后把游戏重新复制到主机。在主机上直接更新需要游戏版本 3.0.0。 |
| **更新之后，想要完整的 Lighter Shaders** | 在桌面应用中选择 **See Every Step → Shader Pack → Build Again**，然后选择 **Copy and Install**。使用 PKP1.4 或更新版本的包只需几分钟，更旧的包需要更长时间。 |

这个页面在 PKP1.4.1 及之后的应用中叫 **App Settings**，在 PKP1.4 中叫 **This App**，更早的版本中叫 **System**。

</details>

<a id="performance"></a>
## 性能

在我们自己的主机上以掌机模式测量，使用 Pokopia 3.0.0。你的结果取决于你的设置、频率以及在游戏中的位置。

**PKP1.5 新增**

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-15-pack-dark.svg">
  <img alt="完整着色器包的大小：PKP1.5 之前为 4.15 GB，PKP1.5 中为 0.97 GB" src="docs/img/perf-15-pack-light.svg">
</picture>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-15-lighter-dark.svg">
  <img alt="在 Switch V2 上使用 Lighter Shaders 时每帧的图形处理时间：关闭时 41.8 ms，开启时 34.5 ms" src="docs/img/perf-15-lighter-light.svg">
</picture>

图形处理时间减少并不总是意味着帧数更多。在处理器是瓶颈的地方，帧率保持不变。

**3D 分辨率（3D Resolution）**（使用 PKP1.4.3 测量）

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-143-upscaling-dark.svg">
  <img alt="Switch V2 上的平均帧率，分别为 1280x720，以及使用默认画面放大的 960x540。站立不动：23.5 和 31.0 fps。转动镜头：23.1 和 28.2。第二个地点：21.4 和 28.7" src="docs/img/perf-143-upscaling-light.svg">
</picture>

较小的 3D 画面运行更快，而 **Upscaling**（画面放大）会让它看起来更清晰。

**频率**（使用 PKP1.4 测量）

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-14-clocks-dark.svg">
  <img alt="不同频率下的平均帧率。普通频率：Switch V1 为 22.2，Switch Lite 为 23.8 fps。仅内存 1600 MHz：22.5 和 24.6。仅 CPU 1785 MHz：22.2 和 24.5。推荐频率：29.4 和 28.4" src="docs/img/perf-14-clocks-light.svg">
</picture>

我们推荐 CPU 1224 MHz、GPU 768 MHz、内存 1600 MHz。PKP2NX 不会超频。你需要单独的频率工具，风险自负。

我们的测量方法、启动时间、帧生成、每项设置的开销以及旧数据：**[性能指南（英文）](docs/performance.md)**。

<a id="help-and-guides"></a>
## 帮助与指南

遇到困难？请在 **[Discord](https://discord.pkp2nx.com)** 上提问，或[报告问题](../../issues)。欢迎在那里分享问题报告、测试结果和你的岛屿图片。不接受索要游戏文件或密钥的请求。

| 指南（英文） | 有什么帮助 |
|---|---|
| [新手安装指南](docs/setup-guide.md) | 自制固件、SD 卡和首次安装 |
| [桌面应用](docs/gui.md) · [电脑说明](docs/computer-notes.md) | 应用的每个页面，以及如何在 Windows、Linux 或 Mac 上启动 |
| [手机应用（测试版）](docs/phone-app.md) | 在 Android 手机上构建着色器包 |
| [设置与模组](docs/settings.md) | 每项设置和模组的作用，以及推荐频率 |
| [Link Play 与 Cloud Islands](docs/cloud-islands.md) | 在家一起玩 |
| [转移存档](docs/save-transfer.md) | 从模拟器、PC 版本或另一台主机转入，以及转回 |
| [影片指南](docs/movies.md) | 在 Linux 和 Mac 上获取 ffmpeg |
| [语言包](docs/language-packs.md) | 社区玩家制作的翻译（不包含在内，PKP2NX 未测试） |
| [已知限制](docs/known-limits.md) | 哪些功能还不能用，哪些尚未测试 |
| [常见问题](docs/faq.md) | 常见问题和故障 |

<details>
<summary><strong>面向模组作者、测试者和开发者</strong></summary>

这部分只在[英文 README](README.md#help-and-guides) 中。

</details>

## 网站

| 页面 | 内容 |
|---|---|
| [安装指南](https://pkp2nx.com/install) · [配置要求](https://pkp2nx.com/requirements) | 分步说明，以及每个版本的下载列表 |
| [功能](https://pkp2nx.com/features) · [性能](https://pkp2nx.com/performance) | PKP2NX 增加了什么，以及每次测量结果 |
| [Pokopia 游戏攻略](https://pkp2nx.com/guide) | 免费玩家攻略：技能、栖息地、制作、食物、岛屿和活动 |
| [帮助](https://pkp2nx.com/help) · [测试](https://pkp2nx.com/testing) | 问题解答，以及可在你的主机上重复的测试 |

<a id="faq"></a>
## 常见问题

<a id="rebuild-141"></a>**PKP1.5 需要重新构建着色器包吗？**
不需要。但要获得完整的 **Lighter Shaders**，请添加一次新的着色器：在桌面应用中打开 **See Every Step → Shader Pack**，选择 **Build Again**（重新构建），然后回到首页，选择 **Copy and Install**。如果你的包来自 PKP1.4 或更新版本，只需几分钟。更旧的包需要更长时间。如果你上次构建是在 PKP1.4.1 之前，这还会加入 **SGSR 1** 和 **Catmull-Rom**，并让默认的 **Bilinear + Sharpening** 在低于 1280x720 时真正锐化画面。

**更新后情况变差了，怎样退回？**
**App Settings → Updates → Undo Last Update** 会恢复之前的文件，直到你选择
**Keep This Update** 为止。如果应用完全打不开，请在 homebrew 菜单中打开独立的
**PKP2NX Rescue** 应用。

**能在底座模式下运行吗？OLED 版呢？**
底座模式：可以。OLED：芯片和内存与 Switch V2 相同，运行情况应该一样，但我们还没有试过。我们在 Switch V1、V2 和 Lite 上测试。

**原版系统能用吗？**
不能。游戏以未签名的 NSP 安装，需要带签名补丁的 Atmosphère。

**在哪里能拿到游戏、密钥或 dump？**
这里没有。只使用你拥有的游戏的 dump，并在你自己的主机上使用。索要游戏文件、
密钥或 dump 的请求会被关闭。

**PKPal 是什么？能和 PKP2NX 一起用吗？**
PKPal 是同一位开发者的另一个独立项目，适用于 Linux、Android、Windows 和 macOS。
两者可以配合使用：PKPal 支持来自 PKP2NX 的标准存档（请先备份存档）；从
PKP1.4-pre1 和 PKPal 1.0.0-pre1 起，可以在家庭网络中通过 Link Play 互相拜访。
已用开发版本在 Switch V1 和 Android 手机之间双向测试。你只需要适合自己游玩设备的
那一个。PKPal 基于什么项目，以及它的网站：
[帮助页面上的 PKPal](https://pkp2nx.com/help#faq-14-pkpal)（英文）。

更多解答：[常见问题](docs/faq.md)（英文）和[网站上的帮助](https://pkp2nx.com/help)。

## 支持本项目

如果 PKP2NX 对你有用，请**给本项目点个星**（本页右上角的 ☆ Star 按钮），并告诉玩 Pokopia 的朋友。这是免费的，还能帮助其他玩家找到它。

## 法律声明

PKP2NX 面向拥有这款游戏的人。你使用的 dump 必须来自你拥有的游戏，主机也必须是你自己的。

PKP2NX 不包含任何游戏文件、密钥、证书或任天堂的代码。你的密钥留在你的电脑上，
只用于打包标题。你用自己的 dump 构建出来的东西（标题、着色器包、影片包）包含
游戏数据，所以不要分享。

自己搭建的 Cloud Islands 只用于在你控制的硬件上进行私人局域网游戏；它不会
连接任天堂官方在线服务，也不会绕过主机封禁。请在 emuMMC 上保持屏蔽任天堂
服务器（`127.0.0.1 *nintendo*`）。

询问如何获取游戏、密钥或 dump 的问题会被关闭。

PKP2NX 是一个独立项目，与 Nintendo、Creatures Inc.、GAME FREAK inc. 或
The Pokémon Company 没有关联，也未获得其认可或赞助。Nintendo Switch 是
Nintendo 的商标。Pokémon、Pokopia 以及其他游戏和公司名称是其各自所有者的
商标；这里使用它们只是为了说明 PKP2NX 适用于哪些游戏。截图展示的是 PKP2NX
自己的设置界面，使用开源字体绘制；其中不含游戏美术。

## 致谢

PKP2NX 所依托的项目列在[英文 README](README.md#credits) 中。

## 许可证

GPL-3.0-or-later，见 [LICENSE](LICENSE)。详情见[英文 README](README.md#license)。
