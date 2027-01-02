<!-- i18n source: f6899ace70f65ee94db935d28c67dba46f5e5c7f872a9b0d2dfc8295c9345c7e -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/github/v/release/jerbanpls/pkp2nx-rw?display_name=release&label=release&color=2ea44f)](../../releases/latest)
[![Total downloads](https://img.shields.io/github/downloads/jerbanpls/pkp2nx-rw/total?label=total%20downloads&color=blue)](../../releases)
[![Star this project](https://img.shields.io/github/stars/jerbanpls/pkp2nx-rw?label=%E2%98%86%20stars&color=gold&style=flat)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> Esta é uma tradução das partes do [README em inglês](README.md) destinadas aos jogadores. Se algo for diferente, vale o texto em inglês. As partes técnicas (compilar, mods, detalhes técnicos, créditos, licença) estão apenas no [README em inglês](README.md).

**Joga Pokopia na tua Switch 1, a partir da tua própria cópia do jogo.** O PKP2NX é gratuito, de código aberto e feito apenas para este jogo. Tens de ter o jogo e fornecer o teu próprio dump. Não inclui dados do jogo.

**Transferir: [PKP1.5](../../releases/latest)** · **[Início rápido](#quick-start)** ·
**[Ajuda no Discord](https://discord.pkp2nx.com)** · **[pkp2nx.com](https://pkp2nx.com/)**

<p align="center">
  <img alt="Logótipo do PKPal2NX" src="docs/img/logo.png" width="640">
</p>

**Nesta página:** [Porquê o PKP2NX](#why-pkp2nx) · [Primeiros passos](#getting-started) · [As aplicações](#the-apps) · [Novidades](#whats-new-in-pkp15) · [Atualizar](#updating-to-pkp15) · [Desempenho](#performance) · [Ajuda e guias](#help-and-guides) · [Perguntas frequentes](#faq)

<a id="why-pkp2nx"></a>
## Porquê o PKP2NX

Todo o trabalho no PKP2NX é dedicado ao Pokopia na Switch 1. Eis o que isso te dá.

| | O que recebes |
|---|---|
| **Corre na consola** | O jogo corre na própria Switch 1 e abre a partir do menu HOME. Nada é transmitido por streaming. |
| **Mods nas definições do próprio jogo** | Um minimapa, uma câmara de construção, jogar como residente e mais de 20 outros. Estão desligados até os ligares, e o **Vanilla Mode** mantém o jogo exatamente como veio. |
| **Jogar em conjunto em casa** | Link Play no Wi-Fi de casa e Cloud Islands no teu próprio servidor. Configuras ambos na aplicação PKP2NX da tua Switch. |
| **Cuidado com o teu save** | Faz cópias de segurança e restaura-as na consola. O editor de saves (beta) faz primeiro uma cópia de segurança e pode anular cada alteração. |
| **Atualizações que podes reverter** | Atualizações assinadas diretamente na consola. **Undo Last Update** e a aplicação separada Rescue repõem a versão antiga. |
| **Privado desde o início** | Sem conta e sem rastreio. [O que vai para a Internet, e quando (em inglês)](PRIVACY.md). |
| **Transparência sobre a velocidade** | Publicamos as nossas medições com a consola, as velocidades de relógio e as definições usadas, [boas e más (em inglês)](docs/performance.md). |
| **Testado em consolas reais** | Uma Switch V1, uma Switch V2 e uma Switch Lite. [O que não testámos (em inglês)](docs/known-limits.md). |

<a id="getting-started"></a>
## Primeiros passos

### O que precisas

- Uma Switch 1 com Atmosphère e patches de assinatura
- Firmware 22.5.0, a versão em que o PKP2NX é testado. Na 19.0.1, o jogo não arrancou
  na única consola que experimentámos
- O teu próprio dump do jogo: as pastas `exefs` e `romfs`, ou um ficheiro `.nup`. Se
  puderes, usa a versão 3.0.0. Mods, separadores extra de definições e atualizações na
  consola não funcionam com a 2.0.1a
- As chaves da tua consola (`prod.keys`). Ficam no teu computador
- Um computador com Windows (64 bits) ou Linux, ou um Mac com Apple silicon
- Uma forma de copiar ficheiros para o cartão SD: uma aplicação de FTP na Switch, um
  cabo USB ou um leitor de cartões
- No Linux e no Mac: ffmpeg, um programa gratuito que reduz os vídeos do jogo
  ([guia de vídeos](docs/movies.md)). A aplicação de Windows já o inclui

Não precisas de um instalador de NSP separado.

<a id="quick-start"></a>
### Início rápido

1. **Transfere a aplicação de computador** em [Releases](../../releases/latest) ou no
   [guia de instalação](https://pkp2nx.com/install): `PKP2NX-windows-x86_64.zip`
   (Windows), `PKP2NX-x86_64.AppImage` (Linux) ou `PKP2NX-macos-arm64.zip` (Mac com
   Apple silicon).
   Vê as [notas para o teu sistema](docs/computer-notes.md) (em inglês).
2. **Escolhe o teu ficheiro de chaves:** vai a **Settings → Open Setup**.
3. **Liga a tua Switch:** abre **Connection**, escolhe Wi-Fi (FTP), um cabo USB ou uma
   pasta do cartão SD e seleciona **Test the Connection**.
4. **Adiciona o teu dump:** na primeira página, seleciona **Choose the Folder**.

   **Queres gerar o pacote de shaders no teu telemóvel Android?** Não seleciones **Prepare Pokopia**. Segue
   antes o [guia da aplicação para telemóvel (em inglês)](docs/phone-app.md).

5. **Prepara o jogo:** seleciona **Prepare Pokopia**. Isto gera o título, o pacote de
   shaders e o pacote de vídeos. A primeira vez pode demorar horas. Podes parar e
   continuar mais tarde.
6. **Copia-o:** seleciona **Copy and Install**.
7. **Instala-o:** na tua Switch, abre a aplicação PKP2NX a partir do menu de homebrew e
   seleciona **Install**. Depois inicia o Pokopia a partir do menu HOME.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/pc-home-dark.png">
  <img alt="A primeira página da aplicação de computador. O mosaico grande mostra o próximo passo, e os quatro passos estão listados por baixo" src="docs/img/pc-home.png">
</picture>

Novo em custom firmware? Lê primeiro o
**[guia de configuração para principiantes](docs/setup-guide.md)** (em inglês). Vais
trazer um save de um emulador, de uma versão de PC ou de outra consola? Vê
**[Moving Your Save](docs/save-transfer.md)** (em inglês). Para copiares tu os
ficheiros, vê [docs/usage.md](docs/usage.md#copying-by-hand) (em inglês).

<a id="the-apps"></a>
## As aplicações

Para jogar, precisas das duas primeiras. A aplicação para telemóvel é opcional. Os mods e os cheats estão no menu **Settings** do próprio jogo, não nestas aplicações.

| Aplicação | Onde funciona | Para que serve |
|---|---|---|
| **Aplicação de computador** | Windows, Mac ou Linux | Prepara o Pokopia a partir do teu próprio dump, gera o pacote de shaders e copia tudo para a tua Switch. Também pode guardar no computador cópias das cópias de segurança do teu save. **Começa aqui.** |
| **Aplicação PKP2NX** | A tua Switch | Instala o título do jogo, altera as definições gráficas, faz cópias de segurança dos saves e edita-os, configura o Link Play e as Cloud Islands e obtém atualizações. |
| **[Aplicação para telemóvel (beta)](docs/phone-app.md)** | Android | Gera o pacote de shaders no teu telemóvel, para que o computador não tenha de fazer o passo mais demorado. Continuas a precisar de um computador uma vez, para o título do jogo. |

<details>
<summary><strong>Ver imagens das três aplicações</strong></summary>

As imagens da aplicação da Switch e da aplicação de computador vêm das aplicações a correr num computador com um cartão SD de teste, não de uma consola. As imagens da aplicação para telemóvel vêm de um telemóvel Android real.

| Como o jogo corre | Definições de imagem |
|---|---|
| ![Três opções para a forma como o jogo corre: Prioritize Performance, Prioritize Graphics e Custom](docs/img/switch-run.png) | ![Definições de imagem: resolução 3D, upscaling, limite de FPS e resolução dinâmica, cada uma com uma nota curta](docs/img/switch-picture.png) |

| Saves na Switch | Saves no computador |
|---|---|
| ![A página Saves na Switch: Back up now e uma lista de três cópias de segurança](docs/img/switch-saves.png) | ![A página Saves da aplicação de computador: copiar cópias de segurança para o computador ou de volta para a Switch](docs/img/pc-saves.png) |

**A aplicação para telemóvel, passo a passo** ([guia em inglês](docs/phone-app.md)):

| Escolhe o teu dump | Gera o pacote | Guarda-o no cartão SD | Acrescenta novos shaders mais tarde |
|---|---|---|---|
| ![A primeira página da aplicação para telemóvel: o que precisas e o botão para escolher a pasta com o teu dump](docs/img/phone-start.png) | ![A aplicação para telemóvel enquanto gera o pacote de shaders, com o progresso e um botão Stop](docs/img/phone-build.png) | ![A aplicação para telemóvel com um pacote concluído que foi guardado no cartão SD](docs/img/phone-save.png) | ![A aplicação para telemóvel propõe acrescentar novos shaders a um pacote concluído](docs/img/phone-add.png) |

| Shaders mais leves e sombras | 4.º núcleo da CPU |
|---|---|
| ![Lighter Shaders, detalhe das texturas e definições de sombras](docs/img/switch-more.png) | ![Compressão de RAM e 4.º núcleo da CPU](docs/img/switch-cpu.png) |

| Experimental (desligado por predefinição) | Algo errado? |
|---|---|
| ![Definições experimentais, com Frame generation selecionado](docs/img/switch-exp.png) | ![A página de ajuda: última execução, o que está a correr agora e repor](docs/img/switch-wrong.png) |

| Preparar o jogo | Copiá-lo para a Switch |
|---|---|
| ![A aplicação de computador enquanto gera o pacote de shaders](docs/img/pc-prepare.png) | ![A aplicação de computador, pronta para copiar o jogo](docs/img/pc-copy.png) |

</details>

<a id="whats-new-in-pkp15"></a>
## Novidades do PKP1.5

- **Pacote de shaders muito mais pequeno:** um pacote completo passou de 4,15 GB para 0,97 GB, ainda com todos os shaders. [Detalhes (em inglês)](docs/faq.md#can-the-shader-pack-be-smaller).
- **O Lighter Shaders faz mais:** menos trabalho para o chip gráfico. Está ligado para novos jogadores. Se já jogas, fica como o tinhas. [O que faz (em inglês)](docs/settings.md#lighter-shaders).
- **Novos mods para experimentar:** construir, deslocar-se, arrumar, fotografias e mais, na lista abaixo.
- **Vanilla Mode (modo original):** joga Pokopia tal como veio. Liga-o em **Extras**, ou na aplicação de computador em **Settings → Open Setup**.
- **Pacotes de shaders no teu telemóvel Android (beta):** a [aplicação para telemóvel (em inglês)](docs/phone-app.md) gera o pacote a partir do teu próprio dump.
- **Eventos até ao fim de 2027:** mais cinco eventos do calendário do próprio jogo estão no separador **Time**.

<details>
<summary><strong>Todos os novos mods, e como ligá-los</strong></summary>

Estão todos desligados. No jogo, abre **Settings → Testing**, liga **Testing Features** e depois os que quiseres. Precisam da versão 3.0.0 do jogo. [O que faz cada um (em inglês)](docs/settings.md).

| Para | Mods |
|---|---|
| **Construir** | Building Camera, Free Building, Undo Last Block, Look-At Info |
| **Deslocar-se** | Auto-Run, Minimap, Resident Finder, Pokedex Teleport, Go Home When Stuck |
| **Acompanhar** | Daily Checklist, Achievements, What's Missing, Item Finder, Legendary Tracker |
| **Arrumar** | Cheaters Chest, Bigger Portal Pod, Bigger Stacks |
| **Imagens e cores** | Free Photo Camera, Hide Screen Info, Camera Distance, Color Presets, Colorblind Assist |
| **Diversão** | Play as a Resident, Resident Battle, Your Own Music |
| **Batotas** | Free Crafting, Gathering Boost, Longer Food Power-Ups |

**Bigger Stacks:** desliga-o e confirma que nenhuma pilha passa de 99 antes do Link Play ou de usares o save sem o PKP2NX. O próprio jogo corta as pilhas maiores para 99.

</details>

Todas as alterações, e tudo das versões anteriores, estão no [changelog](CHANGELOG.md#pkp15) (em inglês).

### Problemas conhecidos no PKP1.5

- **Atualizar a partir do PKP1.4.4 no Windows:** o PKP1.4.4 ainda tem o atualizador antigo. Se disser "the app did not close", escolhe **Update Now** outra vez. Se um antivírus bloquear um ficheiro, a atualização pode parar a meio. Nesse caso, [transfere a nova aplicação](../../releases/latest) e extrai-a por cima da pasta da aplicação.
- **Pacote de shaders mais pequeno:** a tua Switch pode manter o pacote grande até à tua próxima atualização. Enquanto o **PKP2NX Rescue** puder repor uma versão anterior ao PKP1.5, essa versão precisa dele.
- **Novos mods:** são novos, por isso faz primeiro uma cópia de segurança do save. Diz-nos o que não funciona.
- **Versão 3.0.1 do jogo:** Ainda não é suportada. Por agora, fica na 3.0.0.

**Em curso:** suporte para a versão 3.0.1 do jogo e uma taxa de fotogramas mais alta nas cidades movimentadas. Os planos podem mudar antes do lançamento.

<a id="updating-to-pkp15"></a><a id="updating-to-pkp144"></a><a id="updating-to-pkp143"></a><a id="updating-to-pkp142"></a><a id="updating-to-pkp141"></a>
## Atualizar para o PKP1.5

O teu save, as definições e os shaders são mantidos.

1. **Faz uma cópia de segurança do save:** na aplicação PKP2NX da tua Switch, vai a **Saves → Back Up Now**.
2. **Atualiza a Switch:** vai a **App Settings → Updates → Check for Update**. Se as atualizações estiverem desligadas, escolhe primeiro **Turn Updates On / Off**. Abre a aplicação uma vez depois da atualização.
3. **Atualiza o computador:** abre a aplicação de computador e aceita a atualização.
4. **Obtém o pacote mais pequeno:** inicia o jogo uma vez. Depois, na aplicação de computador, escolhe **Copy and Install**.

<details>
<summary><strong>Se vens do PKP1.4.3 ou anterior, ou da versão 2.0.1a do jogo</strong></summary>

| Tens | Faz isto |
|---|---|
| **PKP1.4.1 a PKP1.4.3** | O mesmo. **No Windows, transfere a nova aplicação de computador** da [página de versões](../../releases) e extrai-a para uma pasta nova. O botão **Update Now** funciona no Windows a partir do PKP1.4.4. |
| **PKP1.4** | Na Switch, abre a aplicação PKP2NX e vai a **This App → Updates**. Se as atualizações estiverem desligadas, escolhe primeiro **Turn Updates On / Off**. Depois escolhe **Check for Update**. No Mac e no Linux, abre a aplicação de computador e aceita a atualização. **No Windows, transfere a nova aplicação de computador** a partir da [página de versões](../../releases) e extrai-a para uma pasta nova. O botão **Update Now** funciona no Windows a partir do PKP1.4.4. |
| **PKP1.3 a PKP1.3.2** | Na Switch, abre a aplicação PKP2NX e vai a **System → Updates**. Se as atualizações estiverem desligadas, escolhe primeiro **Turn Updates On / Off**. Depois escolhe **Check for Update**. No Mac e no Linux, abre a aplicação de computador e aceita a atualização. **No Windows, transfere a nova aplicação de computador** a partir da [página de versões](../../releases) e extrai-a para uma pasta nova. O botão **Update Now** funciona no Windows a partir do PKP1.4.4. |
| **PKP1.3 a PKP1.3.2, e usas Link Play** | Faz o passo acima. Depois, na aplicação de computador, seleciona **Prepare Pokopia** e **Copy and Install**. Na Switch, abre a aplicação PKP2NX e seleciona **Install**. Faz isto em todas as consolas com que jogas: uma consola com o título antigo não consegue ver uma com o título novo. |
| **PKP1.2.3 ou anterior** | <a id="updating-to-pkp13"></a>Segue primeiro, uma vez, os [passos do PKP1.3](https://pkp2nx.com/install#update-13). Geram o título outra vez para que o teu save possa passar dos 64 MiB. |
| **Versão 2.0.1a do jogo** | Atualiza a aplicação de computador e copia o jogo outra vez para a consola. As atualizações na consola precisam da versão 3.0.0 do jogo. |
| **Depois, para todo o Lighter Shaders** | Na aplicação de computador, escolhe **See Every Step → Shader Pack → Build Again** e depois **Copy and Install**. Demora alguns minutos com um pacote do PKP1.4 ou mais recente, e mais tempo com um mais antigo. |

A aplicação chama a esta página **App Settings** a partir do PKP1.4.1, **This App** no PKP1.4 e
**System** antes disso.

</details>

<a id="performance"></a>
## Desempenho

Medido nas nossas próprias consolas, em modo portátil, com o Pokopia 3.0.0. O teu depende das tuas definições, das tuas velocidades de relógio e do sítio onde jogas.

**Novo no PKP1.5**

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-15-pack-dark.svg">
  <img alt="Tamanho de um pacote de shaders completo: 4,15 GB antes do PKP1.5 e 0,97 GB no PKP1.5" src="docs/img/perf-15-pack-light.svg">
</picture>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-15-lighter-dark.svg">
  <img alt="Tempo de gráficos por fotograma numa Switch V2 com Lighter Shaders: 41,8 ms com a opção desligada e 34,5 ms com a opção ligada" src="docs/img/perf-15-lighter-light.svg">
</picture>

Menos tempo de gráficos nem sempre significa mais fotogramas. Onde o limite é o processador, a taxa de fotogramas fica igual.

**Resolução 3D (3D Resolution)** (medida com o PKP1.4.3)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-143-upscaling-dark.svg">
  <img alt="Taxa de fotogramas média numa Switch V2 a 1280x720 e a 960x540 com o upscaling predefinido. Parado: 23,5 e 31,0 fps. A rodar a câmara: 23,1 e 28,2. Segundo local: 21,4 e 28,7" src="docs/img/perf-143-upscaling-light.svg">
</picture>

Uma imagem 3D mais pequena corre mais depressa, e o **Upscaling** torna-a mais nítida.

**Velocidades de relógio** (medidas com o PKP1.4)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-14-clocks-dark.svg">
  <img alt="Taxa de fotogramas média por velocidade de relógio. Velocidades normais: Switch V1 22,2 e Switch Lite 23,8 fps. Só memória a 1600 MHz: 22,5 e 24,6. Só CPU a 1785 MHz: 22,2 e 24,5. Velocidades recomendadas: 29,4 e 28,4" src="docs/img/perf-14-clocks-light.svg">
</picture>

Recomendamos CPU a 1224 MHz, GPU a 768 MHz e memória a 1600 MHz. O PKP2NX não faz overclock. Precisas de uma ferramenta de relógio separada, por tua conta e risco.

Como medimos, tempo de arranque, geração de fotogramas, o custo de cada definição e dados mais antigos: **[guia de desempenho (em inglês)](docs/performance.md)**.

<a id="help-and-guides"></a>
## Ajuda e guias

Não consegues avançar? Pergunta no **[Discord](https://discord.pkp2nx.com)** ou [reporta um erro](../../issues). Relatórios de erros, resultados de testes e imagens da tua ilha são bem-vindos lá. Pedidos de ficheiros do jogo ou de chaves não são.

| Guia (em inglês) | Para que serve |
|---|---|
| [Guia de instalação para principiantes](docs/setup-guide.md) | Custom firmware, o cartão SD e a primeira instalação |
| [Aplicação de computador](docs/gui.md) · [Notas para o computador](docs/computer-notes.md) | Cada página da aplicação, e como abri-la no Windows, Linux ou Mac |
| [Aplicação para telemóvel (beta)](docs/phone-app.md) | Gerar o pacote de shaders num telemóvel Android |
| [Definições e mods](docs/settings.md) | O que faz cada definição e cada mod, e as velocidades de relógio recomendadas |
| [Link Play e Cloud Islands](docs/cloud-islands.md) | Jogar em conjunto em casa |
| [Transferir o teu save](docs/save-transfer.md) | De um emulador, de uma versão de PC ou de outra consola, e de volta |
| [Guia de vídeos](docs/movies.md) | Como obter o ffmpeg no Linux e no Mac |
| [Pacotes de idioma](docs/language-packs.md) | Traduções de fãs da comunidade (não incluídas, não testadas pelo PKP2NX) |
| [Limites conhecidos](docs/known-limits.md) | O que ainda não funciona e o que não foi testado |
| [Perguntas frequentes](docs/faq.md) | Dúvidas e problemas comuns |

<details>
<summary><strong>Para modders, testadores e programadores</strong></summary>

Esta parte está apenas no [README em inglês](README.md#help-and-guides).

</details>

## Site

| Página | O que contém |
|---|---|
| [Guia de instalação](https://pkp2nx.com/install) · [Requisitos](https://pkp2nx.com/requirements) | Passo a passo, com a lista de transferências de cada versão |
| [Funcionalidades](https://pkp2nx.com/features) · [Desempenho](https://pkp2nx.com/performance) | O que o PKP2NX acrescenta, e todas as medições |
| [Guia do jogo Pokopia](https://pkp2nx.com/guide) | Um guia gratuito para jogadores: habilidades, habitats, fabrico, comida, ilhas e eventos |
| [Ajuda](https://pkp2nx.com/help) · [Testes](https://pkp2nx.com/testing) | Respostas, e testes para repetir na tua consola |

<a id="faq"></a>
## Perguntas frequentes

<a id="rebuild-141"></a>**Tenho de gerar outra vez o pacote de shaders para o PKP1.5?**
Não. Mas, para ter todo o **Lighter Shaders**, adiciona os novos shaders uma vez: na aplicação de computador, abre **See Every Step → Shader Pack** e escolhe **Build Again** (gerar outra vez), depois volta à primeira página e escolhe **Copy and Install**. Se o teu pacote é do PKP1.4 ou mais recente, demora alguns minutos. Um pacote mais antigo demora mais. Se o geraste antes do PKP1.4.1, isto também adiciona **SGSR 1** e **Catmull-Rom**, e o **Bilinear + Sharpening**, a predefinição, passa a tornar mesmo a imagem mais nítida abaixo de 1280x720.

**Uma atualização piorou as coisas. Como volto atrás?**
**App Settings → Updates → Undo Last Update** repõe os ficheiros anteriores, até
selecionares **Keep This Update**. Se a aplicação nem sequer abrir, abre a aplicação
separada **PKP2NX Rescue** no menu de homebrew.

**Funciona na base? Numa OLED?**
Na base: sim. OLED: tem o mesmo chip e a mesma memória da Switch
V2, por isso deve funcionar da mesma forma, mas ainda não experimentámos. Testamos
numa Switch V1, numa V2 e numa Lite.

**Funciona no firmware original?**
Não. O jogo é instalado como um NSP não assinado, que precisa do Atmosphère
com patches de assinatura.

**Onde arranjo o jogo, as chaves ou um dump?**
Aqui não. Usa apenas dumps de jogos que tens, numa consola que é tua. Pedidos
de ficheiros do jogo, chaves ou dumps são fechados.

**O que é o PKPal, e funciona com o PKP2NX?**
O PKPal é um projeto separado do mesmo programador, para Linux, Android, Windows e
macOS. Os dois funcionam em conjunto: o PKPal aceita saves normais do PKP2NX
(faz primeiro uma cópia de segurança do save), e a partir do PKP1.4-pre1 e do
PKPal 1.0.0-pre1 podem visitar-se por Link Play na rede de casa. Testado entre
uma Switch V1 e um telemóvel Android, nos dois sentidos, com uma versão de
desenvolvimento. Só precisas do que serve para o aparelho em que jogas. Em que
se baseia o PKPal, e o site dele:
[PKPal na página de ajuda](https://pkp2nx.com/help#faq-14-pkpal) (em inglês).

Mais respostas: [perguntas frequentes](docs/faq.md) (em inglês) e [Ajuda no site](https://pkp2nx.com/help).

## Apoia o projeto

Se o PKP2NX funciona para ti, **dá uma estrela ao projeto** (o botão ☆ Star no canto superior direito desta página) e fala dele a um amigo que jogue Pokopia. É gratuito e ajuda outros jogadores a encontrá-lo.

## Aviso legal

O PKP2NX é para quem tem o jogo. O dump que usas tem de vir de um jogo que é teu, e a consola tem de ser tua.

O PKP2NX não contém ficheiros do jogo, chaves, certificados nem código da
Nintendo. As tuas chaves ficam no teu PC e só são usadas para empacotar o
título. O que geras a partir do teu dump (títulos, pacotes de shaders, pacotes
de vídeos) contém dados do jogo, por isso não o partilhes.

O suporte a Cloud Islands alojadas por ti destina-se estritamente a jogar em
rede local privada, em hardware que controlas; não se liga aos serviços online
oficiais da Nintendo nem contorna banimentos de consola. Mantém os servidores
da Nintendo bloqueados no emuMMC (`127.0.0.1 *nintendo*`).

Perguntas sobre como obter jogos, chaves ou dumps serão fechadas.

O PKP2NX é um projeto independente. Não é afiliado, apoiado nem patrocinado
pela Nintendo, Creatures Inc., GAME FREAK inc. ou The Pokémon Company.
Nintendo Switch é uma marca registada da Nintendo. Pokémon, Pokopia e outros
nomes de jogos e empresas são marcas dos respetivos proprietários; são usados
aqui apenas para indicar com que jogos o PKP2NX funciona. As capturas de ecrã
mostram os ecrãs de definições do próprio PKP2NX, desenhados com um tipo de
letra de código aberto; não contêm arte do jogo.

## Créditos

Os projetos em que o PKP2NX se baseia estão listados no [README em inglês](README.md#credits).

## Licença

GPL-3.0-or-later, vê [LICENSE](LICENSE). Os detalhes estão no [README em inglês](README.md#license).
