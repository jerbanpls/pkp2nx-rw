<!-- i18n source: f6899ace70f65ee94db935d28c67dba46f5e5c7f872a9b0d2dfc8295c9345c7e -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/github/v/release/jerbanpls/pkp2nx-rw?display_name=release&label=release&color=2ea44f)](../../releases/latest)
[![Total downloads](https://img.shields.io/github/downloads/jerbanpls/pkp2nx-rw/total?label=total%20downloads&color=blue)](../../releases)
[![Star this project](https://img.shields.io/github/stars/jerbanpls/pkp2nx-rw?label=%E2%98%86%20stars&color=gold&style=flat)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> Esta é uma tradução das partes do [README em inglês](README.md) voltadas para jogadores. Se algo for diferente, vale o texto em inglês. As partes técnicas (compilar, mods, detalhes técnicos, créditos, licença) estão só no [README em inglês](README.md).

**Jogue Pokopia no seu Switch 1, a partir da sua própria cópia do jogo.** O PKP2NX é grátis, de código aberto e feito só para este jogo. Você precisa ter o jogo e fornecer seu próprio dump. Nenhum dado do jogo está incluído.

**Baixar: [PKP1.5](../../releases/latest)** · **[Início rápido](#quick-start)** ·
**[Ajuda no Discord](https://discord.pkp2nx.com)** · **[pkp2nx.com](https://pkp2nx.com/)**

<p align="center">
  <img alt="Logo do PKPal2NX" src="docs/img/logo.png" width="640">
</p>

**Nesta página:** [Por que o PKP2NX](#why-pkp2nx) · [Primeiros passos](#getting-started) · [Os apps](#the-apps) · [Novidades](#whats-new-in-pkp15) · [Atualizar](#updating-to-pkp15) · [Desempenho](#performance) · [Ajuda e guias](#help-and-guides) · [Perguntas frequentes](#faq)

<a id="why-pkp2nx"></a>
## Por que o PKP2NX

Todo o trabalho no PKP2NX vai para o Pokopia no Switch 1. Veja o que isso traz para você.

| | O que você recebe |
|---|---|
| **Roda no console** | O jogo roda no próprio Switch 1 e abre pelo menu HOME. Nada é transmitido por streaming. |
| **Mods nas configurações do próprio jogo** | Um minimapa, uma câmera de construção, jogar como morador e mais de 20 outros. Eles ficam desligados até você ligar, e o **Vanilla Mode** mantém o jogo exatamente como ele veio. |
| **Jogar junto em casa** | Link Play no Wi-Fi de casa e Cloud Islands no seu próprio servidor. Você configura os dois no app PKP2NX do seu Switch. |
| **Cuidado com o seu save** | Faça backup e restaure no console. O editor de saves (beta) faz backup antes e pode desfazer cada mudança. |
| **Atualizações que dá para desfazer** | Atualizações assinadas direto no console. **Undo Last Update** e o app separado Rescue trazem a versão antiga de volta. |
| **Privado desde o início** | Sem conta e sem rastreamento. [O que vai para a internet, e quando (em inglês)](PRIVACY.md). |
| **Transparência sobre a velocidade** | Publicamos nossas medições com o console, os clocks e as configurações usadas, [boas e ruins (em inglês)](docs/performance.md). |
| **Testado em consoles reais** | Um Switch V1, um Switch V2 e um Switch Lite. [O que não testamos (em inglês)](docs/known-limits.md). |

<a id="getting-started"></a>
## Primeiros passos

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
   Apple silicon).
   Veja as [notas para o seu sistema](docs/computer-notes.md) (em inglês).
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

<a id="the-apps"></a>
## Os apps

Para jogar, você precisa dos dois primeiros. O app para celular é opcional. Os mods e os cheats ficam no menu **Settings** do próprio jogo, não nesses apps.

| App | Onde funciona | Para que serve |
|---|---|---|
| **App de desktop** | Windows, Mac ou Linux | Prepara o Pokopia a partir do seu próprio dump, gera o pacote de shaders e copia tudo para o seu Switch. Também pode guardar cópias dos backups do seu save no computador. **Comece por aqui.** |
| **App PKP2NX** | Seu Switch | Instala o título do jogo, muda as configurações gráficas, faz backup e edita saves, configura o Link Play e as Cloud Islands e baixa atualizações. |
| **[App para celular (beta)](docs/phone-app.md)** | Android | Gera o pacote de shaders no seu celular, para que o computador não precise fazer a etapa mais longa. Você ainda precisa de um computador uma vez, para o título do jogo. |

<details>
<summary><strong>Ver imagens dos três apps</strong></summary>

As imagens do app do Switch e do app de desktop vêm dos apps abertos em um computador com um cartão SD de teste, não de um console. As imagens do app para celular vêm de um celular Android de verdade.

| Como o jogo roda | Configurações de imagem |
|---|---|
| ![Três opções para como o jogo roda: Prioritize Performance, Prioritize Graphics e Custom](docs/img/switch-run.png) | ![Configurações de imagem: resolução 3D, upscaling, limite de FPS e resolução dinâmica, cada uma com uma nota curta](docs/img/switch-picture.png) |

| Saves no Switch | Saves no computador |
|---|---|
| ![A página Saves no Switch: Back up now e uma lista de três backups](docs/img/switch-saves.png) | ![A página Saves do app de desktop: copie backups para o computador ou de volta para o Switch](docs/img/pc-saves.png) |

**O app para celular, passo a passo** ([guia em inglês](docs/phone-app.md)):

| Escolha seu dump | Gere o pacote | Salve no cartão SD | Adicione novos shaders depois |
|---|---|---|---|
| ![A primeira página do app para celular: o que você precisa e o botão para escolher a pasta com o seu dump](docs/img/phone-start.png) | ![O app para celular enquanto gera o pacote de shaders, com o progresso e um botão Stop](docs/img/phone-build.png) | ![O app para celular com um pacote pronto que foi salvo no cartão SD](docs/img/phone-save.png) | ![O app para celular oferece adicionar novos shaders a um pacote pronto](docs/img/phone-add.png) |

| Shaders mais leves e sombras | 4º núcleo da CPU |
|---|---|
| ![Lighter Shaders, detalhe das texturas e configurações de sombras](docs/img/switch-more.png) | ![Compressão de RAM e 4º núcleo da CPU](docs/img/switch-cpu.png) |

| Experimental (desligado por padrão) | Algo errado? |
|---|---|
| ![Configurações experimentais, com Frame generation selecionado](docs/img/switch-exp.png) | ![A página de ajuda: última execução, o que está rodando agora e redefinir](docs/img/switch-wrong.png) |

| Preparando o jogo | Copiando para o Switch |
|---|---|
| ![O app de desktop enquanto gera o pacote de shaders](docs/img/pc-prepare.png) | ![O app de desktop, pronto para copiar o jogo](docs/img/pc-copy.png) |

</details>

<a id="whats-new-in-pkp15"></a>
## Novidades do PKP1.5

- **Pacote de shaders bem menor:** um pacote completo foi de 4,15 GB para 0,97 GB, ainda com todos os shaders. [Detalhes (em inglês)](docs/faq.md#can-the-shader-pack-be-smaller).
- **Lighter Shaders faz mais:** menos trabalho para o chip gráfico. Vem ligado para novos jogadores. Se você já joga, fica como você deixou. [O que faz (em inglês)](docs/settings.md#lighter-shaders).
- **Novos mods para testar:** construir, andar por aí, guardar itens, fotos e mais, na lista abaixo.
- **Vanilla Mode (modo original):** jogue Pokopia como ele veio. Ligue em **Extras**, ou no app de desktop em **Settings → Open Setup**.
- **Pacotes de shaders no seu celular Android (beta):** o [app para celular (em inglês)](docs/phone-app.md) gera o pacote a partir do seu próprio dump.
- **Eventos até o fim de 2027:** mais cinco eventos do calendário do próprio jogo estão na aba **Time**.

<details>
<summary><strong>Todos os novos mods, e como ligá-los</strong></summary>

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

</details>

Todas as mudanças, e tudo das versões anteriores, estão no [changelog](CHANGELOG.md#pkp15) (em inglês).

### Problemas conhecidos no PKP1.5

- **Atualizar do PKP1.4.4 no Windows:** o PKP1.4.4 ainda tem o atualizador antigo. Se ele disser "the app did not close", escolha **Update Now** de novo. Se um antivírus segurar um arquivo, a atualização pode parar no meio. Nesse caso, [baixe o novo app](../../releases/latest) e extraia por cima da pasta do app.
- **Pacote de shaders menor:** o seu Switch pode manter o pacote grande até a sua próxima atualização. Enquanto o **PKP2NX Rescue** puder trazer de volta uma versão anterior ao PKP1.5, essa versão precisa dele.
- **Novos mods:** eles são novos, então faça backup do save antes. Conte para a gente o que não funciona.
- **Versão 3.0.1 do jogo:** Ainda não é compatível. Por enquanto, fique na 3.0.0.

**Em andamento:** suporte à versão 3.0.1 do jogo e uma taxa de quadros mais alta nas cidades movimentadas. Os planos podem mudar antes do lançamento.

<a id="updating-to-pkp15"></a><a id="updating-to-pkp144"></a><a id="updating-to-pkp143"></a><a id="updating-to-pkp142"></a><a id="updating-to-pkp141"></a>
## Atualizar para o PKP1.5

Seu save, suas configurações e seus shaders são mantidos.

1. **Faça backup do seu save:** no app PKP2NX do seu Switch, vá em **Saves → Back Up Now**.
2. **Atualize o Switch:** vá em **App Settings → Updates → Check for Update**. Se as atualizações estiverem desligadas, escolha antes **Turn Updates On / Off**. Abra o app uma vez depois da atualização.
3. **Atualize o computador:** abra o app de desktop e aceite a atualização dele.
4. **Receba o pacote menor:** inicie o jogo uma vez. Depois, no app de desktop, escolha **Copy and Install**.

<details>
<summary><strong>Vindo do PKP1.4.3 ou anterior, ou da versão 2.0.1a do jogo</strong></summary>

| Você tem | Faça isto |
|---|---|
| **PKP1.4.1 a PKP1.4.3** | O mesmo. **No Windows, baixe o novo app de desktop** na [página de versões](../../releases) e extraia em uma pasta nova. O botão **Update Now** funciona no Windows a partir do PKP1.4.4. |
| **PKP1.4** | No Switch, abra o app PKP2NX e vá em **This App → Updates**. Se as atualizações estiverem desligadas, escolha primeiro **Turn Updates On / Off**. Depois escolha **Check for Update**. No Mac e no Linux, abra o app de desktop e aceite a atualização dele. **No Windows, baixe o novo app de desktop** na [página de versões](../../releases) e extraia em uma pasta nova. O botão **Update Now** funciona no Windows a partir do PKP1.4.4. |
| **PKP1.3 a PKP1.3.2** | No Switch, abra o app PKP2NX e vá em **System → Updates**. Se as atualizações estiverem desligadas, escolha primeiro **Turn Updates On / Off**. Depois escolha **Check for Update**. No Mac e no Linux, abra o app de desktop e aceite a atualização dele. **No Windows, baixe o novo app de desktop** na [página de versões](../../releases) e extraia em uma pasta nova. O botão **Update Now** funciona no Windows a partir do PKP1.4.4. |
| **PKP1.3 a PKP1.3.2, e você usa Link Play** | Faça o passo acima. Depois, no app de desktop, selecione **Prepare Pokopia** e **Copy and Install**. No Switch, abra o app PKP2NX e selecione **Install**. Faça isso em todos os consoles com que você joga: um console com o título antigo não enxerga um com o título novo. |
| **PKP1.2.3 ou anterior** | <a id="updating-to-pkp13"></a>Siga antes, uma vez, os [passos do PKP1.3](https://pkp2nx.com/install#update-13). Eles geram o título de novo para que seu save possa passar de 64 MiB. |
| **Versão 2.0.1a do jogo** | Atualize o app de desktop e copie o jogo para o console de novo. As atualizações pelo console precisam da versão 3.0.0 do jogo. |
| **Depois, para todo o Lighter Shaders** | No app de desktop, escolha **See Every Step → Shader Pack → Build Again** e depois **Copy and Install**. Leva alguns minutos com um pacote do PKP1.4 ou mais recente, e mais tempo com um mais antigo. |

O app chama essa página de **App Settings** a partir do PKP1.4.1, de **This App** no PKP1.4 e de
**System** antes disso.

</details>

<a id="performance"></a>
## Desempenho

Medido nos nossos próprios consoles, no modo portátil, com o Pokopia 3.0.0. O seu depende das suas configurações, dos seus clocks e de onde você joga.

**Novo no PKP1.5**

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-15-pack-dark.svg">
  <img alt="Tamanho de um pacote de shaders completo: 4,15 GB antes do PKP1.5 e 0,97 GB no PKP1.5" src="docs/img/perf-15-pack-light.svg">
</picture>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-15-lighter-dark.svg">
  <img alt="Tempo de gráficos por quadro em um Switch V2 com Lighter Shaders: 41,8 ms com a opção desligada e 34,5 ms com ela ligada" src="docs/img/perf-15-lighter-light.svg">
</picture>

Menos tempo de gráficos nem sempre significa mais quadros. Onde o limite é o processador, a taxa de quadros continua igual.

**Resolução 3D (3D Resolution)** (medida com o PKP1.4.3)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-143-upscaling-dark.svg">
  <img alt="Taxa de quadros média em um Switch V2 em 1280x720 e em 960x540 com o upscaling padrão. Parado: 23,5 e 31,0 fps. Girando a câmera: 23,1 e 28,2. Segundo lugar: 21,4 e 28,7" src="docs/img/perf-143-upscaling-light.svg">
</picture>

Uma imagem 3D menor roda mais rápido, e o **Upscaling** a deixa mais nítida.

**Clocks** (medidos com o PKP1.4)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-14-clocks-dark.svg">
  <img alt="Taxa de quadros média por clock. Clocks normais: Switch V1 22,2 e Switch Lite 23,8 fps. Só memória a 1600 MHz: 22,5 e 24,6. Só CPU a 1785 MHz: 22,2 e 24,5. Clocks recomendados: 29,4 e 28,4" src="docs/img/perf-14-clocks-light.svg">
</picture>

Recomendamos CPU a 1224 MHz, GPU a 768 MHz e memória a 1600 MHz. O PKP2NX não faz overclock. Você precisa de uma ferramenta de clock separada, por sua conta e risco.

Como medimos, tempo de início, geração de quadros, o custo de cada configuração e dados mais antigos: **[guia de desempenho (em inglês)](docs/performance.md)**.

<a id="help-and-guides"></a>
## Ajuda e guias

Travou em algo? Pergunte no **[Discord](https://discord.pkp2nx.com)** ou [relate um bug](../../issues). Relatos de bugs, resultados de testes e imagens da sua ilha são bem-vindos lá. Pedidos de arquivos do jogo ou de chaves não são.

| Guia (em inglês) | Para que serve |
|---|---|
| [Guia de instalação para iniciantes](docs/setup-guide.md) | Custom firmware, o cartão SD e a primeira instalação |
| [App de desktop](docs/gui.md) · [Notas para o computador](docs/computer-notes.md) | Cada página do app, e como abri-lo no Windows, Linux ou Mac |
| [App para celular (beta)](docs/phone-app.md) | Gerar o pacote de shaders em um celular Android |
| [Configurações e mods](docs/settings.md) | O que cada configuração e cada mod faz, e os clocks recomendados |
| [Link Play e Cloud Islands](docs/cloud-islands.md) | Jogar junto em casa |
| [Transferir seu save](docs/save-transfer.md) | De um emulador, uma versão de PC ou outro console, e de volta |
| [Guia de vídeos](docs/movies.md) | Como obter o ffmpeg no Linux e no Mac |
| [Pacotes de idioma](docs/language-packs.md) | Traduções de fãs da comunidade (não incluídas, não testadas pelo PKP2NX) |
| [Limites conhecidos](docs/known-limits.md) | O que ainda não funciona e o que não foi testado |
| [Perguntas frequentes](docs/faq.md) | Dúvidas e problemas comuns |

<details>
<summary><strong>Para modders, testadores e desenvolvedores</strong></summary>

Esta parte está só no [README em inglês](README.md#help-and-guides).

</details>

## Site

| Página | O que tem nela |
|---|---|
| [Guia de instalação](https://pkp2nx.com/install) · [Requisitos](https://pkp2nx.com/requirements) | Passo a passo, com a lista de downloads de cada versão |
| [Recursos](https://pkp2nx.com/features) · [Desempenho](https://pkp2nx.com/performance) | O que o PKP2NX adiciona, e todos os testes medidos |
| [Guia do jogo Pokopia](https://pkp2nx.com/guide) | Um guia grátis para jogadores: habilidades, habitats, criação, comida, ilhas e eventos |
| [Ajuda](https://pkp2nx.com/help) · [Testes](https://pkp2nx.com/testing) | Respostas, e testes para repetir no seu console |

<a id="faq"></a>
## Perguntas frequentes

<a id="rebuild-141"></a>**Preciso criar o pacote de shaders de novo para o PKP1.5?**
Não. Mas, para ter todo o **Lighter Shaders**, adicione os novos shaders uma vez: no app de desktop, abra **See Every Step → Shader Pack** e escolha **Build Again** (criar de novo), depois volte à primeira página e escolha **Copy and Install**. Se o seu pacote é do PKP1.4 ou mais novo, leva alguns minutos. Um pacote mais antigo demora mais. Se você o criou antes do PKP1.4.1, isso também adiciona **SGSR 1** e **Catmull-Rom**, e o **Bilinear + Sharpening**, o padrão, passa a deixar mesmo a imagem mais nítida abaixo de 1280x720.

**Uma atualização piorou as coisas. Como volto atrás?**
**App Settings → Updates → Undo Last Update** coloca os arquivos anteriores de volta,
até você selecionar **Keep This Update**. Se o app nem abrir, abra o app separado
**PKP2NX Rescue** no menu de homebrew.

**Funciona na dock? Num OLED?**
Na dock: sim. OLED: tem o mesmo chip e a mesma memória do Switch V2, então
deve rodar igual, mas ainda não experimentamos. Testamos num Switch
V1, num V2 e num Lite.

**Funciona no firmware original?**
Não. O jogo é instalado como um NSP não assinado, que precisa do Atmosphère
com patches de assinatura.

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

Mais respostas: [perguntas frequentes](docs/faq.md) (em inglês) e [Ajuda no site](https://pkp2nx.com/help).

## Apoie o projeto

Se o PKP2NX funciona para você, **dê uma estrela ao projeto** (o botão ☆ Star no canto superior direito desta página) e conte para um amigo que joga Pokopia. É grátis e ajuda outros jogadores a encontrá-lo.

## Aviso legal

O PKP2NX é para quem tem o jogo. O dump que você usa precisa vir de um jogo que é seu, e o console precisa ser seu.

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

## Créditos

Os projetos nos quais o PKP2NX se baseia estão listados no [README em inglês](README.md#credits).

## Licença

GPL-3.0-or-later, veja [LICENSE](LICENSE). Os detalhes estão no [README em inglês](README.md#license).
