<!-- i18n source: 4926f71548599d68cd2e4ced3a2234158ed75f6d11dffab963053f8171b04530 -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/badge/release-latest-2ea44f)](../../releases/latest)
[![Downloads](https://img.shields.io/badge/downloads-all%20releases-blue)](../../releases)
[![Star this project](https://img.shields.io/badge/%E2%98%86-star%20this%20project-gold)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> Esta é uma tradução das partes do [README em inglês](README.md) voltadas para jogadores. Se algo for diferente, vale o texto em inglês. As partes técnicas (compilar, mods, detalhes técnicos, créditos, licença) estão só no [README em inglês](README.md).

O PKP2NX roda **Pokopia** de forma nativa no Switch 1, a partir do seu próprio
dump do jogo. É feito só para o Pokopia (versões 3.0.0 e 2.0.1a do jogo). Ele
adiciona Link Play no Wi-Fi de casa, Cloud Islands hospedadas por você, mods,
backups de saves, um editor de saves e atualizações direto no console. Você
precisa ter o jogo e fornecer seu próprio dump. Nenhum dado do jogo está incluído.

O PKP2NX nasceu a partir do [Ounce2NX](https://github.com/traumzip/Ounce2NX), de
traumzip, e desde então foi reescrito com código próprio.

<p align="center">
  <img alt="Logo do PKPal2NX" src="docs/img/logo.png" width="640">
</p>

**Versão mais recente: [PKP1.5](../../releases/latest)** ·
**Site: [pkp2nx.com](https://pkp2nx.com/)** ·
**[Relatar um bug](../../issues)**

Se o PKP2NX funciona para você, **dê uma estrela ao projeto** (o botão ☆ Star
no canto superior direito desta página). É grátis e ajuda outros jogadores de
Pokopia a encontrar o PKP2NX.

## Os apps

O PKP2NX tem três apps. Para jogar, você precisa dos dois primeiros. O app para celular é opcional.

| App | Onde funciona | Para que serve |
|---|---|---|
| **App de desktop** | Windows, Mac ou Linux | Prepara o Pokopia a partir do seu próprio dump, gera o pacote de shaders e copia tudo para o seu Switch. Também pode guardar cópias dos backups do seu save no computador. **Comece por aqui.** |
| **App PKP2NX** | Seu Switch | Instala o título do jogo, muda as configurações gráficas, faz backup e edita saves, configura o Link Play e as Cloud Islands e baixa atualizações. |
| **[App para celular (beta)](docs/phone-app.md)** | Android | Gera o pacote de shaders no seu celular, para que o computador não precise fazer a etapa mais longa. Você ainda precisa de um computador uma vez, para o título do jogo. |

Os mods e os cheats ficam no menu **Settings** do próprio jogo, não nesses apps.

Mais (em inglês): [App de desktop](docs/gui.md) · [Configurações no Switch](docs/settings.md) · [App para celular](docs/phone-app.md)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/switch-home-dark.png">
  <img alt="O app PKP2NX no Switch, com blocos para Graphics Settings, Saves, Extras, Something Wrong e App Settings" src="docs/img/switch-home.png">
</picture>

## Site

| Página | O que tem nela |
|---|---|
| [Guia de instalação](https://pkp2nx.com/install) | Passo a passo e a lista de downloads de cada versão |
| [Requisitos](https://pkp2nx.com/requirements) | O que você precisa no console e no PC |
| [Recursos](https://pkp2nx.com/features) | O que o PKP2NX adiciona, com imagens dos dois apps |
| [Guia do jogo Pokopia](https://pkp2nx.com/guide) | Um guia grátis para jogadores: habilidades, habitats, criação, comida, eventos |
| [Ajuda e perguntas frequentes](https://pkp2nx.com/help) | Respostas para dúvidas e problemas comuns |
| [Desempenho](https://pkp2nx.com/performance) | Todos os testes medidos, com gráficos e as configurações usadas |
| [Testes](https://pkp2nx.com/testing) | Testes para repetir no seu console e como relatar |

## Comunidade

Entre no Discord NX2NX1 em [discord.pkp2nx.com](https://discord.pkp2nx.com): um servidor de estudo e pesquisa sobre portar jogos do NX2 (Switch 2) para o NX1 (Switch 1), principalmente para forks do Ounce2NX como este. Relatos de bugs, resultados de testes e apresentações de forks são bem-vindos. Você precisa da sua própria cópia do jogo, obtida legalmente. Arquivos do jogo, chaves, dumps e pedidos de pirataria não são permitidos lá.

### Ajude o PKP2NX a crescer

- **Entre no Discord** para ajuda com a instalação, avisos de novas versões e outros jogadores para conversar.
- **Dê uma estrela ao projeto** no GitHub (o botão ☆ Star no canto superior direito desta página).
- **Conte a um amigo** que joga Pokopia no Switch 1: mande o link [pkp2nx.com](https://pkp2nx.com/).
- **Mostre o que você fez:** uma captura ou um vídeo da sua ilha rodando no PKP2NX, no Discord.
- **Envie um resultado de teste ou um relato de erro** ([como](https://pkp2nx.com/testing)). Cada relato melhora a próxima versão.

## Novidades do PKP1.5

- **Pacote de shaders bem menor:** cerca de um quarto do tamanho, ainda com todos os shaders. Um pacote completo foi de 4,15 GB para 0,97 GB. Pacotes novos já saem pequenos. Se você tem um mais antigo, o app de desktop o diminui na próxima vez que você copiar para o Switch. [Detalhes (em inglês)](docs/faq.md#can-the-shader-pack-be-smaller).
- **Lighter Shaders faz mais:** a iluminação e a imagem final agora dão menos trabalho ao chip gráfico. Vem ligado para novos jogadores. Se você já joga, fica como você deixou. [O que faz e por quê (em inglês)](docs/settings.md#lighter-shaders).
- **Vanilla Mode (modo original):** jogue Pokopia como ele veio, sem mods, trapaças ou abas extras. Ligue em **Extras**, ou no app de desktop em **Settings → Open Setup**.
- **Pacotes de shaders no seu celular Android (beta):** sem computador para a etapa longa? O novo app PKP2NX para celular cria o pacote a partir do seu próprio dump. Ele não tem acesso à internet e nunca pede as chaves do console. Você ainda precisa de um computador uma vez, para o título do jogo. [Como funciona (em inglês)](docs/phone-app.md).
- **Eventos até o fim de 2027:** mais cinco eventos do calendário do próprio jogo estão na aba **Time**. O Hide-and-Sneak Contest, em janeiro, vem primeiro.
- **Atualizações mais seguras no Windows:** o app não para mais no meio quando um antivírus segura um arquivo.
- **Correções menores:** as cópias por USB avisam mais cedo quando o Switch não recebe nada, as cópias com a versão 2.0.1a do jogo não param mais, e o Extra Memory está mais seguro em consoles de 8 GB.

### Novos mods para testar

Todos começam desligados. No jogo, abra **Settings → Testing**, ligue **Testing Features** e depois os que você quiser. Eles precisam da versão 3.0.0 do jogo. [O que cada um faz (em inglês)](docs/settings.md).

| Para | Mods |
|---|---|
| **Construir** | Building Camera, Free Building, Undo Last Block, Look-At Info |
| **Andar por aí** | Auto-Run, Minimap, Resident Finder, Pokedex Teleport, Go Home When Stuck |
| **Acompanhar** | Daily Checklist, Achievements, What's Missing, Item Finder, Legendary Tracker |
| **Guardar** | Cheaters Chest, Bigger Portal Pod, Bigger Stacks |
| **Imagens e cores** | Free Photo Camera, Hide Screen Info, Camera Distance, Color Presets, Colorblind Assist |
| **Diversão** | Play as a Resident, Resident Battle, Your Own Music |
| **Trapaças** | Free Crafting, Gathering Boost, Longer Food Power-Ups |

**Bigger Stacks:** desligue e confira se nenhuma pilha passa de 99 antes do Link Play ou de usar o save sem o PKP2NX. O próprio jogo corta pilhas maiores para 99.

<details>
<summary><b>Novidades do PKP1.4.1 ao PKP1.4.4</b></summary>

#### PKP1.4.4

- **Atualizações do app de desktop no Windows:** O botão **Update Now** funciona a partir desta
  versão. O app que você tem agora ainda não consegue usá-lo, então [baixe o
  novo](#updating-to-pkp144) mais uma vez.
- **Arquivos de Frame Generation no Switch:** O app PKP2NX agora também consegue criá-los, sem um
  app no computador. Você ainda precisa do Lossless.dll da sua própria cópia do Lossless Scaling.
  [Passos (em inglês)](docs/settings.md#experimental-frame-generation-lsfg).
- **Erro ao fechar o app:** Se você abria o app PKP2NX pelo ícone próprio no menu HOME, às vezes
  aparecia um erro ao fechar. Isso foi corrigido.
- **Mira com mouse USB:** O bloco marcado ficava longe do cursor. Agora ele deve ficar logo abaixo.

#### PKP1.4.3

- **Link Play com um só botão:** No Switch, abra o app PKP2NX, vá em **Extras → Link Play Support**,
  escolha **Install** (instalar) e reinicie o console. O programa de que o Link Play precisa,
  **ldn_mitm**, de spacemeowx2, agora vem com o PKP2NX.
- **Configuração fácil do Cloud Islands:** Se você tem seu próprio servidor de ilhas, vá em **Extras →
  Cloud Islands → Your Island Server** e escolha **Find It for Me** (encontrar para mim). Não é preciso
  copiar arquivos nem reiniciar.
- **Imagem mais nítida com a 3D Resolution (resolução 3D) mais baixa:** O chão e as paredes mantêm mais
  detalhes quando o jogo é desenhado abaixo de 1280x720.
- **Todos os mods começam desligados para novos jogadores:** Escolha os seus no jogo, em **Settings →
  Mods**. Se você já joga, seus mods continuam como estão.
- **O Box Tabs agora funciona:** Esse mod dá páginas extras às caixas de armazenamento. Antes, ele nunca
  ligava.

#### PKP1.4.1

- **Frame Generation (geração de quadros) mais suave:** quase todos os quadros extras agora
  chegam à tela. No nosso teste em um Switch V1, metade deles se perdia antes. O recurso ainda
  é experimental e vem desligado por padrão.
- **Upscaling melhor:** duas novas opções deixam mais nítida uma **3D Resolution** (resolução
  3D) mais baixa: **SGSR 1**, com os contornos mais nítidos, e **Catmull-Rom**. **Bilinear +
  Sharpening** agora realmente aumenta a nitidez da imagem.
  [Velocidade e como obter as opções](docs/settings.md#upscaling) (em inglês).
- **Editor de saves completo:** **PokoHexNX (Beta)** agora está em **Extras** e **Saves**. Mude sua
  bolsa, os moradores, os movimentos, as melhorias e a coleção, com a opção de desfazer cada
  mudança. Ele faz um backup do save primeiro e pode colocar as mudanças no jogo para você.
- **Nomes mais claros:** **Picture** agora é **Graphics Settings**, **This App** é **App
  Settings**, **Steady Speed** é **Prioritize Performance**, e **Always Sharp** é **Prioritize
  Graphics**.
- **Mouse USB (experimental):** use um mouse USB como ponteiro do jogo com o console no dock. Antes,
  solte os dois Joy-Con do console.
- **Custom continua selecionado:** o app não mostra mais outra opção depois que você seleciona
  **Custom**.
- **Três bugs do jogo corrigidos:** você já pode cozinhar de imediato na panela da festa dos
  flocos de neve, pode tirar de novo os acessórios do professor Tangrowth, e o desafio de fotos de 100.000 pontos mostra o número certo em inglês.

</details>

<details>
<summary><b>Novidades do PKP1.4</b></summary>

- **Reescrito para o Pokopia:** o código que começou como Ounce2NX agora é nosso,
  feito só para este jogo. Muitos bugs escondidos foram corrigidos no caminho.
- **Visual novo:** os dois apps têm um novo design, com modos claro e escuro. A
  primeira página do app de desktop sempre mostra seu próximo passo.
- **Página Saves:** faça backup, restaure e apague saves no seu Switch sem outro app.
- **Instalador integrado:** o app PKP2NX instala o título gerado pelo seu app de
  desktop, então você não precisa mais de um instalador separado.
- **Compartilhamento do 4º núcleo da CPU (4th CPU core sharing, opcional):** cerca de
  5% mais quadros por segundo no nosso Switch Lite e no nosso Switch V1, os dois com
  overclock de CPU a 1224 MHz e GPU a 845 MHz. Desligado por padrão.
- **Shaders mais leves (Lighter Shaders, opcional):** menos trabalho para o chip
  gráfico, com as sombras desligadas. Desligado por padrão.
  [O que faz e por quê](docs/settings.md#lighter-shaders) (em inglês).
- **Início mais rápido e geração de shaders mais rápida:** um Switch Lite chegou à
  tela de título em cerca de 74 segundos, em vez de 112. Gerar os shaders levou cerca
  de 40% menos tempo em um notebook pequeno com Windows.
- **Tela de carregamento e pular a tela de título:** escolha uma imagem para a
  inicialização ou vá direto para o seu save.

</details>

Todas as mudanças, correções e problemas conhecidos estão no
[changelog](CHANGELOG.md#pkp15) (em inglês).

### Problemas conhecidos no PKP1.5

- **Atualizar do PKP1.4.4 no Windows:** o PKP1.4.4 ainda tem o atualizador antigo. Se ele disser "the app did not close", escolha **Update Now** de novo. Se um antivírus segurar um arquivo, a atualização pode parar no meio. Nesse caso, [baixe o novo app](../../releases/latest) e extraia por cima da pasta do app.
- **Pacote de shaders menor:** o seu Switch pode manter o pacote grande até a sua próxima atualização. Enquanto o **PKP2NX Rescue** puder trazer de volta uma versão anterior ao PKP1.5, essa versão precisa dele.
- **Novos mods:** eles são novos, então faça backup do save antes. Conte para a gente o que não funciona.
- **Versão 3.0.1 do jogo:** Ainda não é compatível. Por enquanto, fique na 3.0.0.

### Em andamento

- **Versão 3.0.1 do jogo:** Estamos preparando o PKP2NX para ela.
- **Desempenho:** Estamos trabalhando em uma taxa de quadros mais alta nas cidades movimentadas.

Os planos podem mudar antes do lançamento.

<a id="updating-to-pkp15"></a><a id="updating-to-pkp144"></a><a id="updating-to-pkp143"></a><a id="updating-to-pkp142"></a><a id="updating-to-pkp141"></a>
## Atualizar para o PKP1.5

Seu save, suas configurações e seus shaders são mantidos. Faça backup do save primeiro: no app PKP2NX, vá em **Saves → Back Up Now**.

| Você tem | Faça isto |
|---|---|
| **PKP1.4.4** | No Switch, abra o app PKP2NX e vá em **App Settings → Updates → Check for Update**. Se as atualizações estiverem desligadas, escolha antes **Turn Updates On / Off**. Abra o app uma vez depois da atualização. No computador, abra o app de desktop e aceite a atualização dele. |
| **PKP1.4.1 a PKP1.4.3** | O mesmo. **No Windows, baixe o novo app de desktop** na [página de versões](../../releases) e extraia em uma pasta nova. O botão **Update Now** funciona no Windows a partir do PKP1.4.4. |
| **PKP1.4** | No Switch, abra o app PKP2NX e vá em **This App → Updates**. Se as atualizações estiverem desligadas, escolha primeiro **Turn Updates On / Off**. Depois escolha **Check for Update**. No Mac e no Linux, abra o app de desktop e aceite a atualização dele. **No Windows, baixe o novo app de desktop** na [página de versões](../../releases) e extraia em uma pasta nova. O botão **Update Now** funciona no Windows a partir do PKP1.4.4. |
| **PKP1.3 a PKP1.3.2** | No Switch, abra o app PKP2NX e vá em **System → Updates**. Se as atualizações estiverem desligadas, escolha primeiro **Turn Updates On / Off**. Depois escolha **Check for Update**. No Mac e no Linux, abra o app de desktop e aceite a atualização dele. **No Windows, baixe o novo app de desktop** na [página de versões](../../releases) e extraia em uma pasta nova. O botão **Update Now** funciona no Windows a partir do PKP1.4.4. |
| **PKP1.3 a PKP1.3.2, e você usa Link Play** | Faça o passo acima. Depois, no app de desktop, selecione **Prepare Pokopia** e **Copy and Install**. No Switch, abra o app PKP2NX e selecione **Install**. Faça isso em todos os consoles com que você joga: um console com o título antigo não enxerga um com o título novo. |
| **PKP1.2.3 ou anterior** | <a id="updating-to-pkp13"></a>Siga antes, uma vez, os [passos do PKP1.3](https://pkp2nx.com/install#update-13). Eles geram o título de novo para que seu save possa passar de 64 MiB. |
| **Versão 2.0.1a do jogo** | Atualize o app de desktop e copie o jogo para o console de novo. As atualizações pelo console precisam da versão 3.0.0 do jogo. |
| **Depois, para o pacote menor** | Inicie o jogo uma vez no Switch. Depois, no app de desktop, escolha **Copy and Install**. |
| **Depois, para todo o Lighter Shaders** | No app de desktop, escolha **See Every Step → Shader Pack → Build Again** e depois **Copy and Install**. Leva alguns minutos com um pacote do PKP1.4 ou mais recente, e mais tempo com um mais antigo. |
| **Novo no PKP2NX** | Comece pelo [Início rápido](#quick-start). |

O app chama essa página de **App Settings** a partir do PKP1.4.1, de **This App** no PKP1.4 e de
**System** antes disso.

### O que você precisa

- Um Switch 1 com Atmosphère e patches de assinatura
- Firmware 22.5.0, a versão em que o PKP2NX é testado. Na 19.0.1, o jogo não
  iniciou no único console que testamos
- Seu próprio dump do jogo: as pastas `exefs` e `romfs`, ou um arquivo `.nup`. Se
  puder, use a versão 3.0.0. Mods, abas extras de configurações e atualizações pelo
  console não funcionam com a 2.0.1a
- As chaves do seu console (`prod.keys`). Elas ficam no seu computador
- Um computador com Windows (64 bits) ou Linux, ou um Mac com Apple silicon
- Um jeito de copiar arquivos para o cartão SD: um app de FTP no Switch, um cabo
  USB ou um leitor de cartão
- No Linux e no Mac: ffmpeg, um programa grátis que reduz os vídeos do jogo
  ([guia de vídeos](docs/movies.md)). O app de Windows já inclui o ffmpeg

Você não precisa de um instalador de NSP separado.

<a id="quick-start"></a>
### Início rápido

1. **Baixe o app de desktop** em [Releases](../../releases/latest) ou no
   [guia de instalação](https://pkp2nx.com/install): `PKP2NX-windows-x86_64.zip`
   (Windows), `PKP2NX-x86_64.AppImage` (Linux) ou `PKP2NX-macos-arm64.zip` (Mac com
   Apple silicon). As notas para cada sistema estão abaixo.
2. **Escolha seu arquivo de chaves:** vá em **Settings → Open Setup**.
3. **Conecte seu Switch:** abra **Connection**, escolha Wi-Fi (FTP), um cabo USB ou
   uma pasta do cartão SD e selecione **Test the Connection**.
4. **Adicione seu dump:** na primeira página, selecione **Choose the Folder**.

   **Quer gerar o pacote de shaders no seu celular Android?** Não selecione **Prepare Pokopia**. Siga o
   [guia do app para celular (em inglês)](docs/phone-app.md).

5. **Prepare o jogo:** selecione **Prepare Pokopia**. Isso gera o título, o pacote de
   shaders e o pacote de vídeos. A primeira vez pode levar horas. Você pode parar e
   continuar depois.
6. **Copie:** selecione **Copy and Install**.
7. **Instale:** no seu Switch, abra o app PKP2NX pelo menu de homebrew e selecione
   **Install**. Depois abra o Pokopia pelo menu HOME.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/pc-home-dark.png">
  <img alt="A primeira página do app de desktop. O bloco grande mostra o próximo passo, e os quatro passos aparecem listados abaixo dele" src="docs/img/pc-home.png">
</picture>

Novo em custom firmware? Leia primeiro o
**[guia de configuração para iniciantes](docs/setup-guide.md)** (em inglês). Vai
trazer um save de um emulador, de uma versão de PC ou de outro console? Veja
**[Moving Your Save](docs/save-transfer.md)** (em inglês). Para copiar os arquivos
você mesmo, veja [docs/usage.md](docs/usage.md#copying-by-hand) (em inglês).

<details>
<summary><strong>Notas para Windows</strong></summary>

1. Baixe `PKP2NX-windows-x86_64.zip` em [Releases](../../releases) e extraia
   para um caminho simples, só com caracteres ASCII (por exemplo `C:\PKP2NX`,
   sem espaços nem acentos no caminho).
2. Execute `bin\pkp2nx-gui.exe`. Se o Windows Defender SmartScreen avisar
   sobre um app não assinado, clique em **Mais informações** -> **Executar assim mesmo**.
3. Em **Connection**, use **Wi-Fi (FTP)**, **USB Cable** (cabo USB) ou **SD Card Folder**
   (pasta do cartão SD).

</details>

<details>
<summary><strong>Windows pelo WSL2 (alternativa)</strong></summary>

Se o app de Windows der problema, rode o AppImage de Linux no WSL2 com Ubuntu.

- A janela precisa dos drivers OpenGL:
  `sudo apt install libgl1-mesa-dri`
- As janelas de arquivos precisam do zenity: `sudo apt install zenity`. Sem
  ele, você digita o caminho. Um caminho do Windows como `D:\switch\prod.keys`
  também funciona.
- Recodificar os vídeos precisa do ffmpeg: `sudo apt install ffmpeg` ([guia de vídeos](docs/movies.md))
- O WSL2 recebe metade da memória do seu PC. Se a geração do pacote de shaders
  ficar sem memória, dê mais memória ao WSL2 nas configurações do WSL e
  reinicie com `wsl --shutdown`.
- Deixe seu dump no sistema de arquivos do Linux, por exemplo na sua pasta
  pessoal. Ler de `/mnt/c` é lento.
- A cópia por USB foi testada no Linux, não no WSL2.

</details>

<details>
<summary><strong>Notas para Linux</strong></summary>

Torne o AppImage executável uma vez e depois abra:

```bash
chmod +x PKP2NX-x86_64.AppImage
./PKP2NX-x86_64.AppImage
```

</details>

<details>
<summary><strong>Notas para macOS (Apple silicon)</strong></summary>

> Precisa de um Mac com Apple silicon (arm64) no macOS 13 ou mais novo. O
> download para Mac pode chegar um pouco depois dos arquivos de Windows e
> Linux, quando o GitHub não tem uma máquina Mac livre. Ninguém relatou ainda
> o uso num Mac de verdade: relatos são bem-vindos.

1. Baixe `PKP2NX-macos-arm64.zip` em [Releases](../../releases) e descompacte
   (o `PKP2NX.app` fica em `~/Downloads` ou `/Applications`).
2. Como o app tem só assinatura ad-hoc, limpe a quarentena do macOS uma vez no
   Terminal antes de abrir pela primeira vez:

   ```bash
   xattr -cr ~/Downloads/PKP2NX.app
   ```

   *(Se você moveu o `PKP2NX.app` para `/Applications`, rode
   `xattr -cr /Applications/PKP2NX.app`.)*
3. Abra o `PKP2NX.app`. Em **Connection**, use **Wi-Fi (FTP)** ou
   **SD Card Folder** (pasta do cartão SD; o macOS não tem driver MTP próprio para cópia por USB).

</details>

## Perguntas frequentes

**Como atualizo o PKP2NX?**
Abra o app PKP2NX no menu de homebrew e vá em **App Settings → Updates**
(**This App** no PKP1.4, **System** antes disso). Ele instala atualizações assinadas sem
um computador. Vindo do PKP1.2.3 ou anterior, você precisa do app de desktop uma vez:
veja [Atualizar para o PKP1.5](#updating-to-pkp15).

<a id="rebuild-141"></a>**Preciso criar o pacote de shaders de novo para o PKP1.5?**
Não. Mas, para ter todo o **Lighter Shaders**, adicione os novos shaders uma vez: no app de desktop, abra **See Every Step → Shader Pack** e escolha **Build Again** (criar de novo), depois volte à primeira página e escolha **Copy and Install**. Se o seu pacote é do PKP1.4 ou mais novo, leva alguns minutos. Um pacote mais antigo demora mais. Se você o criou antes do PKP1.4.1, isso também adiciona **SGSR 1** e **Catmull-Rom**, e o **Bilinear + Sharpening**, o padrão, passa a deixar mesmo a imagem mais nítida abaixo de 1280x720.

**Meu save falhou com "not enough free storage space".**
É o limite de 64 MiB de antes do PKP1.3 ([#5](../../issues/5)). Faça backup com o
JKSV e siga os [passos do PKP1.3](https://pkp2nx.com/install#update-13).

**Uma atualização piorou as coisas. Como volto atrás?**
**App Settings → Updates → Undo Last Update** coloca os arquivos anteriores de volta,
até você selecionar **Keep This Update**. Se o app nem abrir, abra o app separado
**PKP2NX Rescue** no menu de homebrew.

**O jogo mostra uma tela preta e volta ao menu HOME.**
O Switch avisa quando faltam arquivos do jogo no cartão SD: selecione **Copy and
Install** no app de desktop de novo. Se a tela só fica preta, o console ainda não
tem pacote de shaders: selecione **Prepare Pokopia** e copie de novo.

**O relógio do jogo ou um evento começa com horas de diferença.**
Ajuste a linha **Time zone** na aba Time do menu Mods para o fuso horário do
seu console (versão 3.0.0 do jogo).

**Funciona na dock? Num OLED?**
Na dock: sim. OLED: tem o mesmo chip e a mesma memória do Switch V2, então
deve rodar igual, mas ainda não experimentamos. Testamos num Switch
V1, num V2 e num Lite.

**Funciona no firmware original?**
Não. O jogo é instalado como um NSP não assinado, que precisa do Atmosphère
com patches de assinatura.

**Por que preciso das chaves do meu console?**
Só para empacotar o título (NSP) no seu PC. Nunca compartilhe suas chaves.

**Onde consigo o jogo, as chaves ou um dump?**
Não aqui. Use só dumps de jogos que você tem, num console que é seu. Pedidos de
arquivos do jogo, chaves ou dumps são fechados.

**O que é o PKPal, e ele funciona com o PKP2NX?**
O PKPal é um projeto separado do mesmo desenvolvedor, para Linux, Android, Windows e
macOS. Os dois funcionam juntos: o PKPal aceita saves padrão do PKP2NX (faça
backup do save antes), e a partir do PKP1.4-pre1 e do PKPal 1.0.0-pre1 vocês
podem se visitar pelo Link Play na rede de casa. Testado entre um Switch V1 e um
celular Android, nos dois sentidos, com uma versão de desenvolvimento. Você só
precisa do que serve para o aparelho em que joga. Em que o PKPal se baseia, e o
site dele: [PKPal na página de ajuda](https://pkp2nx.com/help#faq-14-pkpal) (em inglês).

Mais respostas: [Ajuda e perguntas frequentes no site](https://pkp2nx.com/help) e
[docs/faq.md](docs/faq.md) (em inglês).

## Aviso legal

Use só dumps de jogos que você tem, num console que é seu.

O PKP2NX não contém arquivos do jogo, chaves, certificados nem código da
Nintendo. Suas chaves ficam no seu PC e só são usadas para empacotar o título.
O que você gera a partir do seu dump (títulos, pacotes de shaders, pacotes de
vídeos) contém dados do jogo, então não compartilhe.

O suporte a Cloud Islands hospedadas por você é estritamente para jogar em
rede local privada, em hardware que você controla; ele não se conecta aos
serviços online oficiais da Nintendo nem contorna banimentos de console.
Mantenha os servidores da Nintendo bloqueados no emuMMC
(`127.0.0.1 *nintendo*`).

Perguntas sobre como conseguir jogos, chaves ou dumps serão fechadas.

O PKP2NX é um projeto independente. Não é afiliado, endossado nem patrocinado
pela Nintendo, Creatures Inc., GAME FREAK inc. ou The Pokémon Company.
Nintendo Switch é uma marca registrada da Nintendo. Pokémon, Pokopia e outros
nomes de jogos e empresas são marcas de seus respectivos donos; aparecem aqui
só para dizer com quais jogos o PKP2NX funciona. As capturas de tela mostram
as telas de configuração do próprio PKP2NX, desenhadas com uma fonte de código
aberto; elas não contêm arte do jogo.
