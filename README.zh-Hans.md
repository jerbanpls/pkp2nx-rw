<!-- i18n source: 01f936b1d2d123632bb63118e36483cce600db3bc4e83449400d4d02832aa5f6 -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/badge/release-latest-2ea44f)](../../releases/latest)
[![Downloads](https://img.shields.io/badge/downloads-all%20releases-blue)](../../releases)
[![Star this project](https://img.shields.io/badge/%E2%98%86-star%20this%20project-gold)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> 本文是[英文 README](README.md) 中面向玩家部分的翻译。如有出入，以英文为准。技术部分（构建、模组、技术细节、致谢、许可证）只在[英文 README](README.md) 中。

PKP2NX 使用你自己的游戏 dump，让 **Pokopia** 在 Switch 1 上原生运行。它只为 Pokopia
（游戏版本 3.0.0 和 2.0.1a）制作，并加入了家庭 Wi-Fi 上的 Link Play、自己搭建的 Cloud Islands、
模组、存档备份、存档编辑器，以及在主机上直接更新。你必须拥有这款游戏并提供自己的 dump。
本项目不包含任何游戏数据。

PKP2NX 以 traumzip 的 [Ounce2NX](https://github.com/traumzip/Ounce2NX) 为基础起步，
之后已重写为自己的代码。

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/switch-home-dark.png">
  <img alt="Switch 上的 PKP2NX 应用，有 Graphics Settings、Saves、Extras、Something Wrong 和 App Settings 几个方块" src="docs/img/switch-home.png">
</picture>

**最新版本：[PKP1.4.4](../../releases/latest)** ·
**网站：[pkp2nx.com](https://pkp2nx.com/)** ·
**[报告问题](../../issues)**

如果 PKP2NX 对你有用，请**给本项目点个星**（本页右上角的 ☆ Star 按钮）。
这是免费的，还能帮助其他 Pokopia 玩家找到 PKP2NX。

## 网站

| 页面 | 内容 |
|---|---|
| [安装指南](https://pkp2nx.com/install) | 分步说明，以及每个版本的下载列表 |
| [配置要求](https://pkp2nx.com/requirements) | 主机和电脑需要什么 |
| [功能](https://pkp2nx.com/features) | PKP2NX 增加了什么，附两个应用的截图 |
| [Pokopia 游戏攻略](https://pkp2nx.com/guide) | 免费玩家攻略：技能、栖息地、制作、食物、活动 |
| [帮助与常见问题](https://pkp2nx.com/help) | 常见问题和故障的解答 |
| [性能](https://pkp2nx.com/performance) | 每次测量结果，附图表和所用设置 |
| [测试](https://pkp2nx.com/testing) | 可在你的主机上重复的测试，以及如何报告 |

## 社区

欢迎加入 NX2NX1 Discord：[discord.pkp2nx.com](https://discord.pkp2nx.com)。这是一个关于把 NX2（Switch 2）游戏移植到 NX1（Switch 1）的学习与研究服务器，主要面向像本项目这样的 Ounce2NX 分支（fork）。欢迎提交错误报告、测试结果和分支展示。你需要自己合法获得的游戏副本。服务器内禁止发布游戏文件、密钥、dump 以及盗版请求。

### 帮助 PKP2NX 成长

- **加入 Discord**:获得安装帮助、新版本公告,还能和其他玩家交流。
- **给项目点星**:在 GitHub 上点击本页右上角的 ☆ Star 按钮。
- **告诉朋友**:如果朋友在 Switch 1 上玩 Pokopia,把 [pkp2nx.com](https://pkp2nx.com/) 发给他们。
- **分享你的成果**:在 Discord 发一张你在 PKP2NX 上运行的岛屿截图或视频。
- **提交测试结果或错误报告**([方法](https://pkp2nx.com/testing))。每份报告都会让下一个版本更好。

## PKP1.4.4 新内容

- **Windows 桌面应用更新**：**Update Now** 按钮从此版本开始可以使用。你现在的应用还不能用它，所以请再[手动下载一次新应用](#updating-to-pkp144)。
- **在 Switch 上制作 Frame Generation 文件**：现在 PKP2NX 应用也能制作这些文件，无需电脑应用。你仍然需要自己的 Lossless Scaling 中的 Lossless.dll。[步骤（英文）](docs/settings.md#experimental-frame-generation-lsfg)。
- **关闭应用时的错误**：如果从 HOME 菜单上的专用图标打开 PKP2NX 应用，关闭时有时会出现错误。此问题已修复。
- **USB 鼠标瞄准**：以前标记的方块不在光标处。现在应该就在光标下方。

### PKP1.4.3 新内容

- **一键支持 Link Play**：在 Switch 上打开 PKP2NX 应用，进入 **Extras → Link Play Support**，选择 **Install**（安装），然后重启主机。Link Play 所需的程序，即 spacemeowx2 的 **ldn_mitm**，现在已随 PKP2NX 提供。
- **轻松设置 Cloud Islands**：如果你有自己的岛屿服务器，进入 **Extras → Cloud Islands → Your Island Server**，选择 **Find It for Me**（帮我查找）。无需复制文件，也无需重启。
- **较低 3D Resolution（3D 分辨率）下画面更清晰**：游戏以低于 1280x720 的尺寸绘制时，地面和墙壁能保留更多细节。
- **新玩家的所有模组默认关闭**：在游戏的 **Settings → Mods** 中选择你想要的模组。如果你已经在玩，你的模组设置保持不变。
- **Box Tabs 现在可以使用了**：这个模组为收纳箱增加额外的页面。以前它从未真正开启过。

### PKP1.4.2 新内容

- **移除了风扇选项**：如果您在 **Extras → Fan** 中选择过风扇速度，请更新，然后打开一次 PKP2NX 应用。[原因（英文）](CHANGELOG.md#pkp142)。

### PKP1.4.1 新内容

- **更流畅的 Frame Generation（帧生成）**：现在几乎每个额外的帧都能显示到屏幕上。在我们的 Switch V1
  测试中，以前有一半会丢失。此功能仍处于实验阶段，默认关闭。
- **更好的画面放大（Upscaling）**：两个新选项让较低的 **3D Resolution**（3D 分辨率）看起来更清晰：
  边缘最锐利的 **SGSR 1**，以及 **Catmull-Rom**。**Bilinear + Sharpening** 现在真正会锐化画面。
  [速度和获取方法](docs/settings.md#upscaling)（英文）。
- **完整的存档编辑器**：**PokoHexNX (Beta)** 现在位于 **Extras** 和 **Saves** 中。你可以修改背包、居民、
  招式、升级和收藏，每项改动都能撤销。它会先备份你的存档，还可以替你把改动放进游戏。
- **更清楚的名称**：**Picture** 现在叫 **Graphics Settings**，**This App** 叫 **App Settings**，
  **Steady Speed** 叫 **Prioritize Performance**，**Always Sharp** 叫 **Prioritize Graphics**。
- **USB 鼠标（实验性）**：主机插入底座时，可以用 USB 鼠标作为游戏中的指针。请先把两个 Joy-Con 从主机上取下。
- **Custom 保持选中**：选择 **Custom** 后，应用不再显示成其他选项。
- **修复三个游戏错误**：雪花派对的烹饪锅现在可以马上使用，巨蔓藤博士的饰品可以再次取下，100,000 分的拍照挑战在英文版中会显示正确的数字。

<details>
<summary><b>PKP1.4 新内容</b></summary>

- **为 Pokopia 重写**：最初来自 Ounce2NX 的代码，现在已经是我们自己的代码，专为这一款游戏编写。
  过程中还修复了许多隐藏的错误。
- **全新外观**：两个应用都有了新设计，支持浅色和深色模式。桌面应用的首页始终显示你的下一步。
- **存档页面**：在 Switch 上就能备份、恢复和删除存档，不需要其他应用。
- **内置安装器**：PKP2NX 应用可以安装桌面应用制作的标题，不再需要单独的安装器。
- **第 4 个 CPU 核心共享（可选）**：在我们的 Switch Lite 和 Switch V1 上，每秒帧数提高约 5%，
  两台都超频到 CPU 1224 MHz、GPU 845 MHz。默认关闭。
- **Lighter Shaders（更轻的着色器，可选）**：关闭阴影时，图形芯片的工作量更少。默认关闭。
  [它的作用和原因](docs/settings.md#lighter-shaders)（英文）。
- **启动更快，着色器构建更快**：一台 Switch Lite 进入标题画面约需 74 秒，以前是 112 秒。
  在一台小型 Windows 笔记本电脑上，构建着色器的时间减少了约 40%。
- **加载画面与跳过标题画面**：为启动过程选一张图片，或直接进入你的存档。

</details>

所有改动、修复和已知问题都在[更新日志](CHANGELOG.md#pkp144)（英文）中。

### PKP1.4.4 的已知问题

- **Frame Generation（帧生成）：** 此功能仍处于实验阶段。开启时，按键反应会稍慢一点。
- **USB 鼠标：** 只用 Razer Naga Trinity 试过，而且是在修复瞄准之前。其他鼠标没有测试过。如果你的鼠标无法使用，请告诉我们是哪一款。
- **游戏版本 3.0.1：** 尚不支持。目前请继续使用 3.0.0。

### 正在进行的工作

- **游戏版本 3.0.1：** 我们正在为它准备 PKP2NX。
- **性能：** 我们正在努力提高热闹城镇中的帧率。

发布前计划可能会有变化。

<a id="updating-to-pkp144"></a><a id="updating-to-pkp143"></a><a id="updating-to-pkp142"></a><a id="updating-to-pkp141"></a>
## 更新到 PKP1.4.4

你的存档、设置和已完成的着色器包都会保留。但还是请先用 **JKSV** 备份存档
（homebrew 菜单 → JKSV → Pokopia → Back Up）。

| 你使用的是 | 这样做 |
|---|---|
| **PKP1.4.1, PKP1.4.2, PKP1.4.3** | 在 Switch 上打开 PKP2NX 应用，进入 **App Settings → Updates**。如果更新已关闭，请先选择 **Turn Updates On / Off**，再选择 **Check for Update**。更新后请打开一次应用。在 Mac 和 Linux 上打开桌面应用并接受更新。**在 Windows 上，请从**[发布页面](../../releases)**下载新的桌面应用**，并解压到新的文件夹。从 PKP1.4.4 开始，**Update Now** 按钮可以在 Windows 上使用。 |
| **PKP1.4** | 在 Switch 上打开 PKP2NX 应用，进入 **This App → Updates**。如果更新已关闭，请先选择 **Turn Updates On / Off**，再选择 **Check for Update**。在 Mac 和 Linux 上打开桌面应用并接受更新。**在 Windows 上，请从**[发布页面](../../releases)**下载新的桌面应用**，并解压到新的文件夹。从 PKP1.4.4 开始，**Update Now** 按钮可以在 Windows 上使用。 |
| **PKP1.3 到 PKP1.3.2** | 在 Switch 上打开 PKP2NX 应用，进入 **System → Updates**。如果更新已关闭，请先选择 **Turn Updates On / Off**，再选择 **Check for Update**。在 Mac 和 Linux 上打开桌面应用并接受更新。**在 Windows 上，请从**[发布页面](../../releases)**下载新的桌面应用**，并解压到新的文件夹。从 PKP1.4.4 开始，**Update Now** 按钮可以在 Windows 上使用。 |
| **PKP1.3 到 PKP1.3.2，并且使用 Link Play** | 先完成上一行的步骤。然后在桌面应用中选择 **Prepare Pokopia** 和 **Copy and Install**。在 Switch 上打开 PKP2NX 应用，选择 **Install**。一起游玩的每台主机都要这样做：装有旧标题的主机看不到装有新标题的主机。 |
| **PKP1.2.3 或更早版本** | <a id="updating-to-pkp13"></a>请先按 [PKP1.3 的步骤](https://pkp2nx.com/install#update-13)操作一次。这些步骤会重新构建标题，让你的存档能超过 64 MiB。 |
| **游戏版本 2.0.1a** | 更新桌面应用，然后把游戏重新复制到主机。在主机上直接更新需要游戏版本 3.0.0。 |
| **以上任何版本，更新之后** | **推荐，但不是必需：** [重新构建着色器包](#rebuild-141)，低于 1280x720 时画面更清晰。 |
| **第一次使用 PKP2NX** | 从[快速开始](#quick-start)开始。 |

这个页面在 PKP1.4.1 及之后的应用中叫 **App Settings**，在 PKP1.4 中叫 **This App**，更早的版本中叫 **System**。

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
   各系统的说明见下文。
2. **选择密钥文件**：进入 **Settings → Open Setup**。
3. **连接 Switch**：打开 **Connection**，选择 Wi-Fi（FTP）、USB 数据线或 SD 卡文件夹，
   然后选择 **Test the Connection**。
4. **添加 dump**：在首页选择 **Choose the Folder**。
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

<details>
<summary><strong>Windows 说明</strong></summary>

1. 从 [Releases](../../releases) 下载 `PKP2NX-windows-x86_64.zip`，解压到
   只含 ASCII 字符的简单路径（例如 `C:\PKP2NX`，路径中不要有空格或中文等
   非 ASCII 字符）。
2. 运行 `bin\pkp2nx-gui.exe`。如果 Windows Defender SmartScreen 提示这是
   未签名的应用，点击**更多信息** -> **仍要运行**。
3. 在 **Connection** 中使用 **Wi-Fi (FTP)**、**USB Cable**（USB 数据线）或
   **SD Card Folder**（SD 卡文件夹）。

</details>

<details>
<summary><strong>通过 WSL2 使用 Windows（备选方案）</strong></summary>

如果 Windows 应用有问题，可以改在装有 Ubuntu 的 WSL2 中运行 Linux AppImage。

- 窗口需要 OpenGL 驱动：
  `sudo apt install libgl1-mesa-dri`
- 文件选择窗口需要 zenity：`sudo apt install zenity`。没有它就要手动输入
  路径。像 `D:\switch\prod.keys` 这样的 Windows 路径也可以。
- 重新编码影片需要 ffmpeg：`sudo apt install ffmpeg`（[影片指南](docs/movies.md)）
- WSL2 只能使用电脑一半的内存。如果构建着色器包时内存不足，在 WSL 设置中给
  WSL2 更多内存，然后用 `wsl --shutdown` 重启它。
- 把 dump 放在 Linux 文件系统里，比如你的主目录。从 `/mnt/c` 读取很慢。
- USB 复制在 Linux 上测试过，在 WSL2 中没有。

</details>

<details>
<summary><strong>Linux 说明</strong></summary>

先让 AppImage 可执行（只需一次），然后启动：

```bash
chmod +x PKP2NX-x86_64.AppImage
./PKP2NX-x86_64.AppImage
```

</details>

<details>
<summary><strong>macOS（Apple 芯片）说明</strong></summary>

> 需要 macOS 13 或更新版本的 Apple 芯片 Mac（arm64）。当 GitHub 没有空闲的
> Mac 构建机时，Mac 版下载可能比 Windows 和 Linux 文件晚一点出现。目前还没有
> 人在真实 Mac 上反馈过：欢迎反馈。

1. 从 [Releases](../../releases) 下载 `PKP2NX-macos-arm64.zip` 并解压
   （把 `PKP2NX.app` 放到 `~/Downloads` 或 `/Applications` 中）。
2. 因为应用只有临时（ad-hoc）签名，第一次打开前，请在终端里清除一次 macOS 的
   隔离标记：

   ```bash
   xattr -cr ~/Downloads/PKP2NX.app
   ```

   *（如果你把 `PKP2NX.app` 移到了 `/Applications`，请改为运行
   `xattr -cr /Applications/PKP2NX.app`。）*
3. 打开 `PKP2NX.app`。在 **Connection** 中使用 **Wi-Fi (FTP)** 或
   **SD Card Folder**（SD 卡文件夹）
   （macOS 没有内置用于 USB 复制的 MTP 驱动）。

</details>

## 常见问题

**怎样更新 PKP2NX？**
在 homebrew 菜单中打开 PKP2NX 应用，然后进入 **App Settings → Updates**（PKP1.4 中是 **This App**，
更早的版本中是 **System**）。它无需电脑就能安装已签名的更新。如果你是从 PKP1.2.3 或更早版本升级，
需要用一次桌面应用：见[更新到 PKP1.4.4](#updating-to-pkp144)。

<a id="rebuild-141"></a>**PKP1.4.4 需要重新构建着色器包吗？**
不需要，但如果你使用 **Prioritize Performance**（默认）或低于 1280x720 的 **3D Resolution**，我们推荐这样做。
这会加入 **SGSR 1** 和 **Catmull-Rom**，并让默认的 **Bilinear + Sharpening** 真正锐化画面。
在桌面应用中打开 **See Every Step → Shader Pack**，选择 **Build Again**（重新构建），然后回到第一页并选择
**Copy and Install**。如果你的着色器包是用 PKP1.4 构建的，
只有三个小着色器是新的；更旧的包需要更长时间。使用 **Prioritize Graphics** 时不需要。
如果你删除了着色器工作文件夹，所有内容都要重新构建，可能需要几个小时。
如果你已经用 PKP1.4.1 重新构建过，就不需要再构建一次。

**保存失败，提示 "not enough free storage space"。**
这是 PKP1.3 之前的 64 MiB 限制（[#5](../../issues/5)）。先用 JKSV 备份，然后按
[PKP1.3 的步骤](https://pkp2nx.com/install#update-13)操作。

**更新后情况变差了，怎样退回？**
**App Settings → Updates → Undo Last Update** 会恢复之前的文件，直到你选择
**Keep This Update** 为止。如果应用完全打不开，请在 homebrew 菜单中打开独立的
**PKP2NX Rescue** 应用。

**游戏黑屏后回到 HOME 菜单。**
SD 卡上缺少游戏文件时，Switch 会提示你：在桌面应用中再次选择 **Copy and Install**。
如果只是一直黑屏，说明主机上还没有着色器包：选择 **Prepare Pokopia**，然后再复制一次。

**游戏时钟或活动差了几个小时。**
把 Mods 菜单 Time 标签页中的 **Time zone** 一行设为你主机的时区（游戏版本 3.0.0）。

**能在底座模式下运行吗？OLED 版呢？**
底座模式：可以。一位 Discord 成员反馈，长时间在底座模式下游玩没有出现错误；我们自己还没有测试。OLED：芯片和内存与 Switch V2 相同，运行情况应该一样，但我们还没有试过。我们在 Switch V1、V2 和 Lite 的掌机模式下测试。

**原版系统能用吗？**
不能。游戏以未签名的 NSP 安装，需要带签名补丁的 Atmosphère。

**为什么需要我主机的密钥？**
只用于在你的电脑上打包标题（NSP）。永远不要分享你的密钥。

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

更多解答：[网站上的帮助与常见问题](https://pkp2nx.com/help)和
[docs/faq.md](docs/faq.md)（英文）。

## 法律声明

只使用你拥有的游戏的 dump，并在你自己的主机上使用。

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
