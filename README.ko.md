<!-- i18n source: 4926f71548599d68cd2e4ced3a2234158ed75f6d11dffab963053f8171b04530 -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/badge/release-latest-2ea44f)](../../releases/latest)
[![Downloads](https://img.shields.io/badge/downloads-all%20releases-blue)](../../releases)
[![Star this project](https://img.shields.io/badge/%E2%98%86-star%20this%20project-gold)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> 이 문서는 [영어 README](README.md) 중 플레이어를 위한 부분을 번역한 것입니다. 내용이 다르면 영어 원문이 기준입니다. 기술적인 부분(빌드, 모드, 기술 세부 사항, 크레딧, 라이선스)은 [영어 README](README.md)에만 있습니다.

PKP2NX는 직접 만든 게임 덤프로 **Pokopia**를 Switch 1에서 네이티브로 실행합니다.
Pokopia 전용(게임 버전 3.0.0과 2.0.1a)으로 만들어졌으며, 집 Wi-Fi에서 하는 Link Play,
직접 여는 Cloud Islands, 모드, 세이브 백업, 세이브 에디터, 본체에서 바로 하는 업데이트를
추가합니다. 게임을 소유하고 직접 덤프를 준비해야 합니다. 게임 데이터는 포함되어 있지
않습니다.

PKP2NX는 traumzip의 [Ounce2NX](https://github.com/traumzip/Ounce2NX)에서 시작했으며,
이후 자체 코드로 다시 작성되었습니다.

<p align="center">
  <img alt="PKPal2NX 로고" src="docs/img/logo.png" width="640">
</p>

**최신 릴리스: [PKP1.5](../../releases/latest)** ·
**웹사이트: [pkp2nx.com](https://pkp2nx.com/)** ·
**[버그 신고](../../issues)**

PKP2NX가 잘 작동한다면 **이 프로젝트에 스타를 눌러 주세요** (이 페이지 오른쪽
위의 ☆ Star 버튼). 무료이고, 다른 Pokopia 플레이어가 PKP2NX를 찾는 데
도움이 됩니다.

## 앱 소개

PKP2NX에는 앱이 세 가지 있습니다. 플레이하려면 처음 두 개가 필요합니다. 휴대전화 앱은 선택 사항입니다.

| 앱 | 실행되는 곳 | 하는 일 |
|---|---|---|
| **데스크톱 앱** | Windows, Mac 또는 Linux | 여러분의 덤프로 Pokopia를 준비하고, 셰이더 팩을 만들고, 모든 것을 Switch로 복사합니다. 세이브 백업의 사본을 컴퓨터에 보관할 수도 있습니다. **여기서 시작하세요.** |
| **PKP2NX 앱** | 여러분의 Switch | 게임 타이틀을 설치하고, 그래픽 설정을 바꾸고, 세이브를 백업하고 편집하며, Link Play와 Cloud Islands를 설정하고, 업데이트를 받습니다. |
| **[휴대전화 앱(베타)](docs/phone-app.md)** | Android | 셰이더 팩을 휴대전화에서 만들어, 가장 오래 걸리는 단계를 컴퓨터가 하지 않아도 됩니다. 게임 타이틀을 만들려면 컴퓨터가 한 번은 필요합니다. |

모드와 치트는 이 앱들이 아니라 게임 안의 **Settings** 메뉴에 있습니다.

더 보기(영어): [데스크톱 앱](docs/gui.md) · [Switch 설정](docs/settings.md) · [휴대전화 앱](docs/phone-app.md)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/switch-home-dark.png">
  <img alt="Switch의 PKP2NX 앱. Graphics Settings, Saves, Extras, Something Wrong, App Settings 타일이 있음" src="docs/img/switch-home.png">
</picture>

## 웹사이트

| 페이지 | 내용 |
|---|---|
| [설치 가이드](https://pkp2nx.com/install) | 단계별 설명과 모든 릴리스의 다운로드 목록 |
| [요구 사항](https://pkp2nx.com/requirements) | 본체와 PC에 필요한 것 |
| [기능](https://pkp2nx.com/features) | PKP2NX가 추가하는 것, 두 앱의 사진 포함 |
| [Pokopia 공략 가이드](https://pkp2nx.com/guide) | 무료 플레이어 가이드: 스킬, 서식지, 제작, 음식, 이벤트 |
| [도움말과 FAQ](https://pkp2nx.com/help) | 자주 묻는 질문과 문제에 대한 답 |
| [성능](https://pkp2nx.com/performance) | 모든 측정 결과, 그래프와 사용한 설정 포함 |
| [테스트](https://pkp2nx.com/testing) | 본체에서 반복할 수 있는 테스트와 신고 방법 |

## 커뮤니티

NX2NX1 Discord에 참여하세요: [discord.pkp2nx.com](https://discord.pkp2nx.com). NX2(Switch 2) 게임을 NX1(Switch 1)으로 이식하는 방법을 공부하고 연구하는 서버이며, 주로 이 프로젝트와 같은 Ounce2NX 포크를 위한 곳입니다. 버그 보고, 테스트 결과, 포크 소개를 환영합니다. 합법적으로 구한 본인의 게임 사본이 필요합니다. 게임 파일, 키, 덤프, 불법 복제 요청은 허용되지 않습니다.

### PKP2NX가 자라도록 도와주세요

- **Discord에 참여하세요**: 설치 도움, 새 버전 공지, 다른 플레이어와의 대화를 얻을 수 있습니다.
- **프로젝트에 별을 눌러 주세요**: GitHub에서 이 페이지 오른쪽 위의 ☆ Star 버튼을 누르면 됩니다.
- **친구에게 알려 주세요**: Switch 1로 Pokopia를 하는 친구에게 [pkp2nx.com](https://pkp2nx.com/)을 보내 주세요.
- **만든 것을 보여 주세요**: PKP2NX에서 돌아가는 섬의 스크린샷이나 영상을 Discord에 올려 주세요.
- **테스트 결과나 버그 신고를 보내 주세요** ([방법](https://pkp2nx.com/testing)). 신고 하나하나가 다음 버전을 더 좋게 만듭니다.

## PKP1.5의 새로운 점

- **훨씬 작아진 셰이더 팩:** 크기는 약 4분의 1이며 모든 셰이더가 그대로 들어 있습니다. 전체 팩이 4.15 GB에서 0.97 GB로 줄었습니다. 새 팩은 처음부터 작게 만들어집니다. 이전 팩이 있으면 다음에 Switch로 복사할 때 데스크톱 앱이 작게 만듭니다. [자세히(영어)](docs/faq.md#can-the-shader-pack-be-smaller).
- **Lighter Shaders(가벼운 셰이더) 강화:** 조명과 최종 화면 처리에서 그래픽 칩의 부담이 줄었습니다. 새 플레이어는 처음부터 켜져 있습니다. 이미 플레이 중이라면 설정이 그대로 유지됩니다. [기능과 이유(영어)](docs/settings.md#lighter-shaders).
- **Vanilla Mode(원본 모드):** 모드, 치트, 추가 탭 없이 Pokopia를 원래 그대로 플레이하세요. **Extras**에서 켜거나, 데스크톱 앱의 **Settings → Open Setup**에서 켭니다.
- **Android 휴대전화로 셰이더 팩 만들기(베타):** 오래 걸리는 단계를 위한 컴퓨터가 없나요? 새 PKP2NX 휴대전화 앱이 여러분의 덤프로 팩을 만듭니다. 인터넷에 접속하지 않으며 본체 키를 요구하지 않습니다. 게임 타이틀(NSP)을 만들려면 컴퓨터가 한 번은 필요합니다. [사용 방법(영어)](docs/phone-app.md).
- **2027년 말까지의 이벤트:** 게임 자체 달력의 이벤트 다섯 개가 **Time** 탭에 추가되었습니다. 1월의 Hide-and-Sneak Contest가 가장 먼저 열립니다.
- **Windows에서 더 안전한 업데이트:** 백신 프로그램이 파일을 붙잡고 있어도 앱이 더 이상 중간에 멈추지 않습니다.
- **작은 수정:** Switch가 아무것도 받지 않을 때 USB 복사가 더 빨리 알려 주고, 게임 버전 2.0.1a로 복사할 때 더 이상 멈추지 않으며, 8 GB 본체에서 Extra Memory가 더 안전합니다.

### 사용해 볼 새 모드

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

<details>
<summary><b>PKP1.4.1~PKP1.4.4의 새로운 기능</b></summary>

#### PKP1.4.4

- **Windows에서 데스크톱 앱 업데이트**: **Update Now** 버튼이 이 버전부터 작동합니다. 지금 쓰는 앱에서는 아직 쓸 수 없으니 [새 앱을 한 번 더 내려받으세요](#updating-to-pkp144).
- **Switch에서 Frame Generation 파일 만들기**: 이제 컴퓨터 앱 없이 PKP2NX 앱에서도 만들 수 있습니다. 직접 구입한 Lossless Scaling의 Lossless.dll은 여전히 필요합니다. [방법(영어)](docs/settings.md#experimental-frame-generation-lsfg).
- **앱을 닫을 때의 오류**: HOME 메뉴의 전용 아이콘으로 PKP2NX 앱을 열었을 때, 닫으면 가끔 오류가 나타났습니다. 이제 수정되었습니다.
- **USB 마우스 조준**: 표시된 블록이 커서와 떨어져 있었습니다. 이제 커서 바로 아래에 있어야 합니다.

#### PKP1.4.3

- **버튼 하나로 Link Play 준비**: Switch에서 PKP2NX 앱을 열고 **Extras → Link Play Support**로 가서 **Install**(설치)을 선택한 뒤 콘솔을 다시 시작하세요. Link Play에 필요한 프로그램인 spacemeowx2의 **ldn_mitm**이 이제 PKP2NX에 들어 있습니다.
- **쉬운 Cloud Islands 설정**: 직접 운영하는 섬 서버가 있다면 **Extras → Cloud Islands → Your Island Server**로 가서 **Find It for Me**(자동으로 찾기)를 선택하세요. 파일을 복사하거나 다시 시작할 필요가 없습니다.
- **낮은 3D Resolution(3D 해상도)에서 더 선명한 화면**: 게임을 1280x720보다 작게 그릴 때도 땅과 벽의 세부 묘사가 더 많이 유지됩니다.
- **새 플레이어는 모든 모드가 꺼진 상태로 시작**: 게임의 **Settings → Mods**에서 원하는 모드를 고르세요. 이미 플레이하고 있다면 모드 설정은 그대로입니다.
- **이제 작동하는 Box Tabs**: 보관 상자에 페이지를 더해 주는 모드입니다. 전에는 한 번도 켜지지 않았습니다.

#### PKP1.4.1

- **더 부드러운 Frame Generation(프레임 생성)**: 이제 추가된 프레임이 거의 모두 화면에 표시됩니다.
  Switch V1에서 한 저희 테스트에서는 이전에 절반이 사라졌습니다. 이 기능은 아직 실험적이며
  기본값은 꺼짐입니다.
- **더 나은 업스케일링(Upscaling)**: 새로운 선택 항목 두 개로 낮은 **3D Resolution**(3D 해상도)이
  더 선명해 보입니다. 윤곽이 가장 또렷한 **SGSR 1**과 **Catmull-Rom**입니다. **Bilinear +
  Sharpening**은 이제 실제로 화면을 선명하게 합니다.
  [속도와 사용 방법](docs/settings.md#upscaling)(영어).
- **완전한 세이브 편집기**: **PokoHexNX**(Beta)가 이제 **Extras**와 **Saves**에 있습니다. 가방, 주민,
  기술, 업그레이드, 컬렉션을 바꿀 수 있고 모든 변경은 되돌릴 수 있습니다. 먼저 세이브를
  백업하며, 변경한 내용을 게임에 대신 넣어 줄 수도 있습니다.
- **더 알기 쉬운 이름**: **Picture**는 이제 **Graphics Settings**, **This App**은 **App Settings**,
  **Steady Speed**는 **Prioritize Performance**, **Always Sharp**는 **Prioritize Graphics**입니다.
- **USB 마우스(실험적)**: 콘솔이 독에 있을 때 USB 마우스를 게임의 포인터로 사용할 수 있습니다. 먼저 양쪽 Joy-Con을 콘솔에서 분리하세요.
- **Custom 선택 유지**: **Custom**을 선택한 뒤 앱이 더 이상 다른 선택 항목을 표시하지 않습니다.
- **게임 버그 세 개 수정**: 눈송이 파티의 요리 냄비에서 바로 요리할 수 있고, 덩쿠림보 박사의 액세서리를 다시 벗길 수 있으며, 100,000점 사진
  챌린지가 영어에서 올바른 숫자를 표시합니다.

</details>

<details>
<summary><b>PKP1.4의 새로운 점</b></summary>

- **Pokopia를 위해 다시 작성**: Ounce2NX에서 시작한 코드가 이제 이 게임 하나만을 위해 만든
  자체 코드가 되었습니다. 그 과정에서 숨어 있던 버그도 많이 고쳤습니다.
- **새로운 모습**: 두 앱 모두 디자인이 새로워졌고 라이트 모드와 다크 모드를 지원합니다.
  데스크톱 앱의 첫 페이지에는 항상 다음에 할 일이 표시됩니다.
- **세이브 페이지**: 다른 앱 없이 Switch에서 세이브를 백업하고, 복원하고, 삭제할 수 있습니다.
- **내장 설치 기능**: 데스크톱 앱으로 만든 타이틀을 PKP2NX 앱이 설치하므로, 별도의 설치
  프로그램이 더 이상 필요하지 않습니다.
- **네 번째 CPU 코어 공유(선택 사항)**: 저희 Switch Lite와 Switch V1에서 초당 프레임 수가 약 5%
  늘었습니다. 두 대 모두 CPU 1224 MHz, GPU 845 MHz로 오버클럭한 상태입니다. 기본값은 꺼짐입니다.
- **Lighter Shaders(가벼운 셰이더, 선택 사항)**: 그림자를 껐을 때 그래픽 칩이 할 일을 줄입니다.
  기본값은 꺼짐입니다. [하는 일과 이유](docs/settings.md#lighter-shaders)(영어).
- **더 빠른 시작과 더 빠른 셰이더 빌드**: Switch Lite 한 대에서 타이틀 화면까지 걸리는 시간이
  112초에서 약 74초로 줄었습니다. 소형 Windows 노트북에서는 셰이더 빌드 시간이 약 40%
  줄었습니다.
- **로딩 화면과 타이틀 화면 건너뛰기**: 시작할 때 보여 줄 그림을 고르거나, 세이브로 바로
  들어갈 수 있습니다.

</details>

모든 변경 사항, 수정, 알려진 문제는 [변경 기록](CHANGELOG.md#pkp15)(영어)에 있습니다.

### PKP1.5의 알려진 문제

- **Windows에서 PKP1.4.4로부터 업데이트:** PKP1.4.4에는 아직 이전 업데이트 프로그램이 있습니다. "the app did not close"라고 나오면 **Update Now**를 다시 선택하세요. 백신 프로그램이 파일을 붙잡고 있으면 업데이트가 중간에 멈출 수 있습니다. 그럴 때는 [새 앱을 다운로드](../../releases/latest)해 앱 폴더에 덮어써서 압축을 푸세요.
- **작아진 셰이더 팩:** Switch에는 다음 업데이트까지 큰 팩이 남아 있을 수 있습니다. **PKP2NX Rescue**가 PKP1.5 이전 버전을 되돌릴 수 있는 동안에는 그 버전에 큰 팩이 필요합니다.
- **새 모드:** 새로 나온 기능이므로 먼저 세이브를 백업하세요. 작동하지 않는 것이 있으면 알려 주세요.
- **게임 버전 3.0.1:** 아직 지원하지 않습니다. 지금은 3.0.0을 유지하세요.

### 작업 중

- **게임 버전 3.0.1:** PKP2NX가 이 버전을 지원하도록 준비하고 있습니다.
- **성능:** 북적이는 마을에서 프레임 속도를 높이기 위해 작업하고 있습니다.

출시 전에 계획이 바뀔 수 있습니다.

<a id="updating-to-pkp15"></a><a id="updating-to-pkp144"></a><a id="updating-to-pkp143"></a><a id="updating-to-pkp142"></a><a id="updating-to-pkp141"></a>
## PKP1.5로 업데이트

세이브, 설정, 셰이더는 그대로 유지됩니다. 먼저 세이브를 백업하세요. PKP2NX 앱에서 **Saves → Back Up Now**로 이동합니다.

| 사용 중인 것 | 할 일 |
|---|---|
| **PKP1.4.4** | Switch에서 PKP2NX 앱을 열고 **App Settings → Updates → Check for Update**로 이동하세요. 업데이트가 꺼져 있으면 먼저 **Turn Updates On / Off**를 선택하세요. 업데이트 후 앱을 한 번 여세요. 컴퓨터에서는 데스크톱 앱을 열고 업데이트를 수락하세요. |
| **PKP1.4.1~PKP1.4.3** | 같은 방법입니다. **Windows에서는 [릴리스 페이지](../../releases)에서 새 데스크톱 앱을 다운로드**해 새 폴더에 압축을 푸세요. **Update Now** 버튼은 Windows에서 PKP1.4.4부터 작동합니다. |
| **PKP1.4** | Switch에서 PKP2NX 앱을 열고 **This App → Updates**로 갑니다. 업데이트가 꺼져 있으면 먼저 **Turn Updates On / Off**를 선택합니다. 그런 다음 **Check for Update**를 선택합니다. Mac과 Linux에서는 데스크톱 앱을 열고 업데이트를 수락합니다. **Windows에서는 새 데스크톱 앱을** [릴리스 페이지](../../releases)에서 내려받아 새 폴더에 압축을 푸세요. **Update Now** 버튼은 PKP1.4.4부터 Windows에서 작동합니다. |
| **PKP1.3~PKP1.3.2** | Switch에서 PKP2NX 앱을 열고 **System → Updates**로 갑니다. 업데이트가 꺼져 있으면 먼저 **Turn Updates On / Off**를 선택합니다. 그런 다음 **Check for Update**를 선택합니다. Mac과 Linux에서는 데스크톱 앱을 열고 업데이트를 수락합니다. **Windows에서는 새 데스크톱 앱을** [릴리스 페이지](../../releases)에서 내려받아 새 폴더에 압축을 푸세요. **Update Now** 버튼은 PKP1.4.4부터 Windows에서 작동합니다. |
| **PKP1.3~PKP1.3.2이고 Link Play를 사용** | 위 단계를 먼저 하세요. 그런 다음 데스크톱 앱에서 **Prepare Pokopia**와 **Copy and Install**을 선택합니다. Switch에서 PKP2NX 앱을 열고 **Install**을 선택합니다. 함께 플레이하는 모든 본체에서 하세요. 이전 타이틀이 설치된 본체에서는 새 타이틀이 설치된 본체가 보이지 않습니다. |
| **PKP1.2.3 이하** | <a id="updating-to-pkp13"></a>먼저 [PKP1.3 단계](https://pkp2nx.com/install#update-13)를 한 번 진행하세요. 세이브가 64 MiB를 넘을 수 있도록 타이틀을 다시 빌드하는 단계입니다. |
| **게임 버전 2.0.1a** | 데스크톱 앱을 업데이트한 다음 게임을 본체에 다시 복사합니다. 본체에서 하는 업데이트에는 게임 버전 3.0.0이 필요합니다. |
| **업데이트 후, 더 작은 팩을 쓰려면** | Switch에서 게임을 한 번 시작하세요. 그런 다음 데스크톱 앱에서 **Copy and Install**을 선택하세요. |
| **업데이트 후, Lighter Shaders를 모두 쓰려면** | 데스크톱 앱에서 **See Every Step → Shader Pack → Build Again**을 선택한 다음 **Copy and Install**을 선택하세요. PKP1.4 이상에서 만든 팩은 몇 분이면 되고, 더 오래된 팩은 더 오래 걸립니다. |
| **PKP2NX가 처음인 경우** | [빠른 시작](#quick-start)부터 시작하세요. |

앱에서 이 페이지의 이름은 PKP1.4.1부터 **App Settings**이고, PKP1.4에서는 **This App**, 그
이전에는 **System**입니다.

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
   `PKP2NX-macos-arm64.zip`(Apple 실리콘 Mac). 시스템별 참고 사항은 아래에 있습니다.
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

<details>
<summary><strong>Windows 참고 사항</strong></summary>

1. [Releases](../../releases)에서 `PKP2NX-windows-x86_64.zip`을 내려받아
   ASCII 문자만 있는 간단한 경로에 압축을 풉니다(예: `C:\PKP2NX`. 경로에
   공백이나 한글 같은 문자를 넣지 마세요).
2. `bin\pkp2nx-gui.exe`를 실행합니다. Windows Defender SmartScreen이 서명되지
   않은 앱이라고 경고하면 **추가 정보** -> **실행**을 클릭합니다.
3. **Connection**에서 **Wi-Fi (FTP)**, **USB Cable**(USB 케이블), 또는
   **SD Card Folder**(SD 카드 폴더)를 사용합니다.

</details>

<details>
<summary><strong>WSL2를 통한 Windows(대안)</strong></summary>

Windows 앱에 문제가 있으면 Ubuntu가 설치된 WSL2에서 Linux AppImage를
실행하세요.

- 창을 띄우려면 OpenGL 드라이버가 필요합니다:
  `sudo apt install libgl1-mesa-dri`
- 파일 선택 창에는 zenity가 필요합니다: `sudo apt install zenity`. 없으면
  경로를 직접 입력합니다. `D:\switch\prod.keys` 같은 Windows 경로도 됩니다.
- 동영상 재인코딩에는 ffmpeg가 필요합니다: `sudo apt install ffmpeg` ([동영상 가이드](docs/movies.md))
- WSL2는 PC 메모리의 절반을 받습니다. 셰이더 팩 빌드 중 메모리가 부족하면
  WSL 설정에서 WSL2에 메모리를 더 주고 `wsl --shutdown`으로 다시 시작합니다.
- 덤프는 Linux 파일 시스템(예: 홈 폴더)에 두세요. `/mnt/c`에서 읽으면
  느립니다.
- USB 복사는 Linux에서 테스트했고 WSL2에서는 하지 않았습니다.

</details>

<details>
<summary><strong>Linux 참고 사항</strong></summary>

AppImage를 한 번 실행 가능하게 만든 다음 실행합니다:

```bash
chmod +x PKP2NX-x86_64.AppImage
./PKP2NX-x86_64.AppImage
```

</details>

<details>
<summary><strong>macOS(Apple 실리콘) 참고 사항</strong></summary>

> macOS 13 이상의 Apple 실리콘 Mac(arm64)이 필요합니다. GitHub에 남는 Mac
> 빌드 머신이 없으면 Mac 다운로드가 Windows와 Linux 파일보다 조금 늦게 올라올
> 수 있습니다. 실제 Mac에서 써 본 보고는 아직 없습니다. 보고를 환영합니다.

1. [Releases](../../releases)에서 `PKP2NX-macos-arm64.zip`을 내려받아 압축을
   풉니다(`PKP2NX.app`을 `~/Downloads` 또는 `/Applications`에 넣으세요).
2. 앱에 애드혹 서명만 있으므로, 처음 열기 전에 터미널에서 macOS 격리 표시를
   한 번 지웁니다:

   ```bash
   xattr -cr ~/Downloads/PKP2NX.app
   ```

   *(`PKP2NX.app`을 `/Applications`로 옮겼다면 대신
   `xattr -cr /Applications/PKP2NX.app`을 실행하세요.)*
3. `PKP2NX.app`을 엽니다. **Connection**에서 **Wi-Fi (FTP)** 또는 **SD Card Folder**(SD 카드 폴더)를
   사용합니다(macOS에는 USB 복사용 MTP 드라이버가 기본으로 없습니다).

</details>

## FAQ

**PKP2NX는 어떻게 업데이트하나요?**
홈브루 메뉴에서 PKP2NX 앱을 열고 **App Settings → Updates**(PKP1.4에서는 **This App**, 그
이전에는 **System**)로 갑니다. 서명된 업데이트를 PC 없이 설치합니다. PKP1.2.3 이하에서
올라오는 경우 데스크톱 앱이 한 번 필요합니다.
[PKP1.5로 업데이트](#updating-to-pkp15)를 보세요.

<a id="rebuild-141"></a>**PKP1.5를 위해 셰이더 팩을 다시 만들어야 하나요?**
아니요. 하지만 **Lighter Shaders**를 모두 쓰려면 새 셰이더를 한 번 추가하세요. 데스크톱 앱에서 **See Every Step → Shader Pack**을 열고 **Build Again**(다시 만들기)을 선택한 다음, 첫 페이지로 돌아가 **Copy and Install**을 선택하세요. 팩이 PKP1.4 이상에서 만든 것이면 몇 분이면 됩니다. 더 오래된 팩은 더 걸립니다. PKP1.4.1 이전에 마지막으로 만들었다면 **SGSR 1**과 **Catmull-Rom**도 추가되고, 기본값인 **Bilinear + Sharpening**이 1280x720 미만에서 화면을 실제로 선명하게 만듭니다.

**"not enough free storage space"라며 저장에 실패했어요.**
PKP1.3 이전에 있던 64 MiB 제한 때문입니다([#5](../../issues/5)). JKSV로 백업한 뒤
[PKP1.3 단계](https://pkp2nx.com/install#update-13)를 따르세요.

**업데이트 후 더 나빠졌어요. 어떻게 되돌리나요?**
**App Settings → Updates → Undo Last Update**를 선택하면 **Keep This Update**를 선택하기
전까지는 이전 파일로 돌아갑니다. 앱이 아예 실행되지 않으면 홈브루 메뉴에서 별도 앱
**PKP2NX Rescue**를 여세요.

**게임이 검은 화면이 되고 HOME 메뉴로 돌아가요.**
SD 카드에 게임 파일이 빠져 있으면 Switch가 알려 줍니다. 데스크톱 앱에서
**Copy and Install**을 다시 선택하세요. 화면이 그냥 계속 검다면 본체에 아직 셰이더 팩이
없는 것입니다. **Prepare Pokopia**를 선택한 다음 다시 복사하세요.

**게임 시계나 이벤트가 몇 시간 어긋나서 시작돼요.**
Mods 메뉴 Time 탭의 **Time zone** 줄을 본체의 시간대로 맞추세요(게임 버전 3.0.0).

**독 모드에서 되나요? OLED 모델에서는요?**
독 모드: 됩니다. OLED: Switch V2와 칩과 메모리가
같아서 똑같이 실행될 것으로 보지만, 아직 시험해 보지 않았습니다. 저희는 Switch V1, V2,
Lite에서 테스트합니다.

**정품 펌웨어에서도 되나요?**
아니요. 게임이 서명되지 않은 NSP로 설치되므로 서명 패치가 있는 Atmosphère가
필요합니다.

**왜 본체의 키가 필요한가요?**
PC에서 타이틀(NSP)을 패키징할 때만 씁니다. 키는 절대 공유하지 마세요.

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

더 많은 답변: [웹사이트의 도움말과 FAQ](https://pkp2nx.com/help)와
[docs/faq.md](docs/faq.md)(영어).

## 법적 고지

직접 소유한 게임의 덤프만, 본인 소유의 본체에서 사용하세요.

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
