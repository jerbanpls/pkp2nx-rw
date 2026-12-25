<!-- i18n source: 3ad0a0e883eeca9bff7334d652aeec227331785895409fccfb1410a126e381b8 -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/badge/release-latest-2ea44f)](../../releases/latest)
[![Downloads](https://img.shields.io/badge/downloads-all%20releases-blue)](../../releases)
[![Star this project](https://img.shields.io/badge/%E2%98%86-star%20this%20project-gold)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> 本文是[英文 README](README.md) 中面向玩家部分的翻译。如有出入，以英文为准。技术部分（构建、模组、技术细节、致谢、许可证）只在[英文 README](README.md) 中。

PKP2NX 使用你自己的游戏 dump，让 **Pokopia** 在 Switch 1 上原生运行。
它以 traumzip 的 [Ounce2NX](https://github.com/traumzip/Ounce2NX) 为基础起步，只为 Pokopia
（3.0.0 和 2.0.1a）制作，并加入了 Switch 1 的 Link Play（`ldn_mitm`）、
自己搭建的局域网 Cloud Islands、模组（3.0.0）、存档编辑器，以及在主机上直接更新。
游戏内活动也能用，用游戏自带 Settings 菜单里的时间旅行（3.0.0）甚至可以回到过去的活动。你必须拥有这款
游戏并提供自己的 dump；本项目不包含任何游戏数据。

**最新版本：[PKP1.3.2](../../releases/latest)** ·
**网站：[pkp2nx.com](https://pkp2nx.com/)** ·
**[报告问题](../../issues)**

如果 PKP2NX 对你有用，请**给本项目点个星**（本页右上角的 ☆ Star 按钮）。
这是免费的，还能帮助其他 Pokopia 玩家找到 PKP2NX。


## 网站

| 页面 | 内容 |
|---|---|
| [安装指南](https://pkp2nx.com/install) | 分步说明，以及每个版本的下载列表 |
| [配置要求](https://pkp2nx.com/requirements) | 主机和电脑需要什么 |
| [功能](https://pkp2nx.com/features) | PKP2NX 增加了什么，附设置应用的截图 |
| [Pokopia 游戏攻略](https://pkp2nx.com/guide) | 免费玩家攻略：技能、栖息地、制作、食物、活动 |
| [帮助与常见问题](https://pkp2nx.com/help) | 常见问题和故障的解答 |
| [性能](https://pkp2nx.com/performance) | 每次测量结果，附图表和所用设置 |
| [测试](https://pkp2nx.com/testing) | 可在你的主机上重复的测试，以及如何报告 |


<a id="whats-new-in-pkp131"></a>
## 社区

欢迎加入 NX2NX1 Discord：[discord.pkp2nx.com](https://discord.pkp2nx.com)。这是一个关于把 NX2（Switch 2）游戏移植到 NX1（Switch 1）的学习与研究服务器，主要面向像本项目这样的 Ounce2NX 分支（fork）。欢迎提交错误报告、测试结果和分支展示。你需要自己合法获得的游戏副本。服务器内禁止发布游戏文件、密钥、dump 以及盗版请求。

### 帮助 PKP2NX 成长

- **加入 Discord**:获得安装帮助、新版本公告,还能和其他玩家交流。
- **给项目点星**:在 GitHub 上点击本页右上角的 ☆ Star 按钮。
- **告诉朋友**:如果朋友在 Switch 1 上玩 Pokopia,把 [pkp2nx.com](https://pkp2nx.com/) 发给他们。
- **分享你的成果**:在 Discord 发一张你在 PKP2NX 上运行的岛屿截图或视频。
- **提交测试结果或错误报告**([方法](https://pkp2nx.com/testing))。每份报告都会让下一个版本更好。

## PKP1.3.2 新内容

PKP1.3.2 可以在 Switch 上安装（PKP2NX 应用，**System → Updates**），也可以用桌面应用安装，
不需要重新构建任何东西。还在用 PKP1.2.3 或更早的版本？请先用桌面应用做一次
[PKP1.3 的步骤](#updating-to-pkp13)，这样你的存档才能变大。

- **社区语言包**：以 RomFS 模组形式制作的粉丝翻译，可以复制到游戏的 `langpack` 文件夹。
  PKP2NX 不附带任何翻译。参见 [docs/language-packs.md](docs/language-packs.md)。
- **用你自己的礼物文件领取 Mystery Gift**（需开启 Online events）。PKP2NX 不包含任何礼物。
- **Copy to the console 会先检查转储**，拒绝没有复制完成的转储（[#2](../../issues/2)）。
- **Testing 标签页**（[#4](../../issues/4)）：Learn all moves 还会解锁 Jump、Dive 和食物加成；
  新增 **Unlock emotes and photo styles** 和 **Complete the catalog**（食谱、图鉴、栖息地、料理）。
  请先备份存档。
- 两个应用里都有 Discord 服务器的**社区链接**。

PKP2NX 开发者还没有在主机上试过其中任何一项：由玩家来测试。如果出了问题，请发送你的日志。

完整列表（英文）：[CHANGELOG.md](CHANGELOG.md#pkp132)。

<a id="updating-to-pkp13"></a>
## 更新到 PKP1.3

PKP1.3 让你的存档可以按游戏需要变大，而不是停在 64 MiB——这正是存档满了之后
保存失败的原因（[#5](../../issues/5)）。新的大小写在已安装的标题里，所以
**请重新构建一次标题并再次安装**。你的存档会保留。但还是请先用 **JKSV** 备份。

| 你使用的是 | 这样做 |
|---|---|
| **电脑应用 1.2.3 或更新版本**（Windows、Linux、Mac） | 打开应用并接受更新。打开 **Games → Pokopia**（从 PKP1.4-pre2 起为 **Dump**），构建 **title**（它会显示为未完成），按 **Copy the title only**，然后在 Switch 上用你的 NSP 安装器安装 `/switch/pkp2nx/install/Pokopia.nsp`。 |
| **早于 1.2.3 的电脑应用** | 从 [Releases](../../releases/latest) 下载应用，打开后按同样步骤操作。 |
| **只用 Switch**（System → Updates） | 它会提示这次更新需要电脑：按电脑应用的步骤做一次即可。之后的更新又可以在 Switch 上安装。 |
| **命令行** | `git pull`、`make game PROFILE=games/pokopia`、`sdftp.py push-settings` 和 `push-game games/pokopia`，然后安装标题。 |
| **第一次使用 PKP2NX** | 无需额外操作：[快速开始](#quick-start)构建的标题已经包含这个修复。 |


## PKP1.3 新内容

- **存档可以按游戏需要变大**（见上文），加载和保存时占用的内存也更少。
- 游戏自带 **Settings** 里的 **Testing 标签页**保留，**默认关闭**：打开
  **Testing features** 才能看到。包括 Building time skip、Finish crafting
  now、Auto-stack、Weather、Text speed、Time of day、
  Faster walking、Complete item list、Learn all moves、Max friendship、Unlock emotes and photo styles、Complete the catalog、
  Longer days 和 Add an item。使用前请用 JKSV 备份，报告问题时请附上日志
  （`/switch/pkp2nx/games/pokopia/logs/last.log`）。
- **存档编辑器**：招式轮盘和反应轮盘、Dive 和食物加成，以及单独解锁图鉴条目。
- 修复：Text speed、Faster walking 和 Longer days 现在能正确构建和开启；
  Mac 上的 ffmpeg 检测（[#3](../../issues/3)）；FTP 复制不再因
  "File exists" 而中断。

完整列表（英文）：[CHANGELOG.md](CHANGELOG.md#pkp13)。


### 你需要准备

- 一台装有 Atmosphère、签名补丁和 NSP 安装器的 Switch 1
- 固件：PKP2NX 在 22.5.0 上测试。我们用 19.0.1 试过的那一台主机上，
  游戏无法启动
- 你自己的游戏 dump：`exefs` 和 `romfs` 文件夹，或一个 `.nup` 文件。
  尽量使用 3.0.0 版本：2.0.1a 没有模组、游戏 Settings 里的额外标签页，也不能在主机上直接更新
- 你主机的密钥（`prod.keys`）
- 一台电脑：Windows x64（备选方案是 WSL2 下的 Linux）、Linux，或 Apple 芯片的 Mac
- 把文件复制到 SD 卡的方法：Switch 上的 FTP 应用、USB 或读卡器
- ffmpeg，一个免费程序，应用用它来压缩 Pokopia 的影片：见
  [影片指南](docs/movies.md)（大约 5 分钟）。在 Windows 上，PKP1.2.2 及以后
  版本自带 ffmpeg：可以跳过这一步。


<a id="quick-start"></a>
### 快速开始

1. 从 [Releases](../../releases/latest) 或
   [安装指南](https://pkp2nx.com/install)下载电脑应用：
   `PKP2NX-windows-x86_64.zip`（Windows）、`PKP2NX-x86_64.AppImage`（Linux）
   或 `PKP2NX-macos-arm64.zip`（Apple 芯片的 Mac）。打开它（各系统的说明见下文）。
2. 在 **Setup** 中选择你的密钥文件。
3. 在 **Console** 中选择连接 SD 卡的方式（FTP、USB 或 SD 卡文件夹），并测试连接。
4. 在 **Games**（从 PKP1.4-pre2 起为 **Dump**）中打开你的游戏并按步骤操作：选择 dump，构建标题，构建着色器包
   和影片包，把所有文件复制到主机。影片包需要 ffmpeg：
   **[影片指南](docs/movies.md)** 说明了如何获取（在 Windows 上，PKP1.2.2
   及以后版本自带）。
5. 在 Switch 上用你的 NSP 安装器安装 `/switch/pkp2nx/install/<Name>.nsp`
   （PKP1.2 之前的安装在文件夹改名前是 `/switch/ounce2nx/install/`）。
   然后从主页启动游戏。

每个游戏的设置都在 homebrew 菜单里的 **PKP2NX** 应用中；从 PKP1.2 起，
同一个应用也负责安装之后的更新（**System → Updates**）。第一次接触自制系统？
请先阅读[**新手完整设置指南**](docs/setup-guide.md)（英文）。从模拟器、电脑版
或另一台主机迁移存档：**[Moving your save](docs/save-transfer.md)**。
自己手动复制文件：[docs/usage.md](docs/usage.md#copying-by-hand)。
社区语言包（爱好者翻译，PKP2NX 未测试，不随附）：
[docs/language-packs.md](docs/language-packs.md)（英文）。

<details>
<summary><strong>Windows 说明</strong></summary>

1. 从 [Releases](../../releases) 下载 `PKP2NX-windows-x86_64.zip`，解压到
   只含 ASCII 字符的简单路径（例如 `C:\PKP2NX`，路径中不要有空格或中文等
   非 ASCII 字符）。
2. 运行 `bin\pkp2nx-gui.exe`。如果 Windows Defender SmartScreen 提示这是
   未签名的应用，点击**更多信息** -> **仍要运行**。
3. 在 **Console** 中使用 **FTP**、**USB (MTP)** 或 **SD 卡文件夹**。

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
   （`PKP2NX.app` 会在 `~/Downloads` 或 `/Applications` 中）。
2. 因为应用只有临时（ad-hoc）签名，第一次打开前，请在终端里清除一次 macOS 的
   隔离标记：

   ```bash
   xattr -cr ~/Downloads/PKP2NX.app
   ```

   *（如果你把 `PKP2NX.app` 移到了 `/Applications`，请改为运行
   `xattr -cr /Applications/PKP2NX.app`。）*
3. 打开 `PKP2NX.app`。在 **Console** 中使用 **FTP** 或 **SD 卡文件夹**
   （macOS 没有内置用于 USB 复制的 MTP 驱动）。

</details>


## 常见问题

**怎样更新 PKP2NX？**
在 homebrew 菜单中打开 PKP2NX 应用，然后进入 **System → Updates**。它无需
电脑就能安装已签名的更新。如果你是从 PKP1.1 升级，请先用电脑应用安装一次
PKP1.2。**PKP1.3 是例外**：它需要用电脑应用重新构建一次标题
（[更新到 PKP1.3](#updating-to-pkp13)）。

**PKP1.3 需要我做什么吗？**
需要，只做一次：用电脑应用重新构建标题并再次安装，这样存档就能超过 64 MiB。
你的存档会保留。各种情况的步骤：[更新到 PKP1.3](#updating-to-pkp13)。

**保存失败，提示 "not enough free storage space"。**
这就是 PKP1.3 取消的 64 MiB 限制（[#5](../../issues/5)）。先用 JKSV 备份，
然后按上文更新并重新构建标题。

**更新后情况变差了，怎样退回？**
**System → Updates → Undo last update** 会恢复之前的文件，直到你按下
**Keep this update** 为止。如果设置应用完全打不开，请在 homebrew 菜单中打开
独立的 **PKP2NX Rescue** 应用。

**游戏黑屏后回到 HOME 菜单。**
从 PKP1.2.1 起，SD 卡上缺少游戏文件时 Switch 会提示你：在电脑应用中再运行
一次 **Copy to the console**。如果只是一直黑屏，说明主机上还没有着色器包：
构建并复制它。

**游戏时钟或活动差了几个小时。**
把 Mods 菜单 Time 标签页中的 **Time zone** 一行设为你主机的时区
（PKP1.2 及以后版本，游戏版本 3.0.0）。

**能在底座模式下运行吗？OLED 版呢？**
两者都未测试。已在 Switch V1 和 Switch Lite 的掌机模式下测试。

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
