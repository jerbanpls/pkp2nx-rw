<!-- i18n source: 3ad0a0e883eeca9bff7334d652aeec227331785895409fccfb1410a126e381b8 -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/badge/release-latest-2ea44f)](../../releases/latest)
[![Downloads](https://img.shields.io/badge/downloads-all%20releases-blue)](../../releases)
[![Star this project](https://img.shields.io/badge/%E2%98%86-star%20this%20project-gold)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> Esta é uma tradução das partes do [README em inglês](README.md) voltadas para jogadores. Se algo for diferente, vale o texto em inglês. As partes técnicas (compilar, mods, detalhes técnicos, créditos, licença) estão só no [README em inglês](README.md).

O PKP2NX roda **Pokopia** de forma nativa no Switch 1, a partir do
seu próprio dump do jogo. Nasceu a partir do [Ounce2NX](https://github.com/traumzip/Ounce2NX),
de traumzip, é feito só para o Pokopia (3.0.0 e 2.0.1a) e adiciona Link Play no Switch 1
(`ldn_mitm`), Cloud Islands na rede local hospedadas por você, mods (3.0.0), um editor
de saves e atualizações pelo console. Os eventos do jogo também funcionam, e a
viagem no tempo no próprio menu Settings do jogo (3.0.0) pode até levar você a eventos
passados. Você precisa ter o jogo e fornecer seu próprio dump; nenhum dado do
jogo está incluído.

**Versão mais recente: [PKP1.3.2](../../releases/latest)** ·
**Site: [pkp2nx.com](https://pkp2nx.com/)** ·
**[Relatar um bug](../../issues)**

Se o PKP2NX funciona para você, **dê uma estrela ao projeto** (o botão ☆ Star
no canto superior direito desta página). É grátis e ajuda outros jogadores de
Pokopia a encontrar o PKP2NX.


## Site

| Página | O que tem nela |
|---|---|
| [Guia de instalação](https://pkp2nx.com/install) | Passo a passo e a lista de downloads de cada versão |
| [Requisitos](https://pkp2nx.com/requirements) | O que você precisa no console e no PC |
| [Recursos](https://pkp2nx.com/features) | O que o PKP2NX adiciona, com imagens do app de configurações |
| [Guia do jogo Pokopia](https://pkp2nx.com/guide) | Um guia grátis para jogadores: habilidades, habitats, criação, comida, eventos |
| [Ajuda e perguntas frequentes](https://pkp2nx.com/help) | Respostas para dúvidas e problemas comuns |
| [Desempenho](https://pkp2nx.com/performance) | Todos os testes medidos, com gráficos e as configurações usadas |
| [Testes](https://pkp2nx.com/testing) | Testes para repetir no seu console e como relatar |


<a id="whats-new-in-pkp131"></a>
## Comunidade

Entre no Discord NX2NX1 em [discord.pkp2nx.com](https://discord.pkp2nx.com): um servidor de estudo e pesquisa sobre portar jogos do NX2 (Switch 2) para o NX1 (Switch 1), principalmente para forks do Ounce2NX como este. Relatos de bugs, resultados de testes e apresentações de forks são bem-vindos. Você precisa da sua própria cópia do jogo, obtida legalmente. Arquivos do jogo, chaves, dumps e pedidos de pirataria não são permitidos lá.

### Ajude o PKP2NX a crescer

- **Entre no Discord** para ajuda com a instalação, avisos de novas versões e outros jogadores para conversar.
- **Dê uma estrela ao projeto** no GitHub (o botão ☆ Star no canto superior direito desta página).
- **Conte a um amigo** que joga Pokopia no Switch 1: mande o link [pkp2nx.com](https://pkp2nx.com/).
- **Mostre o que você fez:** uma captura ou um vídeo da sua ilha rodando no PKP2NX, no Discord.
- **Envie um resultado de teste ou um relato de erro** ([como](https://pkp2nx.com/testing)). Cada relato melhora a próxima versão.

## Novidades do PKP1.3.2

O PKP1.3.2 é instalado no Switch (app PKP2NX, **System → Updates**) ou pelo
app de desktop, sem precisar gerar nada de novo. Ainda está no PKP1.2.3 ou
anterior? Faça antes, uma vez, os [passos do PKP1.3](#updating-to-pkp13) com o
app de desktop, para que seu save possa crescer.

- **Pacotes de idioma da comunidade:** uma tradução de fãs feita como mod de
  RomFS pode ser copiada para a pasta `langpack` do jogo. O PKP2NX não inclui
  traduções. Veja [docs/language-packs.md](docs/language-packs.md).
- **Mystery Gift com seus próprios arquivos de presente**, com Online events
  ligado. O PKP2NX não contém presentes.
- **Copy to the console confere o dump primeiro** e recusa um cuja cópia
  nunca terminou ([#2](../../issues/2)).
- **Aba Testing** ([#4](../../issues/4)): Learn all moves também desbloqueia
  Jump, Dive e os bônus de comida; linhas novas **Unlock emotes and photo
  styles** e **Complete the catalog** (receitas, Pokédex, habitats,
  culinária). Faça backup do seu save antes.
- **Link da comunidade** para o servidor do Discord nos dois apps.

Os desenvolvedores do PKP2NX ainda não testaram nada disso em um console: os
jogadores testam. Se algo der errado, envie seu log.

Lista completa (em inglês): [CHANGELOG.md](CHANGELOG.md#pkp132).

<a id="updating-to-pkp13"></a>
## Atualizar para o PKP1.3

O PKP1.3 deixa seu save crescer conforme o jogo precisa, em vez de parar em
64 MiB, a causa dos saves que falhavam quando ficavam cheios ([#5](../../issues/5)).
Os novos tamanhos fazem parte do título instalado, então **gere o título de
novo uma vez e instale outra vez**. Seu save é mantido. Mesmo assim, faça
backup com o **JKSV** antes.

| Você usa | Faça isto |
|---|---|
| **App de PC 1.2.3 ou mais novo** (Windows, Linux, Mac) | Abra o app e aceite a atualização. Abra **Games → Pokopia** (**Dump** a partir do PKP1.4-pre2), gere o **title** (ele aparece como não feito), pressione **Copy the title only** e instale `/switch/pkp2nx/install/Pokopia.nsp` no Switch com seu instalador de NSP. |
| **App de PC mais antigo que 1.2.3** | Baixe o app em [Releases](../../releases/latest), abra e siga os mesmos passos. |
| **Só o Switch** (System → Updates) | Ele avisa que esta atualização precisa do PC: faça uma vez os passos do app de PC. As próximas atualizações voltam a ser instaladas pelo Switch. |
| **Linha de comando** | `git pull`, `make game PROFILE=games/pokopia`, `sdftp.py push-settings` e `push-game games/pokopia`, depois instale o título. |
| **Novo no PKP2NX** | Nada a mais: o [Início rápido](#quick-start) já gera o título com a correção. |


## Novidades do PKP1.3

- **Seu save pode crescer** conforme o jogo precisa (veja acima), e menos
  memória é usada ao carregar e salvar.
- **A aba Testing** no próprio **Settings** do jogo continua, **desligada por
  padrão**: ative **Testing features** para vê-la. Building time skip, Finish
  crafting now, Auto-stack, Weather, Text speed, Time of
  day, Faster walking, Complete item list, Learn all moves, Max friendship, Unlock emotes and photo styles, Complete the catalog,
  Longer days e Add an item. Faça backup com o JKSV antes de usar, e envie
  seu log (`/switch/pkp2nx/games/pokopia/logs/last.log`) junto com os relatos.
- **Editor de saves:** rodas de golpes e de reações, Dive e bônus de comida, e
  desbloqueio de itens avulsos do catálogo.
- Correções: Text speed, Faster walking e Longer days agora são compilados e
  ativados corretamente; detecção do ffmpeg no Mac ([#3](../../issues/3)); as
  cópias por FTP não param mais em "File exists".

Lista completa (em inglês): [CHANGELOG.md](CHANGELOG.md#pkp13).


### O que você precisa

- Um Switch 1 com Atmosphère, patches de assinatura e um instalador de NSP
- Firmware: o PKP2NX é testado na versão 22.5.0. No único console que testamos
  com a 19.0.1, o jogo não iniciou
- Seu próprio dump do jogo: as pastas `exefs` e `romfs`, ou um arquivo `.nup`.
  Se puder, use a versão 3.0.0: na 2.0.1a não há mods, nem abas extras no menu
  Settings do jogo, nem atualizações pelo console
- As chaves do seu console (`prod.keys`)
- Um PC com Windows x64 (Linux no WSL2 é a alternativa), Linux, ou um Mac com Apple silicon
- Um jeito de copiar arquivos para o cartão SD: um app de FTP no Switch, USB ou
  um leitor de cartão
- ffmpeg, um programa grátis que o app usa para reduzir os vídeos do Pokopia:
  veja o [guia de vídeos](docs/movies.md) (uns 5 minutos). No Windows, o
  PKP1.2.2 e mais novos já trazem o próprio ffmpeg: pule isso lá.


<a id="quick-start"></a>
### Início rápido

1. Baixe o app de PC em [Releases](../../releases/latest) ou no
   [guia de instalação](https://pkp2nx.com/install):
   `PKP2NX-windows-x86_64.zip` (Windows), `PKP2NX-x86_64.AppImage` (Linux) ou
   `PKP2NX-macos-arm64.zip` (Mac com Apple silicon). Abra o app (notas para
   cada sistema abaixo).
2. Em **Setup**, escolha seu arquivo de chaves.
3. Em **Console**, escolha como acessar o cartão SD (FTP, USB ou uma pasta do
   cartão SD) e teste a conexão.
4. Em **Games** (**Dump** a partir do PKP1.4-pre2), abra seu jogo e siga os passos: escolha o dump, gere o
   título, gere o pacote de shaders e o pacote de vídeos, copie tudo para o
   console. O pacote de vídeos precisa do ffmpeg: o
   **[guia de vídeos](docs/movies.md)** mostra como obtê-lo (no Windows, o
   PKP1.2.2 e mais novos já trazem o próprio).
5. No Switch, instale `/switch/pkp2nx/install/<Name>.nsp` com seu instalador
   de NSP (numa instalação feita antes do PKP1.2, `/switch/ounce2nx/install/`
   até a pasta ser renomeada). Depois abra o jogo pela tela inicial.

As configurações de cada jogo ficam no app **PKP2NX** no menu de homebrew; a
partir do PKP1.2, o mesmo app instala as próximas atualizações
(**System → Updates**). Novo em custom firmware? Leia primeiro o
**[guia de configuração para iniciantes](docs/setup-guide.md)** (em inglês).
Para trazer um save de um emulador, de uma versão de PC ou de outro console:
**[Moving your save](docs/save-transfer.md)**. Para copiar os arquivos à mão:
[docs/usage.md](docs/usage.md#copying-by-hand).
Pacotes de idioma da comunidade (traduções de fãs, não testados pelo
PKP2NX, não incluídos): [docs/language-packs.md](docs/language-packs.md) (em inglês).

<details>
<summary><strong>Notas para Windows</strong></summary>

1. Baixe `PKP2NX-windows-x86_64.zip` em [Releases](../../releases) e extraia
   para um caminho simples, só com caracteres ASCII (por exemplo `C:\PKP2NX`,
   sem espaços nem acentos no caminho).
2. Execute `bin\pkp2nx-gui.exe`. Se o Windows Defender SmartScreen avisar
   sobre um app não assinado, clique em **Mais informações** -> **Executar assim mesmo**.
3. Use **FTP**, **USB (MTP)** ou uma **pasta do cartão SD** em **Console**.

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
3. Abra o `PKP2NX.app`. Use **FTP** ou uma **pasta do cartão SD** em
   **Console** (o macOS não tem driver MTP próprio para cópia por USB).

</details>


## Perguntas frequentes

**Como atualizo o PKP2NX?**
Abra o app PKP2NX no menu de homebrew e vá em **System → Updates**. Ele instala
atualizações assinadas sem o PC. Vindo do PKP1.1, instale primeiro o PKP1.2
uma vez com o app de PC. **O PKP1.3 é a exceção:** ele precisa do app de PC
uma vez para gerar o título de novo ([Atualizar para o PKP1.3](#updating-to-pkp13)).

**Preciso fazer algo para o PKP1.3?**
Sim, uma vez: gere o título de novo com o app de PC e instale outra vez, para
que seu save possa passar de 64 MiB. Seu save é mantido. Passos para cada
caso: [Atualizar para o PKP1.3](#updating-to-pkp13).

**Meu save falhou com "not enough free storage space".**
É o limite de 64 MiB que o PKP1.3 remove ([#5](../../issues/5)). Faça backup
com o JKSV, depois atualize e gere o título de novo como acima.

**Uma atualização piorou as coisas. Como volto atrás?**
**System → Updates → Undo last update** coloca os arquivos anteriores de volta,
até você pressionar **Keep this update**. Se o app de configurações nem abrir,
abra o app separado **PKP2NX Rescue** no menu de homebrew.

**O jogo mostra uma tela preta e volta ao menu Home.**
Desde o PKP1.2.1, o Switch avisa quando faltam arquivos do jogo no cartão SD:
rode **Copy to the console** no app de PC de novo. Se a tela só fica preta, o
console ainda não tem pacote de shaders: gere e copie.

**O relógio do jogo ou um evento começa com horas de diferença.**
Ajuste a linha **Time zone** na aba Time do menu Mods para o fuso horário do
seu console (PKP1.2 e mais novos, versão 3.0.0 do jogo).

**Funciona na dock? Num OLED?**
Os dois não foram testados. Foi testado no modo portátil num Switch V1 e num
Switch Lite.

**Funciona no firmware original?**
Não. O jogo é instalado como um NSP não assinado, que precisa do Atmosphère
com patches de assinatura.

**Por que preciso das chaves do meu console?**
Só para empacotar o título (NSP) no seu PC. Nunca compartilhe suas chaves.

**Onde consigo o jogo, as chaves ou um dump?**
Não aqui. Use só dumps de jogos que você tem, num console que é seu. Pedidos de
arquivos do jogo, chaves ou dumps são fechados.

**O que é o PKPal, e ele funciona com o PKP2NX?**
O PKPal é um projeto separado da mesma pessoa, para Linux, Android, Windows e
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
