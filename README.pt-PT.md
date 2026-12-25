<!-- i18n source: 3ad0a0e883eeca9bff7334d652aeec227331785895409fccfb1410a126e381b8 -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/badge/release-latest-2ea44f)](../../releases/latest)
[![Downloads](https://img.shields.io/badge/downloads-all%20releases-blue)](../../releases)
[![Star this project](https://img.shields.io/badge/%E2%98%86-star%20this%20project-gold)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> Esta é uma tradução das partes do [README em inglês](README.md) destinadas aos jogadores. Se algo for diferente, vale o texto em inglês. As partes técnicas (compilar, mods, detalhes técnicos, créditos, licença) estão apenas no [README em inglês](README.md).

O PKP2NX corre o **Pokopia** de forma nativa numa Switch 1, a partir
do teu próprio dump do jogo. Nasceu a partir do [Ounce2NX](https://github.com/traumzip/Ounce2NX),
de traumzip, é feito apenas para o Pokopia (3.0.0 e 2.0.1a) e acrescenta Link Play na Switch 1
(`ldn_mitm`), Cloud Islands na rede local alojadas por ti, mods (3.0.0), um editor de
saves e atualizações na consola. Os eventos do jogo também funcionam, e a viagem no
tempo no próprio menu Settings do jogo (3.0.0) pode até levar-te a eventos passados.
Tens de ter o jogo e fornecer o teu próprio dump; não inclui dados do jogo.

**Versão mais recente: [PKP1.3.2](../../releases/latest)** ·
**Site: [pkp2nx.com](https://pkp2nx.com/)** ·
**[Reportar um erro](../../issues)**

Se o PKP2NX funciona para ti, **dá uma estrela ao projeto** (o botão ☆ Star no
canto superior direito desta página). É gratuito e ajuda outros jogadores de
Pokopia a encontrar o PKP2NX.


## Site

| Página | O que contém |
|---|---|
| [Guia de instalação](https://pkp2nx.com/install) | Passo a passo e a lista de transferências de cada versão |
| [Requisitos](https://pkp2nx.com/requirements) | O que precisas na consola e no PC |
| [Funcionalidades](https://pkp2nx.com/features) | O que o PKP2NX acrescenta, com imagens da aplicação de definições |
| [Guia do jogo Pokopia](https://pkp2nx.com/guide) | Um guia gratuito para jogadores: habilidades, habitats, fabrico, comida, eventos |
| [Ajuda e perguntas frequentes](https://pkp2nx.com/help) | Respostas a dúvidas e problemas comuns |
| [Desempenho](https://pkp2nx.com/performance) | Todas as medições, com gráficos e as definições usadas |
| [Testes](https://pkp2nx.com/testing) | Testes para repetir na tua consola e como os reportar |


<a id="whats-new-in-pkp131"></a>
## Comunidade

Junta-te ao Discord NX2NX1 em [discord.pkp2nx.com](https://discord.pkp2nx.com): um servidor de estudo e investigação sobre a adaptação de jogos NX2 (Switch 2) para a NX1 (Switch 1), sobretudo para forks do Ounce2NX como este. Relatórios de erros, resultados de testes e apresentações de forks são bem-vindos. Precisas da tua própria cópia do jogo, obtida legalmente. Não são permitidos lá ficheiros do jogo, chaves, dumps nem pedidos de pirataria.

### Ajuda o PKP2NX a crescer

- **Entra no Discord** para ajuda com a instalação, avisos de novas versões e outros jogadores com quem falar.
- **Dá uma estrela ao projeto** no GitHub (o botão ☆ Star no canto superior direito desta página).
- **Conta a um amigo** que joga Pokopia na Switch 1: envia-lhe o link [pkp2nx.com](https://pkp2nx.com/).
- **Mostra o que fizeste:** uma captura ou um vídeo da tua ilha a correr no PKP2NX, no Discord.
- **Envia um resultado de teste ou um relato de erro** ([como](https://pkp2nx.com/testing)). Cada relato melhora a próxima versão.

## Novidades do PKP1.3.2

O PKP1.3.2 instala-se na Switch (app PKP2NX, **System → Updates**) ou com a
app de computador, sem nada para gerar de novo. Ainda estás no PKP1.2.3 ou
anterior? Faz primeiro, uma vez, os [passos do PKP1.3](#updating-to-pkp13) com
a app de computador, para que o teu save possa crescer.

- **Pacotes de idioma da comunidade:** uma tradução de fãs feita como mod de
  RomFS pode ser copiada para a pasta `langpack` do jogo. O PKP2NX não inclui
  traduções. Vê [docs/language-packs.md](docs/language-packs.md).
- **Mystery Gift com os teus próprios ficheiros de presente**, com Online
  events ligado. O PKP2NX não contém presentes.
- **Copy to the console verifica primeiro o dump** e recusa um cuja cópia
  nunca terminou ([#2](../../issues/2)).
- **Separador Testing** ([#4](../../issues/4)): Learn all moves também
  desbloqueia Jump, Dive e os bónus de comida; linhas novas **Unlock emotes
  and photo styles** e **Complete the catalog** (receitas, Pokédex, habitats,
  culinária). Faz primeiro uma cópia de segurança do teu save.
- **Ligação à comunidade** do servidor de Discord nas duas apps.

Os programadores do PKP2NX ainda não experimentaram nada disto numa consola:
são os jogadores que testam. Se algo correr mal, envia o teu registo.

Lista completa (em inglês): [CHANGELOG.md](CHANGELOG.md#pkp132).

<a id="updating-to-pkp13"></a>
## Atualizar para o PKP1.3

O PKP1.3 deixa o teu save crescer conforme o jogo precisa, em vez de parar nos
64 MiB, a causa das gravações que falhavam quando o save ficava cheio
([#5](../../issues/5)). Os novos tamanhos fazem parte do título instalado, por
isso **gera o título outra vez, uma vez, e volta a instalá-lo**. O teu save é
mantido. Mesmo assim, faz primeiro uma cópia de segurança com o **JKSV**.

| Usas | Faz isto |
|---|---|
| **Aplicação de PC 1.2.3 ou mais recente** (Windows, Linux, Mac) | Abre a aplicação e aceita a atualização. Abre **Games → Pokopia** (**Dump** a partir do PKP1.4-pre2), gera o **title** (aparece como não feito), carrega em **Copy the title only** e instala `/switch/pkp2nx/install/Pokopia.nsp` na Switch com o teu instalador de NSP. |
| **Aplicação de PC anterior à 1.2.3** | Transfere a aplicação em [Releases](../../releases/latest), abre-a e segue os mesmos passos. |
| **Só a Switch** (System → Updates) | Indica que esta atualização precisa do PC: faz uma vez os passos da aplicação de PC. As atualizações seguintes voltam a instalar-se na Switch. |
| **Linha de comandos** | `git pull`, `make game PROFILE=games/pokopia`, `sdftp.py push-settings` e `push-game games/pokopia`, depois instala o título. |
| **Novo no PKP2NX** | Nada a mais: o [Início rápido](#quick-start) já gera o título com a correção. |


## Novidades do PKP1.3

- **O teu save pode crescer** conforme o jogo precisa (ver acima), e é usada
  menos memória ao carregar e guardar.
- **O separador Testing** no próprio **Settings** do jogo mantém-se,
  **desligado por predefinição**: ativa **Testing features** para o ver.
  Building time skip, Finish crafting now, Auto-stack, Weather, Text speed, Time of day, Faster walking, Complete item list, Learn
  all moves, Max friendship, Unlock emotes and photo styles, Complete the catalog, Longer days e Add an item. Faz uma cópia de
  segurança com o JKSV antes de os usar e envia o teu registo
  (`/switch/pkp2nx/games/pokopia/logs/last.log`) com os relatórios.
- **Editor de saves:** rodas de golpes e de reações, Dive e bónus de comida, e
  desbloqueio de entradas individuais do catálogo.
- Correções: Text speed, Faster walking e Longer days agora são compilados e
  ativados corretamente; deteção do ffmpeg no Mac ([#3](../../issues/3)); as
  cópias por FTP já não param em "File exists".

Lista completa (em inglês): [CHANGELOG.md](CHANGELOG.md#pkp13).


### O que precisas

- Uma Switch 1 com Atmosphère, patches de assinatura e um instalador de NSP
- Firmware: o PKP2NX é testado na versão 22.5.0. Na única consola que
  experimentámos com a 19.0.1, o jogo não arrancou
- O teu próprio dump do jogo: as pastas `exefs` e `romfs`, ou um ficheiro `.nup`.
  Se puderes, usa a versão 3.0.0: na 2.0.1a não há mods, nem separadores extra no
  menu Settings do jogo, nem atualizações na consola
- As chaves da tua consola (`prod.keys`)
- Um PC com Windows x64 (Linux no WSL2 é a alternativa), Linux, ou um Mac com Apple silicon
- Uma forma de copiar ficheiros para o cartão SD: uma aplicação de FTP na
  Switch, USB ou um leitor de cartões
- ffmpeg, um programa gratuito que a aplicação usa para reduzir os vídeos do
  Pokopia: vê o [guia de vídeos](docs/movies.md) (cerca de 5 minutos). No
  Windows, o PKP1.2.2 e mais recentes trazem o seu próprio ffmpeg: salta este
  passo aí.


<a id="quick-start"></a>
### Início rápido

1. Transfere a aplicação de PC em [Releases](../../releases/latest) ou no
   [guia de instalação](https://pkp2nx.com/install):
   `PKP2NX-windows-x86_64.zip` (Windows), `PKP2NX-x86_64.AppImage` (Linux) ou
   `PKP2NX-macos-arm64.zip` (Mac com Apple silicon). Abre-a (notas para cada
   sistema abaixo).
2. Em **Setup**, escolhe o teu ficheiro de chaves.
3. Em **Console**, escolhe como chegar ao cartão SD (FTP, USB ou uma pasta do
   cartão SD) e testa a ligação.
4. Em **Games** (**Dump** a partir do PKP1.4-pre2), abre o teu jogo e segue os passos: escolhe o dump, gera o
   título, gera o pacote de shaders e o pacote de vídeos, copia tudo para a
   consola. O pacote de vídeos precisa do ffmpeg: o
   **[guia de vídeos](docs/movies.md)** mostra como o obter (no Windows, o
   PKP1.2.2 e mais recentes trazem o seu próprio).
5. Na Switch, instala `/switch/pkp2nx/install/<Name>.nsp` com o teu instalador
   de NSP (numa instalação feita antes do PKP1.2, `/switch/ounce2nx/install/`
   até a pasta ser renomeada). Depois inicia o jogo a partir do ecrã principal.

As definições de cada jogo estão na aplicação **PKP2NX** no menu de homebrew; a
partir do PKP1.2, a mesma aplicação instala as atualizações seguintes
(**System → Updates**). Novo em custom firmware? Lê primeiro o
**[guia de configuração para principiantes](docs/setup-guide.md)** (em inglês).
Para trazer um save de um emulador, de uma versão de PC ou de outra consola:
**[Moving your save](docs/save-transfer.md)**. Para copiar os ficheiros à mão:
[docs/usage.md](docs/usage.md#copying-by-hand).
Pacotes de idioma da comunidade (traduções de fãs, não testados pelo
PKP2NX, não incluídos): [docs/language-packs.md](docs/language-packs.md) (em inglês).

<details>
<summary><strong>Notas para Windows</strong></summary>

1. Transfere `PKP2NX-windows-x86_64.zip` em [Releases](../../releases) e
   extrai-o para um caminho simples, só com caracteres ASCII (por exemplo
   `C:\PKP2NX`, sem espaços nem acentos no caminho).
2. Executa `bin\pkp2nx-gui.exe`. Se o Windows Defender SmartScreen avisar sobre
   uma aplicação não assinada, clica em **Mais informações** -> **Executar mesmo assim**.
3. Usa **FTP**, **USB (MTP)** ou uma **pasta do cartão SD** em **Console**.

</details>

<details>
<summary><strong>Windows através do WSL2 (alternativa)</strong></summary>

Se a aplicação de Windows te der problemas, corre o AppImage de Linux no WSL2
com Ubuntu.

- A janela precisa dos controladores OpenGL:
  `sudo apt install libgl1-mesa-dri`
- As janelas de ficheiros precisam do zenity: `sudo apt install zenity`. Sem
  ele, escreves o caminho. Um caminho do Windows como `D:\switch\prod.keys`
  também funciona.
- Recodificar os vídeos precisa do ffmpeg: `sudo apt install ffmpeg` ([guia de vídeos](docs/movies.md))
- O WSL2 recebe metade da memória do teu PC. Se a geração do pacote de shaders
  ficar sem memória, dá mais memória ao WSL2 nas definições do WSL e
  reinicia-o com `wsl --shutdown`.
- Guarda o teu dump no sistema de ficheiros do Linux, por exemplo na tua pasta
  pessoal. Ler de `/mnt/c` é lento.
- A cópia por USB foi testada no Linux, não no WSL2.

</details>

<details>
<summary><strong>Notas para Linux</strong></summary>

Torna o AppImage executável uma vez e depois abre-o:

```bash
chmod +x PKP2NX-x86_64.AppImage
./PKP2NX-x86_64.AppImage
```

</details>

<details>
<summary><strong>Notas para macOS (Apple silicon)</strong></summary>

> Precisa de um Mac com Apple silicon (arm64) com macOS 13 ou mais recente. A
> transferência para Mac pode chegar um pouco depois dos ficheiros de Windows
> e Linux, quando o GitHub não tem uma máquina Mac livre. Ainda ninguém
> reportou o uso num Mac real: os relatórios são bem-vindos.

1. Transfere `PKP2NX-macos-arm64.zip` em [Releases](../../releases) e
   descomprime-o (o `PKP2NX.app` fica em `~/Downloads` ou `/Applications`).
2. Como a aplicação só tem assinatura ad-hoc, limpa a quarentena do macOS uma
   vez no Terminal antes de a abrir pela primeira vez:

   ```bash
   xattr -cr ~/Downloads/PKP2NX.app
   ```

   *(Se moveste o `PKP2NX.app` para `/Applications`, corre
   `xattr -cr /Applications/PKP2NX.app`.)*
3. Abre o `PKP2NX.app`. Usa **FTP** ou uma **pasta do cartão SD** em
   **Console** (o macOS não tem controlador MTP próprio para cópia por USB).

</details>


## Perguntas frequentes

**Como atualizo o PKP2NX?**
Abre a aplicação PKP2NX no menu de homebrew e vai a **System → Updates**.
Instala atualizações assinadas sem o PC. Se vens do PKP1.1, instala primeiro o
PKP1.2 uma vez com a aplicação de PC. **O PKP1.3 é a exceção:** precisa da
aplicação de PC uma vez para gerar o título outra vez
([Atualizar para o PKP1.3](#updating-to-pkp13)).

**Tenho de fazer alguma coisa para o PKP1.3?**
Sim, uma vez: gera o título outra vez com a aplicação de PC e volta a
instalá-lo, para que o teu save possa passar dos 64 MiB. O teu save é mantido.
Passos para cada caso: [Atualizar para o PKP1.3](#updating-to-pkp13).

**O meu save falhou com "not enough free storage space".**
É o limite de 64 MiB que o PKP1.3 remove ([#5](../../issues/5)). Faz uma cópia
de segurança com o JKSV, depois atualiza e gera o título outra vez como acima.

**Uma atualização piorou as coisas. Como volto atrás?**
**System → Updates → Undo last update** repõe os ficheiros anteriores, até
carregares em **Keep this update**. Se a aplicação de definições nem sequer
abrir, abre a aplicação separada **PKP2NX Rescue** no menu de homebrew.

**O jogo mostra um ecrã preto e volta ao menu Home.**
Desde o PKP1.2.1, a Switch avisa quando faltam ficheiros do jogo no cartão SD:
volta a correr **Copy to the console** na aplicação de PC. Se o ecrã fica
apenas preto, a consola ainda não tem pacote de shaders: gera-o e copia-o.

**O relógio do jogo ou um evento começa com horas de diferença.**
Define a linha **Time zone** no separador Time do menu Mods para o fuso
horário da tua consola (PKP1.2 e mais recentes, versão 3.0.0 do jogo).

**Funciona na base? Numa OLED?**
Nenhum dos dois foi testado. Foi testado em modo portátil numa Switch V1 e
numa Switch Lite.

**Funciona no firmware original?**
Não. O jogo é instalado como um NSP não assinado, que precisa do Atmosphère
com patches de assinatura.

**Porque preciso das chaves da minha consola?**
Apenas para empacotar o título (NSP) no teu PC. Nunca partilhes as tuas chaves.

**Onde arranjo o jogo, as chaves ou um dump?**
Aqui não. Usa apenas dumps de jogos que tens, numa consola que é tua. Pedidos
de ficheiros do jogo, chaves ou dumps são fechados.

**O que é o PKPal, e funciona com o PKP2NX?**
O PKPal é um projeto separado da mesma pessoa, para Linux, Android, Windows e
macOS. Os dois funcionam em conjunto: o PKPal aceita saves normais do PKP2NX
(faz primeiro uma cópia de segurança do save), e a partir do PKP1.4-pre1 e do
PKPal 1.0.0-pre1 podem visitar-se por Link Play na rede de casa. Testado entre
uma Switch V1 e um telemóvel Android, nos dois sentidos, com uma versão de
desenvolvimento. Só precisas do que serve para o aparelho em que jogas. Em que
se baseia o PKPal, e o site dele:
[PKPal na página de ajuda](https://pkp2nx.com/help#faq-14-pkpal) (em inglês).

Mais respostas: [Ajuda e perguntas frequentes no site](https://pkp2nx.com/help) e
[docs/faq.md](docs/faq.md) (em inglês).


## Aviso legal

Usa apenas dumps de jogos que tens, numa consola que é tua.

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
