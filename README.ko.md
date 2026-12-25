<!-- i18n source: 3ad0a0e883eeca9bff7334d652aeec227331785895409fccfb1410a126e381b8 -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/badge/release-latest-2ea44f)](../../releases/latest)
[![Downloads](https://img.shields.io/badge/downloads-all%20releases-blue)](../../releases)
[![Star this project](https://img.shields.io/badge/%E2%98%86-star%20this%20project-gold)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> 이 문서는 [영어 README](README.md) 중 플레이어를 위한 부분을 번역한 것입니다. 내용이 다르면 영어 원문이 기준입니다. 기술적인 부분(빌드, 모드, 기술 세부 사항, 크레딧, 라이선스)은 [영어 README](README.md)에만 있습니다.

PKP2NX는 직접 만든 게임 덤프로 **Pokopia**를 Switch 1에서 네이티브로
실행합니다. traumzip의 [Ounce2NX](https://github.com/traumzip/Ounce2NX)에서 시작했으며
Pokopia 전용(3.0.0과 2.0.1a)으로 만들어졌고, Switch 1 Link Play(`ldn_mitm`),
직접 여는 로컬 네트워크 Cloud Islands, 모드(3.0.0), 세이브 에디터, 본체에서 하는
업데이트를 추가합니다. 게임 내 이벤트도 작동하며, 게임 자체의 Settings 메뉴에 있는 시간 여행(3.0.0)으로
지난 이벤트에 갈 수도 있습니다. 게임을 소유하고 직접 덤프를 준비해야 하며,
게임 데이터는 포함되어 있지 않습니다.

**최신 릴리스: [PKP1.3.2](../../releases/latest)** ·
**웹사이트: [pkp2nx.com](https://pkp2nx.com/)** ·
**[버그 신고](../../issues)**

PKP2NX가 잘 작동한다면 **이 프로젝트에 스타를 눌러 주세요** (이 페이지 오른쪽
위의 ☆ Star 버튼). 무료이고, 다른 Pokopia 플레이어가 PKP2NX를 찾는 데
도움이 됩니다.


## 웹사이트

| 페이지 | 내용 |
|---|---|
| [설치 가이드](https://pkp2nx.com/install) | 단계별 설명과 모든 릴리스의 다운로드 목록 |
| [요구 사항](https://pkp2nx.com/requirements) | 본체와 PC에 필요한 것 |
| [기능](https://pkp2nx.com/features) | PKP2NX가 추가하는 것, 설정 앱 사진 포함 |
| [Pokopia 공략 가이드](https://pkp2nx.com/guide) | 무료 플레이어 가이드: 스킬, 서식지, 제작, 음식, 이벤트 |
| [도움말과 FAQ](https://pkp2nx.com/help) | 자주 묻는 질문과 문제에 대한 답 |
| [성능](https://pkp2nx.com/performance) | 모든 측정 결과, 그래프와 사용한 설정 포함 |
| [테스트](https://pkp2nx.com/testing) | 본체에서 반복할 수 있는 테스트와 신고 방법 |


<a id="whats-new-in-pkp131"></a>
## 커뮤니티

NX2NX1 Discord에 참여하세요: [discord.pkp2nx.com](https://discord.pkp2nx.com). NX2(Switch 2) 게임을 NX1(Switch 1)으로 이식하는 방법을 공부하고 연구하는 서버이며, 주로 이 프로젝트와 같은 Ounce2NX 포크를 위한 곳입니다. 버그 보고, 테스트 결과, 포크 소개를 환영합니다. 합법적으로 구한 본인의 게임 사본이 필요합니다. 게임 파일, 키, 덤프, 불법 복제 요청은 허용되지 않습니다.

### PKP2NX가 자라도록 도와주세요

- **Discord에 참여하세요**: 설치 도움, 새 버전 공지, 다른 플레이어와의 대화를 얻을 수 있습니다.
- **프로젝트에 별을 눌러 주세요**: GitHub에서 이 페이지 오른쪽 위의 ☆ Star 버튼을 누르면 됩니다.
- **친구에게 알려 주세요**: Switch 1로 Pokopia를 하는 친구에게 [pkp2nx.com](https://pkp2nx.com/)을 보내 주세요.
- **만든 것을 보여 주세요**: PKP2NX에서 돌아가는 섬의 스크린샷이나 영상을 Discord에 올려 주세요.
- **테스트 결과나 버그 신고를 보내 주세요** ([방법](https://pkp2nx.com/testing)). 신고 하나하나가 다음 버전을 더 좋게 만듭니다.

## PKP1.3.2의 새로운 점

PKP1.3.2은 Switch에서(PKP2NX 앱, **System → Updates**) 또는 데스크톱 앱으로 설치되며,
다시 빌드할 것이 없습니다. 아직 PKP1.2.3 이하를 쓰고 있다면, 세이브가 커질 수 있도록
먼저 데스크톱 앱으로 [PKP1.3 단계](#updating-to-pkp13)를 한 번 진행하세요.

- **커뮤니티 언어 팩**: RomFS 모드로 만든 팬 번역을 게임의 `langpack` 폴더에 복사할 수 있습니다.
  PKP2NX는 번역을 포함하지 않습니다. [docs/language-packs.md](docs/language-packs.md)를 참고하세요.
- **직접 가진 선물 파일로 Mystery Gift**(Online events를 켠 경우). PKP2NX에는 선물이 들어 있지 않습니다.
- **Copy to the console이 먼저 덤프를 확인하고**, 복사가 끝나지 않은 덤프는 거부합니다
  ([#2](../../issues/2)).
- **Testing 탭** ([#4](../../issues/4)): Learn all moves가 Jump, Dive, 음식 부스트도 해제합니다.
  새 항목 **Unlock emotes and photo styles**와 **Complete the catalog**(레시피, 도감, 서식지, 요리).
  먼저 세이브를 백업하세요.
- 두 앱 모두에 Discord 서버 **커뮤니티 링크**.

PKP2NX 개발자는 아직 이 중 어느 것도 본체에서 시험해 보지 않았습니다. 플레이어가 테스트합니다.
문제가 생기면 로그를 보내 주세요.

전체 목록(영어): [CHANGELOG.md](CHANGELOG.md#pkp132).

<a id="updating-to-pkp13"></a>
## PKP1.3으로 업데이트

PKP1.3에서는 세이브가 64 MiB에서 멈추지 않고 게임이 필요한 만큼 커질 수
있습니다. 세이브가 가득 차면 저장이 실패하던 원인이 이것이었습니다
([#5](../../issues/5)). 새 크기는 설치된 타이틀에 들어 있으므로 **타이틀을
한 번 다시 빌드하고 다시 설치하세요**. 세이브는 그대로 유지됩니다. 그래도
먼저 **JKSV**로 백업하세요.

| 사용 중인 것 | 할 일 |
|---|---|
| **데스크톱 앱 1.2.3 이상** (Windows, Linux, Mac) | 앱을 실행하고 업데이트를 수락합니다. **Games → Pokopia**(PKP1.4-pre2부터는 **Dump**)를 열고 **title**을 빌드한 다음(완료 안 됨으로 표시됨), **Copy the title only**를 누르고, Switch에서 NSP 설치 프로그램으로 `/switch/pkp2nx/install/Pokopia.nsp`를 설치합니다. |
| **1.2.3보다 오래된 데스크톱 앱** | [Releases](../../releases/latest)에서 앱을 내려받아 실행한 뒤 같은 단계를 따릅니다. |
| **Switch만 사용** (System → Updates) | 이 업데이트에는 PC가 필요하다고 표시됩니다. 데스크톱 앱 단계를 한 번만 하세요. 이후 업데이트는 다시 Switch에서 설치됩니다. |
| **명령줄** | `git pull`, `make game PROFILE=games/pokopia`, `sdftp.py push-settings`와 `push-game games/pokopia`를 실행한 뒤 타이틀을 설치합니다. |
| **PKP2NX가 처음인 경우** | 따로 할 일이 없습니다. [빠른 시작](#quick-start)이 수정이 들어간 타이틀을 빌드합니다. |


## PKP1.3의 새로운 점

- **세이브가 게임이 필요한 만큼 커질 수 있고**(위 참고), 불러오기와 저장 중에
  메모리를 덜 씁니다.
- 게임 자체 **Settings**의 **Testing 탭**은 그대로 있으며 **기본값은
  꺼짐**입니다. **Testing features**를 켜야 보입니다. Building time skip,
  Finish crafting now, Auto-stack, Weather, Text speed,
  Time of day, Faster walking, Complete item list, Learn all moves, Max
  friendship, Unlock emotes and photo styles, Complete the catalog, Longer days, Add an item. 사용하기 전에 JKSV로 백업하고,
  신고할 때 로그(`/switch/pkp2nx/games/pokopia/logs/last.log`)를 함께
  보내 주세요.
- **세이브 에디터:** 기술 휠과 리액션 휠, Dive와 음식 부스트, 도감 항목 개별
  해제.
- 수정: Text speed, Faster walking, Longer days가 이제 올바르게 빌드되고
  켜집니다. Mac의 ffmpeg 감지([#3](../../issues/3)). FTP 복사가 더 이상
  "File exists"에서 멈추지 않습니다.

전체 목록(영어): [CHANGELOG.md](CHANGELOG.md#pkp13).


### 필요한 것

- Atmosphère, 서명 패치, NSP 설치 프로그램이 있는 Switch 1
- 펌웨어: PKP2NX는 22.5.0에서 테스트했습니다. 19.0.1로 시험해 본 한 대에서는
  게임이 시작되지 않았습니다
- 직접 만든 게임 덤프: `exefs`와 `romfs` 폴더, 또는 `.nup` 파일. 가능하면
  3.0.0 버전을 사용하세요. 2.0.1a에서는 모드, 게임 Settings의 추가 탭, 본체에서
  하는 업데이트를 쓸 수 없습니다
- 본체의 키(`prod.keys`)
- PC: Windows x64(대안은 WSL2의 Linux), Linux, 또는 Apple 실리콘 Mac
- SD 카드에 파일을 복사할 방법: Switch의 FTP 앱, USB, 또는 카드 리더기
- ffmpeg: 앱이 Pokopia의 동영상을 줄이는 데 쓰는 무료 프로그램입니다.
  [동영상 가이드](docs/movies.md)를 보세요(약 5분). Windows에서는 PKP1.2.2
  이상에 ffmpeg가 들어 있으니 건너뛰세요.


<a id="quick-start"></a>
### 빠른 시작

1. [Releases](../../releases/latest) 또는
   [설치 가이드](https://pkp2nx.com/install)에서 데스크톱 앱을 내려받습니다:
   `PKP2NX-windows-x86_64.zip`(Windows), `PKP2NX-x86_64.AppImage`(Linux),
   `PKP2NX-macos-arm64.zip`(Apple 실리콘 Mac). 실행합니다(시스템별 참고
   사항은 아래에 있습니다).
2. **Setup**에서 키 파일을 고릅니다.
3. **Console**에서 SD 카드에 접근하는 방법(FTP, USB, SD 카드 폴더)을 고르고
   연결을 테스트합니다.
4. **Games**(PKP1.4-pre2부터는 **Dump**)에서 게임을 열고 단계를 따릅니다. 덤프를 고르고, 타이틀을
   빌드하고, 셰이더 팩과 동영상 팩을 빌드한 뒤 모두 본체로 복사합니다.
   동영상 팩에는 ffmpeg가 필요합니다. [**동영상 가이드**](docs/movies.md)에
   얻는 방법이 있습니다(Windows에서는 PKP1.2.2 이상에 들어 있음).
5. Switch에서 NSP 설치 프로그램으로 `/switch/pkp2nx/install/<Name>.nsp`를
   설치합니다(PKP1.2 이전에 만든 환경에서는 폴더 이름이 바뀔 때까지
   `/switch/ounce2nx/install/`). 그런 다음 HOME 메뉴에서 게임을 실행합니다.

각 게임의 설정은 홈브루 메뉴의 **PKP2NX** 앱에 있습니다. PKP1.2부터는 같은
앱이 이후 업데이트도 설치합니다(**System → Updates**). 커스텀 펌웨어가
처음이라면 먼저 **[초보자 설정 가이드](docs/setup-guide.md)**(영어)를
읽어 보세요. 에뮬레이터, PC 버전, 다른 본체에서 세이브를 옮기려면:
**[Moving your save](docs/save-transfer.md)**. 파일을 직접 복사하려면:
[docs/usage.md](docs/usage.md#copying-by-hand).
커뮤니티 언어 팩(팬 번역, PKP2NX에서 테스트하지 않음, 포함되지 않음):
[docs/language-packs.md](docs/language-packs.md) (영어).

<details>
<summary><strong>Windows 참고 사항</strong></summary>

1. [Releases](../../releases)에서 `PKP2NX-windows-x86_64.zip`을 내려받아
   ASCII 문자만 있는 간단한 경로에 압축을 풉니다(예: `C:\PKP2NX`. 경로에
   공백이나 한글 같은 문자를 넣지 마세요).
2. `bin\pkp2nx-gui.exe`를 실행합니다. Windows Defender SmartScreen이 서명되지
   않은 앱이라고 경고하면 **추가 정보** -> **실행**을 클릭합니다.
3. **Console**에서 **FTP**, **USB (MTP)**, 또는 **SD 카드 폴더**를 사용합니다.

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
   풉니다(`PKP2NX.app`이 `~/Downloads` 또는 `/Applications`에 생깁니다).
2. 앱에 애드혹 서명만 있으므로, 처음 열기 전에 터미널에서 macOS 격리 표시를
   한 번 지웁니다:

   ```bash
   xattr -cr ~/Downloads/PKP2NX.app
   ```

   *(`PKP2NX.app`을 `/Applications`로 옮겼다면 대신
   `xattr -cr /Applications/PKP2NX.app`을 실행하세요.)*
3. `PKP2NX.app`을 엽니다. **Console**에서 **FTP** 또는 **SD 카드 폴더**를
   사용합니다(macOS에는 USB 복사용 MTP 드라이버가 기본으로 없습니다).

</details>


## FAQ

**PKP2NX는 어떻게 업데이트하나요?**
홈브루 메뉴에서 PKP2NX 앱을 열고 **System → Updates**로 갑니다. 서명된
업데이트를 PC 없이 설치합니다. PKP1.1에서 올라오는 경우 먼저 데스크톱 앱으로
PKP1.2를 한 번 설치하세요. **PKP1.3은 예외입니다.** 타이틀을 다시 빌드하려면
데스크톱 앱이 한 번 필요합니다([PKP1.3으로 업데이트](#updating-to-pkp13)).

**PKP1.3을 위해 해야 할 일이 있나요?**
네, 한 번만. 데스크톱 앱으로 타이틀을 다시 빌드하고 다시 설치하면 세이브가
64 MiB를 넘을 수 있습니다. 세이브는 유지됩니다. 환경별 단계:
[PKP1.3으로 업데이트](#updating-to-pkp13).

**"not enough free storage space"라며 저장에 실패했어요.**
PKP1.3이 없애는 64 MiB 제한 때문입니다([#5](../../issues/5)). JKSV로 백업한
뒤, 위와 같이 업데이트하고 타이틀을 다시 빌드하세요.

**업데이트 후 더 나빠졌어요. 어떻게 되돌리나요?**
**System → Updates → Undo last update**를 누르면 **Keep this update**를
누르기 전까지는 이전 파일로 돌아갑니다. 설정 앱이 아예 실행되지 않으면 홈브루
메뉴에서 별도 앱 **PKP2NX Rescue**를 여세요.

**게임이 검은 화면이 되고 HOME 메뉴로 돌아가요.**
PKP1.2.1부터는 SD 카드에 게임 파일이 빠져 있으면 Switch가 알려 줍니다.
데스크톱 앱에서 **Copy to the console**을 다시 실행하세요. 화면이 그냥 계속
검다면 본체에 아직 셰이더 팩이 없는 것입니다. 빌드해서 복사하세요.

**게임 시계나 이벤트가 몇 시간 어긋나서 시작돼요.**
Mods 메뉴 Time 탭의 **Time zone** 줄을 본체의 시간대로 맞추세요(PKP1.2
이상, 게임 버전 3.0.0).

**독 모드에서 되나요? OLED 모델에서는요?**
둘 다 테스트하지 않았습니다. Switch V1과 Switch Lite의 휴대 모드에서
테스트했습니다.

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
