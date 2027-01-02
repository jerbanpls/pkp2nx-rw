<!-- i18n source: f6899ace70f65ee94db935d28c67dba46f5e5c7f872a9b0d2dfc8295c9345c7e -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/github/v/release/jerbanpls/pkp2nx-rw?display_name=release&label=release&color=2ea44f)](../../releases/latest)
[![Total downloads](https://img.shields.io/github/downloads/jerbanpls/pkp2nx-rw/total?label=total%20downloads&color=blue)](../../releases)
[![Star this project](https://img.shields.io/github/stars/jerbanpls/pkp2nx-rw?label=%E2%98%86%20stars&color=gold&style=flat)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> Ini adalah terjemahan bagian [README bahasa Inggris](README.md) yang ditujukan untuk pemain. Jika ada perbedaan, teks bahasa Inggris yang berlaku. Bagian teknis (build, mod, detail teknis, kredit, lisensi) hanya ada di [README bahasa Inggris](README.md).

**Mainkan Pokopia di Switch 1 milikmu, dari salinan game milikmu sendiri.** PKP2NX gratis, open source, dan dibuat khusus untuk satu game ini. Kamu harus memiliki game ini dan menyediakan dump sendiri. Tidak ada data game yang disertakan.

**Unduh: [PKP1.5](../../releases/latest)** · **[Mulai cepat](#quick-start)** ·
**[Bantuan di Discord](https://discord.pkp2nx.com)** · **[pkp2nx.com](https://pkp2nx.com/)**

<p align="center">
  <img alt="Logo PKPal2NX" src="docs/img/logo.png" width="640">
</p>

**Di halaman ini:** [Mengapa PKP2NX](#why-pkp2nx) · [Memulai](#getting-started) · [Aplikasi](#the-apps) · [Yang baru](#whats-new-in-pkp15) · [Memperbarui](#updating-to-pkp15) · [Performa](#performance) · [Bantuan dan panduan](#help-and-guides) · [FAQ](#faq)

<a id="why-pkp2nx"></a>
## Mengapa PKP2NX

Semua pekerjaan pada PKP2NX ditujukan untuk Pokopia di Switch 1. Inilah yang kamu dapatkan.

| | Yang kamu dapatkan |
|---|---|
| **Berjalan di Konsol** | Game berjalan langsung di Switch 1 milikmu dan dibuka dari HOME Menu. Tidak ada yang di-streaming. |
| **Mod di Pengaturan Game Itu Sendiri** | Minimap, kamera membangun, bermain sebagai penghuni, dan lebih dari 20 lainnya. Semuanya nonaktif sampai kamu mengaktifkannya, dan **Vanilla Mode** menjaga game persis apa adanya. |
| **Bermain Bersama di Rumah** | Link Play lewat Wi-Fi rumahmu, dan Cloud Islands di servermu sendiri. Keduanya kamu siapkan di aplikasi PKP2NX di Switch. |
| **Menjaga Data Simpananmu** | Cadangkan dan pulihkan di konsol. Editor save (beta) membuat cadangan dulu dan bisa membatalkan setiap perubahan. |
| **Pembaruan yang Bisa Dibatalkan** | Pembaruan bertanda tangan langsung di konsol. **Undo Last Update** dan aplikasi terpisah Rescue mengembalikan versi lama. |
| **Privat Sejak Awal** | Tanpa akun dan tanpa pelacakan. [Apa yang terhubung ke internet, dan kapan (bahasa Inggris)](PRIVACY.md). |
| **Terbuka soal Kecepatan** | Kami menerbitkan hasil pengukuran beserta konsol, clock, dan pengaturan yang dipakai, [baik maupun buruk (bahasa Inggris)](docs/performance.md). |
| **Diuji di Konsol Sungguhan** | Satu Switch V1, satu Switch V2, dan satu Switch Lite. [Apa yang belum kami uji (bahasa Inggris)](docs/known-limits.md). |

<a id="getting-started"></a>
## Memulai

### Yang kamu perlukan

- Switch 1 dengan Atmosphère dan patch tanda tangan
- Firmware 22.5.0, versi yang dipakai untuk menguji PKP2NX. Pada satu-satunya konsol yang kami coba
  dengan 19.0.1, gamenya tidak mau mulai
- Dump game milikmu sendiri: folder `exefs` dan `romfs`, atau file `.nup`. Gunakan versi 3.0.0 jika
  bisa. Mod, tab pengaturan tambahan, dan pembaruan langsung dari konsol tidak berfungsi dengan
  2.0.1a
- Kunci konsolmu (`prod.keys`). Kunci ini tetap di komputermu
- Komputer dengan Windows (64-bit) atau Linux, atau Mac dengan Apple silicon
- Cara menyalin file ke kartu SD: aplikasi FTP di Switch, kabel USB, atau pembaca kartu
- Di Linux dan Mac: ffmpeg, program gratis yang mengecilkan video game
  ([panduan video](docs/movies.md)). Aplikasi Windows sudah menyertakannya

Kamu tidak memerlukan installer NSP terpisah.

<a id="quick-start"></a>
### Mulai cepat

1. **Unduh aplikasi desktop** dari [Releases](../../releases/latest) atau
   [panduan instalasi](https://pkp2nx.com/install): `PKP2NX-windows-x86_64.zip` (Windows),
   `PKP2NX-x86_64.AppImage` (Linux), atau `PKP2NX-macos-arm64.zip` (Mac dengan Apple silicon).
   Lihat [catatan untuk sistemmu](docs/computer-notes.md) (bahasa Inggris).
2. **Pilih file kuncimu:** Buka **Settings → Open Setup** (pengaturan → buka penyiapan).
3. **Hubungkan Switch-mu:** Buka **Connection** (koneksi), pilih Wi-Fi (FTP), kabel USB, atau folder
   kartu SD, lalu pilih **Test the Connection** (uji koneksi).
4. **Tambahkan dump-mu:** Di halaman pertama, pilih **Choose the Folder** (pilih folder).

   **Ingin membuat paket shader di ponsel Android-mu?** Jangan pilih **Prepare Pokopia**. Ikuti
   [panduan aplikasi ponsel (bahasa Inggris)](docs/phone-app.md).

5. **Siapkan game:** Pilih **Prepare Pokopia**. Ini membuat title, paket shader, dan paket video.
   Pertama kali bisa memakan waktu berjam-jam. Kamu bisa berhenti dan melanjutkannya nanti.
6. **Salin:** Pilih **Copy and Install**.
7. **Pasang:** Di Switch, buka aplikasi PKP2NX dari menu homebrew dan pilih **Install**. Lalu
   jalankan Pokopia dari menu HOME.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/pc-home-dark.png">
  <img alt="Halaman pertama aplikasi desktop. Kotak besar menampilkan langkah berikutnya, dan keempat langkah tercantum di bawahnya" src="docs/img/pc-home.png">
</picture>

Baru mengenal custom firmware? Baca dulu **[panduan penyiapan untuk pemula](docs/setup-guide.md)**
(bahasa Inggris). Ingin memindahkan save dari emulator, versi PC, atau konsol lain? Lihat
**[Moving Your Save](docs/save-transfer.md)** (bahasa Inggris). Untuk menyalin file sendiri, lihat
[docs/usage.md](docs/usage.md#copying-by-hand) (bahasa Inggris).

<a id="the-apps"></a>
## Aplikasi

Untuk bermain, kamu butuh dua yang pertama. Aplikasi ponsel bersifat opsional. Mod dan cheat ada di menu **Settings** milik game, bukan di aplikasi-aplikasi ini.

| Aplikasi | Berjalan di | Kegunaannya |
|---|---|---|
| **Aplikasi Desktop** | Windows, Mac, atau Linux | Menyiapkan Pokopia dari dump milikmu sendiri, membuat paket shader, dan menyalin semuanya ke Switch-mu. Aplikasi ini juga bisa menyimpan salinan cadangan data simpananmu di komputer. **Mulai dari sini.** |
| **Aplikasi PKP2NX** | Switch-mu | Memasang title game, mengubah pengaturan grafis, mencadangkan dan mengedit data simpanan, menyiapkan Link Play dan Cloud Islands, serta mengambil pembaruan. |
| **[Aplikasi Ponsel (Beta)](docs/phone-app.md)** | Android | Membuat paket shader di ponselmu, jadi komputermu tidak perlu mengerjakan langkah yang paling lama. Kamu tetap butuh komputer satu kali, untuk title game. |

<details>
<summary><strong>Lihat Gambar Ketiga Aplikasi</strong></summary>

Gambar aplikasi Switch dan desktop berasal dari aplikasi yang dijalankan di komputer dengan kartu SD percobaan, bukan dari konsol. Gambar aplikasi ponsel berasal dari ponsel Android sungguhan.

| Cara Game Berjalan | Pengaturan Gambar |
|---|---|
| ![Tiga pilihan cara game berjalan: Prioritize Performance, Prioritize Graphics, dan Custom](docs/img/switch-run.png) | ![Pengaturan gambar: resolusi 3D, upscaling, batas FPS, dan resolusi dinamis, masing-masing dengan catatan singkat](docs/img/switch-picture.png) |

| Data Simpanan di Switch | Data Simpanan di Komputer |
|---|---|
| ![Halaman Saves di Switch: Back up now, dan daftar tiga cadangan](docs/img/switch-saves.png) | ![Halaman Saves di aplikasi desktop: salin cadangan ke komputer atau kembali ke Switch](docs/img/pc-saves.png) |

**Aplikasi ponsel, langkah demi langkah** ([panduan bahasa Inggris](docs/phone-app.md)):

| Pilih Dump-mu | Buat Paketnya | Simpan ke Kartu SD | Tambahkan Shader Baru Nanti |
|---|---|---|---|
| ![Halaman pertama aplikasi ponsel: apa yang kamu perlukan, dan tombol untuk memilih folder berisi dump-mu](docs/img/phone-start.png) | ![Aplikasi ponsel saat membuat paket shader, dengan kemajuan dan tombol Stop](docs/img/phone-build.png) | ![Aplikasi ponsel dengan paket jadi yang sudah disimpan ke kartu SD](docs/img/phone-save.png) | ![Aplikasi ponsel menawarkan untuk menambahkan shader baru ke paket yang sudah jadi](docs/img/phone-add.png) |

| Shader Lebih Ringan dan Bayangan | Core CPU ke-4 |
|---|---|
| ![Lighter Shaders, detail tekstur, dan pengaturan bayangan](docs/img/switch-more.png) | ![Kompresi RAM dan core CPU ke-4](docs/img/switch-cpu.png) |

| Eksperimental (Nonaktif secara Bawaan) | Ada Masalah? |
|---|---|
| ![Pengaturan eksperimental, dengan Frame generation dipilih](docs/img/switch-exp.png) | ![Halaman bantuan: sesi terakhir, apa yang sedang berjalan, dan reset](docs/img/switch-wrong.png) |

| Menyiapkan Game | Menyalinnya ke Switch |
|---|---|
| ![Aplikasi desktop saat membuat paket shader](docs/img/pc-prepare.png) | ![Aplikasi desktop, siap menyalin game](docs/img/pc-copy.png) |

</details>

<a id="whats-new-in-pkp15"></a>
## Yang baru di PKP1.5

- **Paket Shader Jauh Lebih Kecil:** Paket penuh turun dari 4,15 GB menjadi 0,97 GB, dan semua shader tetap ada di dalamnya. [Detail (bahasa Inggris)](docs/faq.md#can-the-shader-pack-be-smaller).
- **Lighter Shaders Berbuat Lebih Banyak:** Beban chip grafis berkurang. Fitur ini aktif untuk pemain baru. Jika kamu sudah bermain, pengaturanmu tetap seperti semula. [Apa fungsinya (bahasa Inggris)](docs/settings.md#lighter-shaders).
- **Mod Baru untuk Dicoba:** Membangun, berkeliling, penyimpanan, foto, dan lainnya, di daftar di bawah.
- **Vanilla Mode (mode asli):** Mainkan Pokopia apa adanya. Aktifkan di **Extras**, atau di aplikasi desktop pada **Settings → Open Setup**.
- **Paket Shader di Ponsel Android Kamu (Beta):** [Aplikasi ponsel (bahasa Inggris)](docs/phone-app.md) membuat paket dari dump milikmu sendiri.
- **Acara hingga Akhir 2027:** Lima acara lagi dari kalender game itu sendiri ada di tab **Time**.

<details>
<summary><strong>Semua Mod Baru, dan Cara Mengaktifkannya</strong></summary>

Semuanya nonaktif. Di dalam game, buka **Settings → Testing**, aktifkan **Testing Features**, lalu mod yang kamu mau. Mod ini memerlukan versi game 3.0.0. [Fungsi masing-masing (bahasa Inggris)](docs/settings.md).

| Untuk | Mod |
|---|---|
| **Membangun** | Building Camera, Free Building, Undo Last Block, Look-At Info |
| **Berkeliling** | Auto-Run, Minimap, Resident Finder, Pokedex Teleport, Go Home When Stuck |
| **Memantau** | Daily Checklist, Achievements, What's Missing, Item Finder, Legendary Tracker |
| **Penyimpanan** | Cheaters Chest, Bigger Portal Pod, Bigger Stacks |
| **Gambar dan Warna** | Free Photo Camera, Hide Screen Info, Camera Distance, Color Presets, Colorblind Assist |
| **Hiburan** | Play as a Resident, Resident Battle, Your Own Music |
| **Cheat** | Free Crafting, Gathering Boost, Longer Food Power-Ups |

**Bigger Stacks:** nonaktifkan, dan pastikan tidak ada tumpukan di atas 99, sebelum Link Play atau sebelum memakai data simpanan tanpa PKP2NX. Game itu sendiri memotong tumpukan yang lebih besar menjadi 99.

</details>

Semua perubahan, dan semua hal dari versi lama, ada di [changelog](CHANGELOG.md#pkp15) (bahasa Inggris).

### Masalah yang Diketahui di PKP1.5

- **Memperbarui dari PKP1.4.4 di Windows:** PKP1.4.4 masih memakai pembaru lama. Jika muncul "the app did not close", pilih **Update Now** sekali lagi. Jika antivirus menahan sebuah file, pembaruan bisa berhenti di tengah jalan. Jika itu terjadi, [unduh aplikasi baru](../../releases/latest) dan ekstrak menimpa folder aplikasi.
- **Paket Shader Lebih Kecil:** Switch kamu bisa tetap memakai paket besar sampai pembaruan berikutnya. Selama **PKP2NX Rescue** masih bisa mengembalikan versi sebelum PKP1.5, versi itu membutuhkannya.
- **Mod Baru:** Semuanya masih baru, jadi cadangkan data simpananmu dulu. Beri tahu kami apa yang tidak berfungsi.
- **Versi game 3.0.1:** Belum didukung. Untuk sekarang, tetaplah di 3.0.0.

**Sedang dikerjakan:** dukungan untuk versi game 3.0.1, dan frame rate yang lebih tinggi di kota yang ramai. Rencana dapat berubah sebelum rilis.

<a id="updating-to-pkp15"></a><a id="updating-to-pkp144"></a><a id="updating-to-pkp143"></a><a id="updating-to-pkp142"></a><a id="updating-to-pkp141"></a>
## Memperbarui ke PKP1.5

Data simpanan, pengaturan, dan shadermu tetap ada.

1. **Cadangkan data simpananmu:** Di aplikasi PKP2NX di Switch, buka **Saves → Back Up Now**.
2. **Perbarui Switch:** Buka **App Settings → Updates → Check for Update**. Jika pembaruan nonaktif, pilih **Turn Updates On / Off** dulu. Buka aplikasi sekali setelah pembaruan.
3. **Perbarui komputer:** Buka aplikasi desktop dan terima pembaruannya.
4. **Dapatkan paket yang lebih kecil:** Jalankan game sekali. Lalu, di aplikasi desktop, pilih **Copy and Install**.

<details>
<summary><strong>Dari PKP1.4.3 atau Lebih Lama, atau Versi Game 2.0.1a</strong></summary>

| Kamu punya | Lakukan ini |
|---|---|
| **PKP1.4.1 hingga PKP1.4.3** | Sama. **Di Windows, unduh aplikasi desktop baru** dari [halaman rilis](../../releases) dan ekstrak ke folder baru. Tombol **Update Now** berfungsi di Windows mulai PKP1.4.4. |
| **PKP1.4** | Di Switch, buka aplikasi PKP2NX lalu masuk ke **This App → Updates**. Jika pembaruan nonaktif, pilih **Turn Updates On / Off** dulu. Lalu pilih **Check for Update**. Di Mac dan Linux, buka aplikasi desktop dan terima pembaruannya. **Di Windows, unduh aplikasi desktop yang baru** dari [halaman rilis](../../releases) lalu ekstrak ke folder baru. Tombol **Update Now** berfungsi di Windows mulai PKP1.4.4. |
| **PKP1.3 sampai PKP1.3.2** | Di Switch, buka aplikasi PKP2NX lalu masuk ke **System → Updates**. Jika pembaruan nonaktif, pilih **Turn Updates On / Off** dulu. Lalu pilih **Check for Update**. Di Mac dan Linux, buka aplikasi desktop dan terima pembaruannya. **Di Windows, unduh aplikasi desktop yang baru** dari [halaman rilis](../../releases) lalu ekstrak ke folder baru. Tombol **Update Now** berfungsi di Windows mulai PKP1.4.4. |
| **PKP1.3 sampai PKP1.3.2, dan kamu memakai Link Play** | Lakukan langkah di atas. Lalu, di aplikasi desktop, pilih **Prepare Pokopia** (siapkan Pokopia) dan **Copy and Install** (salin dan pasang). Di Switch, buka aplikasi PKP2NX dan pilih **Install** (pasang). Lakukan ini di setiap konsol yang kamu pakai bermain bersama: konsol dengan title lama tidak bisa melihat konsol dengan title baru. |
| **PKP1.2.3 atau lebih lama** | <a id="updating-to-pkp13"></a>Ikuti dulu [langkah PKP1.3](https://pkp2nx.com/install#update-13) sekali. Langkah itu mem-build ulang title agar save-mu bisa melewati 64 MiB. |
| **Versi game 2.0.1a** | Perbarui aplikasi desktop, lalu salin lagi game ke konsol. Pembaruan langsung dari konsol memerlukan versi game 3.0.0. |
| **Setelah itu, untuk seluruh Lighter Shaders** | Di aplikasi desktop, pilih **See Every Step → Shader Pack → Build Again**, lalu **Copy and Install**. Perlu beberapa menit dengan paket dari PKP1.4 atau lebih baru, dan lebih lama dengan paket yang lebih lama. |

Aplikasi menamai halaman ini **App Settings** mulai PKP1.4.1, **This App** di PKP1.4, dan **System**
di versi sebelumnya.

</details>

<a id="performance"></a>
## Performa

Diukur di konsol kami sendiri, dalam mode handheld, dengan Pokopia 3.0.0. Hasilmu bergantung pada pengaturan, clock, dan tempat kamu bermain di dalam game.

**Baru di PKP1.5**

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-15-pack-dark.svg">
  <img alt="Ukuran paket shader penuh: 4,15 GB sebelum PKP1.5, dan 0,97 GB di PKP1.5" src="docs/img/perf-15-pack-light.svg">
</picture>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-15-lighter-dark.svg">
  <img alt="Waktu grafis per frame di Switch V2 dengan Lighter Shaders: 41,8 ms saat pengaturan nonaktif, dan 34,5 ms saat aktif" src="docs/img/perf-15-lighter-light.svg">
</picture>

Waktu grafis yang lebih singkat tidak selalu berarti lebih banyak frame. Jika prosesor yang menjadi batasnya, frame rate tetap sama.

**Resolusi 3D (3D Resolution)** (diukur dengan PKP1.4.3)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-143-upscaling-dark.svg">
  <img alt="Frame rate rata-rata di Switch V2 pada 1280x720 dan pada 960x540 dengan upscaling bawaan. Berdiri diam: 23,5 dan 31,0 fps. Memutar kamera: 23,1 dan 28,2. Tempat kedua: 21,4 dan 28,7" src="docs/img/perf-143-upscaling-light.svg">
</picture>

Gambar 3D yang lebih kecil berjalan lebih cepat, dan **Upscaling** membuatnya terlihat lebih jernih.

**Clock** (diukur dengan PKP1.4)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-14-clocks-dark.svg">
  <img alt="Frame rate rata-rata menurut clock. Clock normal: Switch V1 22,2 dan Switch Lite 23,8 fps. Hanya memori pada 1600 MHz: 22,5 dan 24,6. Hanya CPU pada 1785 MHz: 22,2 dan 24,5. Clock yang disarankan: 29,4 dan 28,4" src="docs/img/perf-14-clocks-light.svg">
</picture>

Kami menyarankan CPU 1224 MHz, GPU 768 MHz, dan memori 1600 MHz. PKP2NX tidak melakukan overclock. Kamu perlu alat clock terpisah, dan risikonya kamu tanggung sendiri.

Cara kami mengukur, waktu mulai, frame generation, beban setiap pengaturan, dan data lama: **[panduan performa (bahasa Inggris)](docs/performance.md)**.

<a id="help-and-guides"></a>
## Bantuan dan panduan

Mengalami kendala? Tanya di **[Discord](https://discord.pkp2nx.com)**, atau [laporkan bug](../../issues). Laporan bug, hasil tes, dan gambar pulaumu diterima dengan senang hati di sana. Permintaan file game atau kunci tidak diterima.

| Panduan (bahasa Inggris) | Kegunaannya |
|---|---|
| [Panduan Pemasangan untuk Pemula](docs/setup-guide.md) | Custom firmware, kartu SD, dan pemasangan pertama |
| [Aplikasi Desktop](docs/gui.md) · [Catatan Komputer](docs/computer-notes.md) | Setiap halaman aplikasi, dan cara membukanya di Windows, Linux, atau Mac |
| [Aplikasi Ponsel (Beta)](docs/phone-app.md) | Membuat paket shader di ponsel Android |
| [Pengaturan dan Mod](docs/settings.md) | Fungsi setiap pengaturan dan mod, serta clock yang disarankan |
| [Link Play dan Cloud Islands](docs/cloud-islands.md) | Bermain bersama di rumah |
| [Memindahkan Data Simpanan](docs/save-transfer.md) | Dari emulator, versi PC, atau konsol lain, dan sebaliknya |
| [Panduan Film](docs/movies.md) | Mendapatkan ffmpeg di Linux dan Mac |
| [Paket Bahasa](docs/language-packs.md) | Terjemahan penggemar dari komunitas (tidak disertakan, tidak diuji oleh PKP2NX) |
| [Batasan yang Diketahui](docs/known-limits.md) | Apa yang belum berfungsi, dan apa yang belum diuji |
| [FAQ](docs/faq.md) | Pertanyaan dan masalah umum |

<details>
<summary><strong>Untuk Modder, Penguji, dan Pengembang</strong></summary>

Bagian ini hanya ada di [README bahasa Inggris](README.md#help-and-guides).

</details>

## Situs

| Halaman | Isinya |
|---|---|
| [Panduan instalasi](https://pkp2nx.com/install) · [Persyaratan](https://pkp2nx.com/requirements) | Langkah demi langkah, dengan daftar unduhan setiap rilis |
| [Fitur](https://pkp2nx.com/features) · [Performa](https://pkp2nx.com/performance) | Apa yang ditambahkan PKP2NX, dan semua hasil pengukuran |
| [Panduan game Pokopia](https://pkp2nx.com/guide) | Panduan pemain gratis: skill, habitat, crafting, makanan, pulau, dan event |
| [Bantuan](https://pkp2nx.com/help) · [Pengujian](https://pkp2nx.com/testing) | Jawaban, dan tes yang bisa diulang di konsolmu |

## FAQ

<a id="rebuild-141"></a>**Apakah saya harus membuat ulang paket shader untuk PKP1.5?**
Tidak. Namun, untuk seluruh **Lighter Shaders**, tambahkan shader baru sekali: di aplikasi desktop, buka **See Every Step → Shader Pack** dan pilih **Build Again** (buat ulang), lalu kembali ke halaman pertama dan pilih **Copy and Install**. Jika paket kamu dari PKP1.4 atau lebih baru, perlu beberapa menit. Paket yang lebih lama perlu waktu lebih lama. Jika terakhir kali kamu membuatnya sebelum PKP1.4.1, ini juga menambahkan **SGSR 1** dan **Catmull-Rom**, dan **Bilinear + Sharpening**, pilihan bawaan, akan benar-benar mempertajam gambar di bawah 1280x720.

**Pembaruan membuat keadaan lebih buruk. Bagaimana cara kembali?**
**App Settings → Updates → Undo Last Update** (batalkan pembaruan terakhir) mengembalikan file
sebelumnya, selama kamu belum memilih **Keep This Update** (pertahankan pembaruan ini). Jika
aplikasinya sama sekali tidak mau terbuka, buka aplikasi terpisah **PKP2NX Rescue** di menu
homebrew.

**Apakah jalan saat di-dock? Di OLED?**
Di dock: ya. OLED: chip dan memorinya sama dengan Switch V2,
jadi seharusnya berjalan sama, tetapi kami belum mencobanya. Kami menguji
di Switch V1, V2, dan Lite.

**Apakah jalan di firmware bawaan?**
Tidak. Game dipasang sebagai NSP tanpa tanda tangan, yang memerlukan
Atmosphère dengan patch tanda tangan.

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

Jawaban lainnya: [FAQ](docs/faq.md) (bahasa Inggris) dan [Bantuan di situs](https://pkp2nx.com/help).

## Dukung proyek ini

Kalau PKP2NX berjalan di tempatmu, **beri bintang pada proyek ini** (tombol ☆ Star di kanan atas halaman ini) dan beri tahu teman yang bermain Pokopia. Gratis, dan membantu pemain lain menemukannya.

## Legal

PKP2NX dibuat untuk orang yang memiliki game ini. Dump yang kamu pakai harus berasal dari game milikmu, dan konsolnya harus milikmu.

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

## Kredit

Proyek-proyek yang menjadi dasar PKP2NX tercantum di [README bahasa Inggris](README.md#credits).

## Lisensi

GPL-3.0-or-later, lihat [LICENSE](LICENSE). Detailnya ada di [README bahasa Inggris](README.md#license).
