<!-- i18n source: 3ad0a0e883eeca9bff7334d652aeec227331785895409fccfb1410a126e381b8 -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/badge/release-latest-2ea44f)](../../releases/latest)
[![Downloads](https://img.shields.io/badge/downloads-all%20releases-blue)](../../releases)
[![Star this project](https://img.shields.io/badge/%E2%98%86-star%20this%20project-gold)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> Ini adalah terjemahan bagian [README bahasa Inggris](README.md) yang ditujukan untuk pemain. Jika ada perbedaan, teks bahasa Inggris yang berlaku. Bagian teknis (build, mod, detail teknis, kredit, lisensi) hanya ada di [README bahasa Inggris](README.md).

PKP2NX menjalankan **Pokopia** secara native di Switch 1, dari dump
game milikmu sendiri. Proyek ini berawal dari [Ounce2NX](https://github.com/traumzip/Ounce2NX)
karya traumzip, dibuat khusus untuk Pokopia (3.0.0 dan 2.0.1a), dan menambahkan Link Play
di Switch 1 (`ldn_mitm`), Cloud Islands di jaringan lokal yang kamu host
sendiri, mod (3.0.0), editor save, dan pembaruan langsung dari konsol. Event di dalam
game juga berjalan, dan perjalanan waktu di menu Settings milik game (3.0.0) bahkan bisa
membawamu ke event yang sudah lewat. Kamu harus memiliki game ini dan
menyediakan dump sendiri; tidak ada data game yang disertakan.

**Rilis terbaru: [PKP1.3.2](../../releases/latest)** ·
**Situs: [pkp2nx.com](https://pkp2nx.com/)** ·
**[Laporkan bug](../../issues)**

Kalau PKP2NX berjalan di tempatmu, **beri bintang pada proyek ini** (tombol
☆ Star di kanan atas halaman ini). Gratis, dan membantu pemain Pokopia lain
menemukan PKP2NX.


## Situs

| Halaman | Isinya |
|---|---|
| [Panduan instalasi](https://pkp2nx.com/install) | Langkah demi langkah, dan daftar unduhan setiap rilis |
| [Persyaratan](https://pkp2nx.com/requirements) | Apa yang kamu perlukan di konsol dan PC |
| [Fitur](https://pkp2nx.com/features) | Apa yang ditambahkan PKP2NX, dengan gambar aplikasi pengaturan |
| [Panduan game Pokopia](https://pkp2nx.com/guide) | Panduan pemain gratis: skill, habitat, crafting, makanan, event |
| [Bantuan dan FAQ](https://pkp2nx.com/help) | Jawaban untuk pertanyaan dan masalah umum |
| [Performa](https://pkp2nx.com/performance) | Semua hasil pengukuran, dengan grafik dan pengaturan yang dipakai |
| [Pengujian](https://pkp2nx.com/testing) | Tes yang bisa diulang di konsolmu, dan cara melaporkannya |


<a id="whats-new-in-pkp131"></a>
## Komunitas

Bergabunglah dengan Discord NX2NX1 di [discord.pkp2nx.com](https://discord.pkp2nx.com): server untuk belajar dan meneliti cara memporting game NX2 (Switch 2) ke NX1 (Switch 1), terutama untuk fork Ounce2NX seperti proyek ini. Laporan bug, hasil pengujian, dan pameran fork dipersilakan. Kamu memerlukan salinan game milikmu sendiri yang diperoleh secara legal. File game, kunci, dump, dan permintaan pembajakan tidak diizinkan di sana.

### Bantu PKP2NX berkembang

- **Gabung ke Discord** untuk bantuan instalasi, pengumuman versi baru, dan pemain lain untuk diajak bicara.
- **Beri bintang pada proyek ini** di GitHub (tombol ☆ Star di kanan atas halaman ini).
- **Beri tahu teman** yang main Pokopia di Switch 1: kirimkan [pkp2nx.com](https://pkp2nx.com/).
- **Tunjukkan buatanmu:** tangkapan layar atau klip pulaumu yang berjalan di PKP2NX, di Discord.
- **Kirim hasil tes atau laporan bug** ([caranya](https://pkp2nx.com/testing)). Setiap laporan membuat versi berikutnya lebih baik.

## Yang baru di PKP1.3.2

PKP1.3.2 terpasang di Switch (aplikasi PKP2NX, **System → Updates**) atau
dengan aplikasi desktop, tanpa perlu membangun ulang apa pun. Masih di
PKP1.2.3 atau lebih lama? Lakukan dulu sekali [langkah PKP1.3](#updating-to-pkp13)
dengan aplikasi desktop, agar save-mu bisa bertambah besar.

- **Paket bahasa komunitas:** terjemahan penggemar yang dibuat sebagai mod RomFS
  bisa disalin ke folder `langpack` game. PKP2NX tidak menyertakan
  terjemahan. Lihat [docs/language-packs.md](docs/language-packs.md).
- **Mystery Gift dari file hadiahmu sendiri**, dengan Online events aktif.
  PKP2NX tidak berisi hadiah.
- **Copy to the console memeriksa dump dulu** dan menolak dump yang
  penyalinannya tidak pernah selesai ([#2](../../issues/2)).
- **Tab Testing** ([#4](../../issues/4)): Learn all moves juga membuka Jump,
  Dive, dan boost makanan; baris baru **Unlock emotes and photo styles** dan
  **Complete the catalog** (resep, Pokédex, habitat, memasak). Cadangkan
  save-mu dulu.
- **Tautan komunitas** ke server Discord di kedua aplikasi.

Belum ada satu pun yang dicoba di konsol oleh pengembang PKP2NX: pemain yang
mengujinya. Jika ada masalah, kirimkan log-mu.

Daftar lengkap (bahasa Inggris): [CHANGELOG.md](CHANGELOG.md#pkp132).

<a id="updating-to-pkp13"></a>
## Memperbarui ke PKP1.3

PKP1.3 membuat save-mu bisa bertambah besar sesuai kebutuhan game, tidak lagi
berhenti di 64 MiB, yang menjadi penyebab penyimpanan gagal saat save penuh
([#5](../../issues/5)). Ukuran baru ini adalah bagian dari title yang
terpasang, jadi **build ulang title sekali dan pasang lagi**. Save-mu tetap
aman. Tetap buat cadangan dengan **JKSV** dulu.

| Kamu memakai | Lakukan ini |
|---|---|
| **Aplikasi desktop 1.2.3 atau lebih baru** (Windows, Linux, Mac) | Buka aplikasi dan terima pembaruannya. Buka **Games → Pokopia** (**Dump** mulai PKP1.4-pre2), build **title** (tampil sebagai belum selesai), tekan **Copy the title only**, lalu pasang `/switch/pkp2nx/install/Pokopia.nsp` di Switch dengan installer NSP-mu. |
| **Aplikasi desktop lebih lama dari 1.2.3** | Unduh aplikasi dari [Releases](../../releases/latest), buka, lalu ikuti langkah yang sama. |
| **Hanya Switch** (System → Updates) | Switch memberi tahu bahwa pembaruan ini perlu PC: lakukan langkah aplikasi desktop sekali. Pembaruan berikutnya kembali terpasang dari Switch. |
| **Baris perintah** | `git pull`, `make game PROFILE=games/pokopia`, `sdftp.py push-settings` dan `push-game games/pokopia`, lalu pasang title-nya. |
| **Baru memakai PKP2NX** | Tidak ada langkah tambahan: [Mulai cepat](#quick-start) sudah mem-build title dengan perbaikan ini. |


## Yang baru di PKP1.3

- **Save-mu bisa bertambah besar** sesuai kebutuhan game (lihat di atas), dan
  memori yang dipakai saat memuat dan menyimpan lebih sedikit.
- **Tab Testing** di **Settings** milik game tetap ada, **mati secara
  bawaan**: nyalakan **Testing features** untuk melihatnya. Building time
  skip, Finish crafting now, Auto-stack, Weather, Text
  speed, Time of day, Faster walking, Complete item list, Learn all moves, Max
  friendship, Unlock emotes and photo styles, Complete the catalog, Longer days, dan Add an item. Buat cadangan dengan JKSV sebelum
  memakainya, dan kirim log-mu (`/switch/pkp2nx/games/pokopia/logs/last.log`)
  bersama laporan.
- **Editor save:** roda jurus dan roda reaksi, Dive dan bonus makanan, serta
  membuka entri katalog satu per satu.
- Perbaikan: Text speed, Faster walking, dan Longer days sekarang di-build dan
  dinyalakan dengan benar; deteksi ffmpeg di Mac ([#3](../../issues/3)); salinan
  lewat FTP tidak lagi berhenti di "File exists".

Daftar lengkap (bahasa Inggris): [CHANGELOG.md](CHANGELOG.md#pkp13).


### Yang kamu perlukan

- Switch 1 dengan Atmosphère, patch tanda tangan, dan installer NSP
- Firmware: PKP2NX diuji pada versi 22.5.0. Pada satu-satunya konsol yang kami
  coba dengan 19.0.1, gamenya tidak mau mulai
- Dump game milikmu sendiri: folder `exefs` dan `romfs`, atau file `.nup`.
  Gunakan versi 3.0.0 jika bisa: pada 2.0.1a tidak ada mod, tab tambahan di menu
  Settings milik game, maupun pembaruan langsung dari konsol
- Kunci konsolmu (`prod.keys`)
- PC dengan Windows x64 (Linux di WSL2 sebagai cadangan), Linux, atau Mac dengan Apple silicon
- Cara menyalin file ke kartu SD: aplikasi FTP di Switch, USB, atau pembaca
  kartu
- ffmpeg, program gratis yang dipakai aplikasi untuk mengecilkan video
  Pokopia: lihat [panduan video](docs/movies.md) (sekitar 5 menit). Di Windows,
  PKP1.2.2 dan yang lebih baru sudah membawa ffmpeg sendiri: lewati langkah ini.


<a id="quick-start"></a>
### Mulai cepat

1. Unduh aplikasi desktop dari [Releases](../../releases/latest) atau
   [panduan instalasi](https://pkp2nx.com/install):
   `PKP2NX-windows-x86_64.zip` (Windows), `PKP2NX-x86_64.AppImage` (Linux),
   atau `PKP2NX-macos-arm64.zip` (Mac dengan Apple silicon). Buka aplikasinya
   (catatan untuk tiap sistem ada di bawah).
2. Di **Setup**, pilih file kuncimu.
3. Di **Console**, pilih cara menjangkau kartu SD (FTP, USB, atau folder kartu
   SD) dan uji koneksinya.
4. Di **Games** (**Dump** mulai PKP1.4-pre2), buka game-mu dan ikuti langkahnya: pilih dump, build title,
   build paket shader dan paket video, salin semuanya ke konsol. Paket video
   memerlukan ffmpeg: **[panduan video](docs/movies.md)** menjelaskan cara
   mendapatkannya (di Windows, PKP1.2.2 dan yang lebih baru sudah membawanya).
5. Di Switch, pasang `/switch/pkp2nx/install/<Name>.nsp` dengan installer
   NSP-mu (pada instalasi yang dibuat sebelum PKP1.2,
   `/switch/ounce2nx/install/` sampai foldernya diganti nama). Lalu jalankan
   game dari menu HOME.

Pengaturan setiap game ada di aplikasi **PKP2NX** di menu homebrew; mulai
PKP1.2, aplikasi yang sama juga memasang pembaruan berikutnya
(**System → Updates**). Baru mengenal custom firmware? Baca dulu
**[panduan penyiapan untuk pemula](docs/setup-guide.md)** (bahasa Inggris).
Memindahkan save dari emulator, versi PC, atau konsol lain:
**[Moving your save](docs/save-transfer.md)**. Menyalin file sendiri:
[docs/usage.md](docs/usage.md#copying-by-hand).
Paket bahasa dari komunitas (terjemahan penggemar, belum diuji PKP2NX,
tidak disertakan): [docs/language-packs.md](docs/language-packs.md) (bahasa Inggris).

<details>
<summary><strong>Catatan Windows</strong></summary>

1. Unduh `PKP2NX-windows-x86_64.zip` dari [Releases](../../releases) dan
   ekstrak ke path sederhana yang hanya berisi karakter ASCII (misalnya
   `C:\PKP2NX`, tanpa spasi atau karakter non-ASCII di path).
2. Jalankan `bin\pkp2nx-gui.exe`. Jika Windows Defender SmartScreen
   memperingatkan aplikasi tanpa tanda tangan, klik **More info** -> **Run anyway**.
3. Gunakan **FTP**, **USB (MTP)**, atau **folder kartu SD** di **Console**.

</details>

<details>
<summary><strong>Windows lewat WSL2 (cadangan)</strong></summary>

Kalau aplikasi Windows bermasalah, jalankan AppImage Linux di WSL2 dengan
Ubuntu.

- Jendela aplikasi memerlukan driver OpenGL:
  `sudo apt install libgl1-mesa-dri`
- Dialog file memerlukan zenity: `sudo apt install zenity`. Tanpa zenity, kamu
  mengetik path-nya. Path Windows seperti `D:\switch\prod.keys` juga bisa.
- Encode ulang video memerlukan ffmpeg: `sudo apt install ffmpeg` ([panduan video](docs/movies.md))
- WSL2 mendapat setengah dari memori PC-mu. Jika build paket shader kehabisan
  memori, beri WSL2 lebih banyak di pengaturan WSL lalu mulai ulang dengan
  `wsl --shutdown`.
- Simpan dump-mu di sistem file Linux, misalnya di folder home. Membaca dari
  `/mnt/c` lambat.
- Penyalinan lewat USB sudah diuji di Linux, belum di WSL2.

</details>

<details>
<summary><strong>Catatan Linux</strong></summary>

Jadikan AppImage bisa dijalankan sekali, lalu jalankan:

```bash
chmod +x PKP2NX-x86_64.AppImage
./PKP2NX-x86_64.AppImage
```

</details>

<details>
<summary><strong>Catatan macOS (Apple silicon)</strong></summary>

> Memerlukan Mac dengan Apple silicon (arm64) dan macOS 13 atau lebih baru.
> Unduhan Mac bisa muncul sedikit lebih lambat dari file Windows dan Linux,
> saat GitHub tidak punya mesin build Mac yang kosong. Belum ada yang
> melaporkan pemakaian di Mac sungguhan: laporan sangat diterima.

1. Unduh `PKP2NX-macos-arm64.zip` dari [Releases](../../releases) dan ekstrak
   (`PKP2NX.app` akan ada di `~/Downloads` atau `/Applications`).
2. Karena aplikasi hanya memakai tanda tangan ad-hoc, hapus karantina macOS
   sekali lewat Terminal sebelum membukanya pertama kali:

   ```bash
   xattr -cr ~/Downloads/PKP2NX.app
   ```

   *(Jika kamu memindahkan `PKP2NX.app` ke `/Applications`, jalankan
   `xattr -cr /Applications/PKP2NX.app` sebagai gantinya.)*
3. Buka `PKP2NX.app`. Gunakan **FTP** atau **folder kartu SD** di **Console**
   (macOS tidak punya driver MTP bawaan untuk penyalinan lewat USB).

</details>


## FAQ

**Bagaimana cara memperbarui PKP2NX?**
Buka aplikasi PKP2NX di menu homebrew, lalu **System → Updates**. Aplikasi ini
memasang pembaruan bertanda tangan tanpa PC. Jika kamu datang dari PKP1.1,
pasang dulu PKP1.2 sekali dengan aplikasi desktop. **PKP1.3 adalah
pengecualian:** perlu aplikasi desktop sekali untuk mem-build ulang title
([Memperbarui ke PKP1.3](#updating-to-pkp13)).

**Apakah saya perlu melakukan sesuatu untuk PKP1.3?**
Ya, sekali: build ulang title dengan aplikasi desktop dan pasang lagi, supaya
save-mu bisa melewati 64 MiB. Save-mu tetap aman. Langkah untuk setiap kasus:
[Memperbarui ke PKP1.3](#updating-to-pkp13).

**Penyimpanan gagal dengan pesan "not enough free storage space".**
Itu batas 64 MiB yang dihapus PKP1.3 ([#5](../../issues/5)). Buat cadangan
dengan JKSV, lalu perbarui dan build ulang title seperti di atas.

**Pembaruan membuat keadaan lebih buruk. Bagaimana cara kembali?**
**System → Updates → Undo last update** mengembalikan file sebelumnya, selama
kamu belum menekan **Keep this update**. Jika aplikasi pengaturan sama sekali
tidak mau terbuka, buka aplikasi terpisah **PKP2NX Rescue** di menu homebrew.

**Game menampilkan layar hitam lalu kembali ke menu HOME.**
Sejak PKP1.2.1, Switch memberi tahu jika ada file game yang hilang di kartu SD:
jalankan lagi **Copy to the console** di aplikasi desktop. Jika layarnya hanya
tetap hitam, konsol belum punya paket shader: build lalu salin.

**Jam game atau sebuah event mulai dengan selisih beberapa jam.**
Atur baris **Time zone** di tab Time pada menu Mods ke zona waktu konsolmu
(PKP1.2 dan yang lebih baru, versi game 3.0.0).

**Apakah jalan saat di-dock? Di OLED?**
Keduanya belum diuji. Sudah diuji dalam mode genggam di Switch V1 dan Switch
Lite.

**Apakah jalan di firmware bawaan?**
Tidak. Game dipasang sebagai NSP tanpa tanda tangan, yang memerlukan
Atmosphère dengan patch tanda tangan.

**Kenapa saya perlu kunci konsol saya?**
Hanya untuk mengemas title (NSP) di PC-mu. Jangan pernah membagikan kuncimu.

**Di mana saya bisa mendapatkan game, kunci, atau dump?**
Tidak di sini. Gunakan hanya dump dari game yang kamu miliki, di konsol milikmu
sendiri. Permintaan file game, kunci, atau dump akan ditutup.

**Apa itu PKPal, dan apakah bisa dipakai bersama PKP2NX?**
PKPal adalah proyek terpisah dari pengembang yang sama, untuk Linux, Android,
Windows, dan macOS. Keduanya bisa dipakai bersama: PKPal mendukung save standar
dari PKP2NX (cadangkan dulu save-mu), dan mulai PKP1.4-pre1 dan PKPal 1.0.0-pre1
kalian bisa saling berkunjung lewat Link Play di jaringan rumah. Sudah diuji
antara Switch V1 dan ponsel Android, dua arah, dengan versi pengembangan. Kamu
hanya perlu yang sesuai dengan perangkat tempatmu bermain. PKPal berbasis apa,
dan situsnya: [PKPal di halaman bantuan](https://pkp2nx.com/help#faq-14-pkpal) (bahasa Inggris).

Jawaban lain: [Bantuan dan FAQ di situs](https://pkp2nx.com/help) dan
[docs/faq.md](docs/faq.md) (bahasa Inggris).


## Legal

Gunakan hanya dump dari game yang kamu miliki, di konsol milikmu sendiri.

PKP2NX tidak berisi file game, kunci, sertifikat, atau kode Nintendo. Kuncimu
tetap di PC-mu dan hanya dipakai untuk mengemas title. Apa yang kamu build dari
dump-mu (title, paket shader, paket video) berisi data game, jadi jangan
dibagikan.

Dukungan Cloud Islands yang kamu host sendiri hanya untuk bermain di jaringan
lokal pribadi, di perangkat yang kamu kendalikan; fitur ini tidak terhubung ke
layanan online resmi Nintendo dan tidak mengakali banned konsol. Tetap blokir
server Nintendo di emuMMC (`127.0.0.1 *nintendo*`).

Pertanyaan tentang cara mendapatkan game, kunci, atau dump akan ditutup.

PKP2NX adalah proyek independen. Proyek ini tidak berafiliasi dengan, didukung
oleh, atau disponsori oleh Nintendo, Creatures Inc., GAME FREAK inc., atau The
Pokémon Company. Nintendo Switch adalah merek dagang Nintendo. Pokémon, Pokopia,
serta nama game dan perusahaan lain adalah merek dagang pemiliknya masing-masing;
nama-nama itu dipakai di sini hanya untuk menyebutkan game apa yang didukung
PKP2NX. Tangkapan layar menampilkan layar pengaturan milik PKP2NX sendiri, yang
digambar dengan font open source; tidak ada gambar dari game di dalamnya.
