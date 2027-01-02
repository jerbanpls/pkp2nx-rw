<!-- i18n source: f6899ace70f65ee94db935d28c67dba46f5e5c7f872a9b0d2dfc8295c9345c7e -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/github/v/release/jerbanpls/pkp2nx-rw?display_name=release&label=release&color=2ea44f)](../../releases/latest)
[![Total downloads](https://img.shields.io/github/downloads/jerbanpls/pkp2nx-rw/total?label=total%20downloads&color=blue)](../../releases)
[![Star this project](https://img.shields.io/github/stars/jerbanpls/pkp2nx-rw?label=%E2%98%86%20stars&color=gold&style=flat)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> 이 문서는 [영어 README](README.md) 중 플레이어를 위한 부분을 번역한 것입니다. 내용이 다르면 영어 원문이 기준입니다. 기술적인 부분(빌드, 모드, 기술 세부 사항, 크레딧, 라이선스)은 [영어 README](README.md)에만 있습니다.

**직접 소유한 게임으로 Switch 1에서 Pokopia를 플레이하세요.** PKP2NX는 무료 오픈 소스이며, 이 게임 하나만을 위해 만들어졌습니다. 게임을 소유하고 직접 덤프를 준비해야 합니다. 게임 데이터는 포함되어 있지 않습니다.

**다운로드: [PKP1.5](../../releases/latest)** · **[빠른 시작](#quick-start)** ·
**[Discord에서 도움받기](https://discord.pkp2nx.com)** · **[pkp2nx.com](https://pkp2nx.com/)**

<p align="center">
  <img alt="PKPal2NX 로고" src="docs/img/logo.png" width="640">
</p>

**이 페이지의 내용:** [PKP2NX의 특징](#why-pkp2nx) · [시작하기](#getting-started) · [앱 소개](#the-apps) · [새로운 점](#whats-new-in-pkp15) · [업데이트](#updating-to-pkp15) · [성능](#performance) · [도움말과 가이드](#help-and-guides) · [FAQ](#faq)

<a id="why-pkp2nx"></a>
## PKP2NX의 특징

PKP2NX의 모든 작업은 Switch 1의 Pokopia를 위한 것입니다. 여러분이 얻는 것은 다음과 같습니다.

| | 제공되는 것 |
|---|---|
| **본체에서 바로 실행** | 게임이 Switch 1 자체에서 실행되고 HOME 메뉴에서 시작됩니다. 스트리밍이 아닙니다. |
| **게임 자체 설정 안의 모드** | 미니맵, 건축 카메라, 주민으로 플레이하기, 그 밖에 20개 이상의 모드. 직접 켜기 전까지는 꺼져 있으며, **Vanilla Mode**는 게임을 원래 그대로 유지합니다. |
| **집에서 함께 플레이** | 집 Wi-Fi에서 하는 Link Play와 직접 운영하는 서버의 Cloud Islands. 둘 다 Switch의 PKP2NX 앱에서 설정합니다. |
| **세이브를 소중하게** | 본체에서 백업하고 복원합니다. 세이브 에디터(베타)는 먼저 백업을 만들고 모든 변경을 되돌릴 수 있습니다. |
| **되돌릴 수 있는 업데이트** | 본체에서 바로 받는 서명된 업데이트. **Undo Last Update**와 별도의 Rescue 앱이 이전 버전을 되돌립니다. |
| **개인정보를 생각한 설계** | 계정도 추적도 없습니다. [무엇이 언제 인터넷에 연결되는지(영어)](PRIVACY.md). |
| **속도에 대한 투명한 공개** | 측정 결과를 사용한 본체, 클럭, 설정과 함께 공개합니다. [좋은 결과도 나쁜 결과도(영어)](docs/performance.md). |
| **실제 본체에서 테스트** | Switch V1, Switch V2, Switch Lite 각 한 대. [테스트하지 않은 것(영어)](docs/known-limits.md). |

<a id="getting-started"></a>
## 시작하기

### 필요한 것

- Atmosphère와 서명 패치가 있는 Switch 1
- 펌웨어 22.5.0. PKP2NX를 테스트한 버전입니다. 19.0.1로 시험해 본 한 대에서는 게임이
  시작되지 않았습니다
- 직접 만든 게임 덤프: `exefs`와 `romfs` 폴더, 또는 `.nup` 파일. 가능하면 3.0.0 버전을
  사용하세요. 2.0.1a에서는 모드, 추가 설정 탭, 본체에서 하는 업데이트를 쓸 수 없습니다
- 본체의 키(`prod.keys`). 키는 PC에만 남습니다
- Windows(64비트) 또는 Linux PC, 또는 Apple 실리콘 Mac
- SD 카드에 파일을 복사할 방법: Switch의 FTP 앱, USB 케이블, 또는 카드 리더기
- Linux와 Mac의 경우: ffmpeg. 게임의 동영상을 줄이는 무료 프로그램입니다
  ([동영상 가이드](docs/movies.md)). Windows 앱에는 들어 있습니다

별도의 NSP 설치 프로그램은 필요하지 않습니다.

<a id="quick-start"></a>
### 빠른 시작

1. **데스크톱 앱 받기**: [Releases](../../releases/latest) 또는
   [설치 가이드](https://pkp2nx.com/install)에서 내려받습니다:
   `PKP2NX-windows-x86_64.zip`(Windows), `PKP2NX-x86_64.AppImage`(Linux),
   `PKP2NX-macos-arm64.zip`(Apple 실리콘 Mac).
   [사용 중인 시스템의 참고 사항](docs/computer-notes.md)(영어)을 확인하세요.
2. **키 파일 고르기**: **Settings → Open Setup**으로 갑니다.
3. **Switch 연결하기**: **Connection**을 열고 Wi-Fi(FTP), USB 케이블, SD 카드 폴더 중 하나를
   고른 다음 **Test the Connection**을 선택합니다.
4. **덤프 추가하기**: 첫 페이지에서 **Choose the Folder**를 선택합니다.

   **셰이더 팩을 Android 휴대전화에서 만들고 싶으신가요?** **Prepare Pokopia**를 선택하지 말고
   [휴대전화 앱 가이드(영어)](docs/phone-app.md)를 따르세요.

5. **게임 준비하기**: **Prepare Pokopia**를 선택합니다. 타이틀, 셰이더 팩, 동영상 팩을 만듭니다.
   처음에는 몇 시간이 걸릴 수 있습니다. 중간에 멈추고 나중에 이어서 할 수 있습니다.
6. **복사하기**: **Copy and Install**을 선택합니다.
7. **설치하기**: Switch의 홈브루 메뉴에서 PKP2NX 앱을 열고 **Install**을 선택합니다. 그런 다음
   HOME 메뉴에서 Pokopia를 실행합니다.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/pc-home-dark.png">
  <img alt="데스크톱 앱의 첫 페이지. 큰 타일에 다음 단계가 표시되고 그 아래에 네 단계가 나열됨" src="docs/img/pc-home.png">
</picture>

커스텀 펌웨어가 처음이라면 먼저 **[초보자 설정 가이드](docs/setup-guide.md)**(영어)를
읽어 보세요. 에뮬레이터, PC 버전, 다른 본체에서 세이브를 옮기려면
**[세이브 옮기기](docs/save-transfer.md)**(영어)를 보세요. 파일을 직접 복사하려면
[docs/usage.md](docs/usage.md#copying-by-hand)(영어)를 보세요.

<a id="the-apps"></a>
## 앱 소개

플레이하려면 처음 두 개가 필요합니다. 휴대전화 앱은 선택 사항입니다. 모드와 치트는 이 앱들이 아니라 게임 안의 **Settings** 메뉴에 있습니다.

| 앱 | 실행되는 곳 | 하는 일 |
|---|---|---|
| **데스크톱 앱** | Windows, Mac 또는 Linux | 여러분의 덤프로 Pokopia를 준비하고, 셰이더 팩을 만들고, 모든 것을 Switch로 복사합니다. 세이브 백업의 사본을 컴퓨터에 보관할 수도 있습니다. **여기서 시작하세요.** |
| **PKP2NX 앱** | 여러분의 Switch | 게임 타이틀을 설치하고, 그래픽 설정을 바꾸고, 세이브를 백업하고 편집하며, Link Play와 Cloud Islands를 설정하고, 업데이트를 받습니다. |
| **[휴대전화 앱(베타)](docs/phone-app.md)** | Android | 셰이더 팩을 휴대전화에서 만들어, 가장 오래 걸리는 단계를 컴퓨터가 하지 않아도 됩니다. 게임 타이틀을 만들려면 컴퓨터가 한 번은 필요합니다. |

<details>
<summary><strong>세 앱의 사진 보기</strong></summary>

Switch 앱과 데스크톱 앱의 사진은 테스트용 SD 카드로 컴퓨터에서 실행한 앱의 화면이며, 본체의 화면이 아닙니다. 휴대전화 앱의 사진은 실제 Android 휴대전화에서 찍은 것입니다.

| 게임 실행 방식 | 화면 설정 |
|---|---|
| ![게임 실행 방식의 세 가지 선택지: Prioritize Performance, Prioritize Graphics, Custom](docs/img/switch-run.png) | ![화면 설정: 3D 해상도, 업스케일링, FPS 제한, 동적 해상도. 각각 짧은 설명이 있음](docs/img/switch-picture.png) |

| Switch의 세이브 | 컴퓨터의 세이브 |
|---|---|
| ![Switch의 Saves 페이지: Back up now와 백업 세 개의 목록](docs/img/switch-saves.png) | ![데스크톱 앱의 Saves 페이지: 백업을 컴퓨터로 복사하거나 다시 Switch로 복사](docs/img/pc-saves.png) |

**휴대전화 앱, 단계별 안내**([영어 가이드](docs/phone-app.md)):

| 덤프 고르기 | 팩 만들기 | SD 카드에 저장하기 | 나중에 새 셰이더 추가하기 |
|---|---|---|---|
| ![휴대전화 앱의 첫 페이지: 필요한 것과 덤프 폴더를 고르는 버튼](docs/img/phone-start.png) | ![셰이더 팩을 만드는 중인 휴대전화 앱. 진행 상황과 Stop 버튼이 있음](docs/img/phone-build.png) | ![완성된 팩을 SD 카드에 저장한 휴대전화 앱](docs/img/phone-save.png) | ![완성된 팩에 새 셰이더를 추가할지 묻는 휴대전화 앱](docs/img/phone-add.png) |

| 가벼운 셰이더와 그림자 | 네 번째 CPU 코어 |
|---|---|
| ![Lighter Shaders, 텍스처 세부 묘사, 그림자 설정](docs/img/switch-more.png) | ![RAM 압축과 네 번째 CPU 코어](docs/img/switch-cpu.png) |

| 실험적 기능(기본값 꺼짐) | 문제가 있나요? |
|---|---|
| ![실험적 설정, Frame generation이 선택됨](docs/img/switch-exp.png) | ![도움말 페이지: 마지막 실행, 지금 실행 중인 것, 초기화](docs/img/switch-wrong.png) |

| 게임 준비 | Switch로 복사 |
|---|---|
| ![셰이더 팩을 만드는 중인 데스크톱 앱](docs/img/pc-prepare.png) | ![게임을 복사할 준비가 된 데스크톱 앱](docs/img/pc-copy.png) |

</details>

<a id="whats-new-in-pkp15"></a>
## PKP1.5의 새로운 점

- **훨씬 작아진 셰이더 팩:** 전체 팩이 4.15 GB에서 0.97 GB로 줄었고, 모든 셰이더가 그대로 들어 있습니다. [자세히(영어)](docs/faq.md#can-the-shader-pack-be-smaller).
- **Lighter Shaders(가벼운 셰이더) 강화:** 그래픽 칩의 부담이 줄었습니다. 새 플레이어는 처음부터 켜져 있습니다. 이미 플레이 중이라면 설정이 그대로 유지됩니다. [기능(영어)](docs/settings.md#lighter-shaders).
- **사용해 볼 새 모드:** 건축, 이동, 보관, 사진 등. 아래 목록에 있습니다.
- **Vanilla Mode(원본 모드):** Pokopia를 원래 그대로 플레이하세요. **Extras**에서 켜거나, 데스크톱 앱의 **Settings → Open Setup**에서 켭니다.
- **Android 휴대전화로 셰이더 팩 만들기(베타):** [휴대전화 앱(영어)](docs/phone-app.md)이 여러분의 덤프로 팩을 만듭니다.
- **2027년 말까지의 이벤트:** 게임 자체 달력의 이벤트 다섯 개가 **Time** 탭에 추가되었습니다.

<details>
<summary><strong>모든 새 모드와 켜는 방법</strong></summary>

모두 꺼져 있습니다. 게임에서 **Settings → Testing**을 열고 **Testing Features**를 켠 다음 원하는 모드를 켜세요. 게임 버전 3.0.0이 필요합니다. [각 모드의 기능(영어)](docs/settings.md).

| 용도 | 모드 |
|---|---|
| **건축** | Building Camera, Free Building, Undo Last Block, Look-At Info |
| **이동** | Auto-Run, Minimap, Resident Finder, Pokedex Teleport, Go Home When Stuck |
| **기록** | Daily Checklist, Achievements, What's Missing, Item Finder, Legendary Tracker |
| **보관** | Cheaters Chest, Bigger Portal Pod, Bigger Stacks |
| **화면과 색상** | Free Photo Camera, Hide Screen Info, Camera Distance, Color Presets, Colorblind Assist |
| **재미** | Play as a Resident, Resident Battle, Your Own Music |
| **치트** | Free Crafting, Gathering Boost, Longer Food Power-Ups |

**Bigger Stacks:** Link Play를 하거나 PKP2NX 없이 이 세이브를 사용하기 전에 끄고, 99개가 넘는 묶음이 없는지 확인하세요. 게임 자체가 더 큰 묶음을 99개로 줄입니다.

</details>

모든 변경 사항과 이전 버전의 내용은 [변경 기록](CHANGELOG.md#pkp15)(영어)에 있습니다.

### PKP1.5의 알려진 문제

- **Windows에서 PKP1.4.4로부터 업데이트:** PKP1.4.4에는 아직 이전 업데이트 프로그램이 있습니다. "the app did not close"라고 나오면 **Update Now**를 다시 선택하세요. 백신 프로그램이 파일을 붙잡고 있으면 업데이트가 중간에 멈출 수 있습니다. 그럴 때는 [새 앱을 다운로드](../../releases/latest)해 앱 폴더에 덮어써서 압축을 푸세요.
- **작아진 셰이더 팩:** Switch에는 다음 업데이트까지 큰 팩이 남아 있을 수 있습니다. **PKP2NX Rescue**가 PKP1.5 이전 버전을 되돌릴 수 있는 동안에는 그 버전에 큰 팩이 필요합니다.
- **새 모드:** 새로 나온 기능이므로 먼저 세이브를 백업하세요. 작동하지 않는 것이 있으면 알려 주세요.
- **게임 버전 3.0.1:** 아직 지원하지 않습니다. 지금은 3.0.0을 유지하세요.

**작업 중:** 게임 버전 3.0.1 지원과 북적이는 마을에서의 더 높은 프레임 속도. 출시 전에 계획이 바뀔 수 있습니다.

<a id="updating-to-pkp15"></a><a id="updating-to-pkp144"></a><a id="updating-to-pkp143"></a><a id="updating-to-pkp142"></a><a id="updating-to-pkp141"></a>
## PKP1.5로 업데이트

세이브, 설정, 셰이더는 그대로 유지됩니다.

1. **세이브 백업하기:** Switch의 PKP2NX 앱에서 **Saves → Back Up Now**로 이동하세요.
2. **Switch 업데이트하기:** **App Settings → Updates → Check for Update**로 이동하세요. 업데이트가 꺼져 있으면 먼저 **Turn Updates On / Off**를 선택하세요. 업데이트 후 앱을 한 번 여세요.
3. **컴퓨터 업데이트하기:** 데스크톱 앱을 열고 업데이트를 수락하세요.
4. **더 작은 팩 받기:** 게임을 한 번 실행하세요. 그런 다음 데스크톱 앱에서 **Copy and Install**을 선택하세요.

<details>
<summary><strong>PKP1.4.3 이하 또는 게임 버전 2.0.1a에서 업데이트하는 경우</strong></summary>

| 사용 중인 것 | 할 일 |
|---|---|
| **PKP1.4.1~PKP1.4.3** | 같은 방법입니다. **Windows에서는 [릴리스 페이지](../../releases)에서 새 데스크톱 앱을 다운로드**해 새 폴더에 압축을 푸세요. **Update Now** 버튼은 Windows에서 PKP1.4.4부터 작동합니다. |
| **PKP1.4** | Switch에서 PKP2NX 앱을 열고 **This App → Updates**로 갑니다. 업데이트가 꺼져 있으면 먼저 **Turn Updates On / Off**를 선택합니다. 그런 다음 **Check for Update**를 선택합니다. Mac과 Linux에서는 데스크톱 앱을 열고 업데이트를 수락합니다. **Windows에서는 새 데스크톱 앱을** [릴리스 페이지](../../releases)에서 내려받아 새 폴더에 압축을 푸세요. **Update Now** 버튼은 PKP1.4.4부터 Windows에서 작동합니다. |
| **PKP1.3~PKP1.3.2** | Switch에서 PKP2NX 앱을 열고 **System → Updates**로 갑니다. 업데이트가 꺼져 있으면 먼저 **Turn Updates On / Off**를 선택합니다. 그런 다음 **Check for Update**를 선택합니다. Mac과 Linux에서는 데스크톱 앱을 열고 업데이트를 수락합니다. **Windows에서는 새 데스크톱 앱을** [릴리스 페이지](../../releases)에서 내려받아 새 폴더에 압축을 푸세요. **Update Now** 버튼은 PKP1.4.4부터 Windows에서 작동합니다. |
| **PKP1.3~PKP1.3.2이고 Link Play를 사용** | 위 단계를 먼저 하세요. 그런 다음 데스크톱 앱에서 **Prepare Pokopia**와 **Copy and Install**을 선택합니다. Switch에서 PKP2NX 앱을 열고 **Install**을 선택합니다. 함께 플레이하는 모든 본체에서 하세요. 이전 타이틀이 설치된 본체에서는 새 타이틀이 설치된 본체가 보이지 않습니다. |
| **PKP1.2.3 이하** | <a id="updating-to-pkp13"></a>먼저 [PKP1.3 단계](https://pkp2nx.com/install#update-13)를 한 번 진행하세요. 세이브가 64 MiB를 넘을 수 있도록 타이틀을 다시 빌드하는 단계입니다. |
| **게임 버전 2.0.1a** | 데스크톱 앱을 업데이트한 다음 게임을 본체에 다시 복사합니다. 본체에서 하는 업데이트에는 게임 버전 3.0.0이 필요합니다. |
| **업데이트 후, Lighter Shaders를 모두 쓰려면** | 데스크톱 앱에서 **See Every Step → Shader Pack → Build Again**을 선택한 다음 **Copy and Install**을 선택하세요. PKP1.4 이상에서 만든 팩은 몇 분이면 되고, 더 오래된 팩은 더 오래 걸립니다. |

앱에서 이 페이지의 이름은 PKP1.4.1부터 **App Settings**이고, PKP1.4에서는 **This App**, 그
이전에는 **System**입니다.

</details>

<a id="performance"></a>
## 성능

저희가 가진 본체에서 휴대 모드와 Pokopia 3.0.0으로 측정했습니다. 결과는 설정, 클럭 속도, 게임 속 장소에 따라 달라집니다.

**PKP1.5의 새 결과**

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-15-pack-dark.svg">
  <img alt="전체 셰이더 팩의 크기: PKP1.5 이전 4.15 GB, PKP1.5에서 0.97 GB" src="docs/img/perf-15-pack-light.svg">
</picture>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-15-lighter-dark.svg">
  <img alt="Switch V2에서 Lighter Shaders의 프레임당 그래픽 처리 시간: 설정을 끄면 41.8 ms, 켜면 34.5 ms" src="docs/img/perf-15-lighter-light.svg">
</picture>

그래픽 처리 시간이 줄어도 항상 프레임이 늘어나는 것은 아닙니다. 프로세서가 한계인 곳에서는 프레임 속도가 그대로입니다.

**3D 해상도(3D Resolution)** (PKP1.4.3으로 측정)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-143-upscaling-dark.svg">
  <img alt="Switch V2의 평균 프레임 속도, 1280x720과 기본 업스케일링을 쓴 960x540. 가만히 서 있을 때: 23.5와 31.0 fps. 카메라를 돌릴 때: 23.1과 28.2. 두 번째 장소: 21.4와 28.7" src="docs/img/perf-143-upscaling-light.svg">
</picture>

3D 화면이 작을수록 빠르게 실행되고, **Upscaling**(업스케일링)이 더 선명하게 보이게 합니다.

**클럭 속도** (PKP1.4로 측정)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-14-clocks-dark.svg">
  <img alt="클럭 속도별 평균 프레임 속도. 일반 클럭: Switch V1 22.2, Switch Lite 23.8 fps. 메모리만 1600 MHz: 22.5와 24.6. CPU만 1785 MHz: 22.2와 24.5. 권장 클럭: 29.4와 28.4" src="docs/img/perf-14-clocks-light.svg">
</picture>

CPU 1224 MHz, GPU 768 MHz, 메모리 1600 MHz를 권장합니다. PKP2NX는 오버클럭을 하지 않습니다. 별도의 클럭 도구가 필요하며, 위험은 본인이 감수해야 합니다.

측정 방법, 시작 시간, 프레임 생성, 각 설정의 부담, 이전 데이터: **[성능 가이드(영어)](docs/performance.md)**.

<a id="help-and-guides"></a>
## 도움말과 가이드

막히셨나요? [**Discord**](https://discord.pkp2nx.com)에서 물어보거나 [버그를 신고](../../issues)하세요. 버그 신고, 테스트 결과, 여러분의 섬 사진을 환영합니다. 게임 파일이나 키를 요청하는 글은 받지 않습니다.

| 가이드(영어) | 도움이 되는 내용 |
|---|---|
| [초보자 설치 가이드](docs/setup-guide.md) | 커스텀 펌웨어, SD 카드, 첫 설치 |
| [데스크톱 앱](docs/gui.md) · [컴퓨터 참고 사항](docs/computer-notes.md) | 앱의 모든 페이지와 Windows, Linux, Mac에서 실행하는 방법 |
| [휴대전화 앱(베타)](docs/phone-app.md) | Android 휴대전화에서 셰이더 팩 만들기 |
| [설정과 모드](docs/settings.md) | 각 설정과 모드의 기능, 권장 클럭 |
| [Link Play와 Cloud Islands](docs/cloud-islands.md) | 집에서 함께 플레이하기 |
| [세이브 옮기기](docs/save-transfer.md) | 에뮬레이터, PC 버전, 다른 본체에서 가져오기와 그 반대 |
| [동영상 가이드](docs/movies.md) | Linux와 Mac에서 ffmpeg 받기 |
| [언어 팩](docs/language-packs.md) | 커뮤니티 팬 번역(포함되지 않음, PKP2NX가 테스트하지 않음) |
| [알려진 제한](docs/known-limits.md) | 아직 작동하지 않는 것과 테스트하지 않은 것 |
| [FAQ](docs/faq.md) | 자주 묻는 질문과 문제 |

<details>
<summary><strong>모드 제작자, 테스터, 개발자를 위한 내용</strong></summary>

이 부분은 [영어 README](README.md#help-and-guides)에만 있습니다.

</details>

## 웹사이트

| 페이지 | 내용 |
|---|---|
| [설치 가이드](https://pkp2nx.com/install) · [요구 사항](https://pkp2nx.com/requirements) | 단계별 설명과 모든 릴리스의 다운로드 목록 |
| [기능](https://pkp2nx.com/features) · [성능](https://pkp2nx.com/performance) | PKP2NX가 추가하는 것과 모든 측정 결과 |
| [Pokopia 공략 가이드](https://pkp2nx.com/guide) | 무료 플레이어 가이드: 스킬, 서식지, 제작, 음식, 섬, 이벤트 |
| [도움말](https://pkp2nx.com/help) · [테스트](https://pkp2nx.com/testing) | 질문에 대한 답과 본체에서 반복할 수 있는 테스트 |

## FAQ

<a id="rebuild-141"></a>**PKP1.5를 위해 셰이더 팩을 다시 만들어야 하나요?**
아니요. 하지만 **Lighter Shaders**를 모두 쓰려면 새 셰이더를 한 번 추가하세요. 데스크톱 앱에서 **See Every Step → Shader Pack**을 열고 **Build Again**(다시 만들기)을 선택한 다음, 첫 페이지로 돌아가 **Copy and Install**을 선택하세요. 팩이 PKP1.4 이상에서 만든 것이면 몇 분이면 됩니다. 더 오래된 팩은 더 걸립니다. PKP1.4.1 이전에 마지막으로 만들었다면 **SGSR 1**과 **Catmull-Rom**도 추가되고, 기본값인 **Bilinear + Sharpening**이 1280x720 미만에서 화면을 실제로 선명하게 만듭니다.

**업데이트 후 더 나빠졌어요. 어떻게 되돌리나요?**
**App Settings → Updates → Undo Last Update**를 선택하면 **Keep This Update**를 선택하기
전까지는 이전 파일로 돌아갑니다. 앱이 아예 실행되지 않으면 홈브루 메뉴에서 별도 앱
**PKP2NX Rescue**를 여세요.

**독 모드에서 되나요? OLED 모델에서는요?**
독 모드: 됩니다. OLED: Switch V2와 칩과 메모리가
같아서 똑같이 실행될 것으로 보지만, 아직 시험해 보지 않았습니다. 저희는 Switch V1, V2,
Lite에서 테스트합니다.

**정품 펌웨어에서도 되나요?**
아니요. 게임이 서명되지 않은 NSP로 설치되므로 서명 패치가 있는 Atmosphère가
필요합니다.

**게임, 키, 덤프는 어디서 구하나요?**
여기서는 안 됩니다. 직접 소유한 게임의 덤프만, 본인 소유의 본체에서
사용하세요. 게임 파일, 키, 덤프를 달라는 요청은 닫힙니다.

**PKPal은 무엇이고, PKP2NX와 함께 쓸 수 있나요?**
PKPal은 같은 개발자가 만든 별도의 프로젝트로, Linux, Android, Windows,
macOS용입니다. 둘은 함께 쓸 수 있습니다. PKPal은 PKP2NX의 표준 세이브를
지원하며(먼저 세이브를 백업하세요), PKP1.4-pre1과 PKPal 1.0.0-pre1부터는 집
네트워크에서 Link Play로 서로 방문할 수 있습니다. 개발 버전으로 Switch V1과
Android 휴대폰 사이에서 양방향으로 테스트했습니다. 플레이하는 기기에 맞는 것
하나만 있으면 됩니다. PKPal이 무엇을 기반으로 하는지와 웹사이트:
[도움말 페이지의 PKPal](https://pkp2nx.com/help#faq-14-pkpal)(영어).

더 많은 답변: [FAQ](docs/faq.md)(영어)와 [웹사이트의 도움말](https://pkp2nx.com/help).

## 프로젝트 응원하기

PKP2NX가 잘 작동한다면 **이 프로젝트에 스타를 눌러 주시고**(이 페이지 오른쪽 위의 ☆ Star 버튼) Pokopia를 하는 친구에게도 알려 주세요. 무료이고, 다른 플레이어가 PKP2NX를 찾는 데 도움이 됩니다.

## 법적 고지

PKP2NX는 게임을 소유한 사람을 위한 것입니다. 사용하는 덤프는 본인이 소유한 게임에서 나온 것이어야 하고, 본체도 본인의 것이어야 합니다.

PKP2NX에는 게임 파일, 키, 인증서, Nintendo 코드가 전혀 들어 있지 않습니다.
키는 PC에 남아 타이틀을 패키징하는 데만 쓰입니다. 덤프로 만든 것(타이틀,
셰이더 팩, 동영상 팩)에는 게임 데이터가 들어 있으니 공유하지 마세요.

직접 여는 Cloud Islands 지원은 본인이 관리하는 하드웨어에서 하는 비공개 로컬
네트워크 플레이 전용입니다. Nintendo 공식 온라인 서비스에 접속하지 않으며
본체 밴을 우회하지도 않습니다. emuMMC에서는 Nintendo 서버를 계속 차단해
두세요(`127.0.0.1 *nintendo*`).

게임, 키, 덤프를 구하는 방법에 대한 질문은 닫힙니다.

PKP2NX는 독립 프로젝트입니다. Nintendo, Creatures Inc., GAME FREAK inc.,
The Pokémon Company와 제휴하거나 그들의 승인 또는 후원을 받지 않았습니다.
Nintendo Switch는 Nintendo의 상표입니다. Pokémon, Pokopia 및 기타 게임과 회사
이름은 각 소유자의 상표이며, 여기서는 PKP2NX가 어떤 게임과 함께 작동하는지
말하기 위해서만 사용합니다. 스크린샷은 오픈 소스 글꼴로 그린 PKP2NX 자체의
설정 화면이며, 게임 아트는 들어 있지 않습니다.

## 크레딧

PKP2NX의 바탕이 된 프로젝트는 [영어 README](README.md#credits)에 나와 있습니다.

## 라이선스

GPL-3.0-or-later. [LICENSE](LICENSE)를 참고하세요. 자세한 내용은 [영어 README](README.md#license)에 있습니다.
