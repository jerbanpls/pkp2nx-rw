<!-- i18n source: 01f936b1d2d123632bb63118e36483cce600db3bc4e83449400d4d02832aa5f6 -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/badge/release-latest-2ea44f)](../../releases/latest)
[![Downloads](https://img.shields.io/badge/downloads-all%20releases-blue)](../../releases)
[![Star this project](https://img.shields.io/badge/%E2%98%86-star%20this%20project-gold)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> Ini adalah terjemahan bagian [README bahasa Inggris](README.md) yang ditujukan untuk pemain. Jika ada perbedaan, teks bahasa Inggris yang berlaku. Bagian teknis (build, mod, detail teknis, kredit, lisensi) hanya ada di [README bahasa Inggris](README.md).

PKP2NX menjalankan **Pokopia** secara native di Switch 1, dari dump game milikmu sendiri. Proyek ini
dibuat khusus untuk Pokopia (versi game 3.0.0 dan 2.0.1a). PKP2NX menambahkan Link Play di Wi-Fi
rumahmu, Cloud Islands yang kamu host sendiri, mod, cadangan save, editor save, dan pembaruan
langsung dari konsol. Kamu harus memiliki game ini dan menyediakan dump sendiri. Tidak ada data game
yang disertakan.

PKP2NX berawal dari [Ounce2NX](https://github.com/traumzip/Ounce2NX) karya traumzip dan sejak itu
sudah ditulis ulang menjadi kodenya sendiri.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/switch-home-dark.png">
  <img alt="Aplikasi PKP2NX di Switch, dengan kotak Graphics Settings (pengaturan grafis), Saves (save), Extras (ekstra), Something Wrong (ada masalah), dan App Settings (pengaturan aplikasi)" src="docs/img/switch-home.png">
</picture>

**Rilis terbaru: [PKP1.4.4](../../releases/latest)** ·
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
| [Fitur](https://pkp2nx.com/features) | Apa yang ditambahkan PKP2NX, dengan gambar kedua aplikasi |
| [Panduan game Pokopia](https://pkp2nx.com/guide) | Panduan pemain gratis: skill, habitat, crafting, makanan, event |
| [Bantuan dan FAQ](https://pkp2nx.com/help) | Jawaban untuk pertanyaan dan masalah umum |
| [Performa](https://pkp2nx.com/performance) | Semua hasil pengukuran, dengan grafik dan pengaturan yang dipakai |
| [Pengujian](https://pkp2nx.com/testing) | Tes yang bisa diulang di konsolmu, dan cara melaporkannya |

## Komunitas

Bergabunglah dengan Discord NX2NX1 di [discord.pkp2nx.com](https://discord.pkp2nx.com): server untuk belajar dan meneliti cara memporting game NX2 (Switch 2) ke NX1 (Switch 1), terutama untuk fork Ounce2NX seperti proyek ini. Laporan bug, hasil pengujian, dan pameran fork dipersilakan. Kamu memerlukan salinan game milikmu sendiri yang diperoleh secara legal. File game, kunci, dump, dan permintaan pembajakan tidak diizinkan di sana.

### Bantu PKP2NX berkembang

- **Gabung ke Discord** untuk bantuan instalasi, pengumuman versi baru, dan pemain lain untuk diajak bicara.
- **Beri bintang pada proyek ini** di GitHub (tombol ☆ Star di kanan atas halaman ini).
- **Beri tahu teman** yang main Pokopia di Switch 1: kirimkan [pkp2nx.com](https://pkp2nx.com/).
- **Tunjukkan buatanmu:** tangkapan layar atau klip pulaumu yang berjalan di PKP2NX, di Discord.
- **Kirim hasil tes atau laporan bug** ([caranya](https://pkp2nx.com/testing)). Setiap laporan membuat versi berikutnya lebih baik.

## Yang baru di PKP1.4.4

- **Pembaruan Aplikasi Desktop di Windows:** Tombol **Update Now** berfungsi mulai versi ini.
  Aplikasi yang kamu punya sekarang belum bisa memakainya, jadi [unduh yang
  baru](#updating-to-pkp144) sekali lagi.
- **File Frame Generation di Switch:** Aplikasi PKP2NX kini juga bisa membuatnya, tanpa aplikasi di
  komputer. Kamu tetap memerlukan Lossless.dll dari Lossless Scaling milikmu sendiri.
  [Langkah-langkah (bahasa Inggris)](docs/settings.md#experimental-frame-generation-lsfg).
- **Error Saat Menutup Aplikasi:** Jika aplikasi PKP2NX dibuka dari ikonnya sendiri di Menu HOME,
  kadang muncul error saat ditutup. Ini sudah diperbaiki.
- **Bidikan dengan Mouse USB:** Blok yang ditandai tidak berada di bawah kursor. Sekarang seharusnya
  sudah tepat.

### Yang baru di PKP1.4.3

- **Link Play dengan Satu Tombol:** Di Switch, buka aplikasi PKP2NX, masuk ke **Extras → Link Play
  Support**, pilih **Install** (pasang), lalu mulai ulang konsol. Program yang dibutuhkan Link Play,
  **ldn_mitm** buatan spacemeowx2, sekarang sudah termasuk dalam PKP2NX.
- **Pengaturan Cloud Islands yang Mudah:** Jika kamu punya server pulau sendiri, masuk ke **Extras →
  Cloud Islands → Your Island Server** lalu pilih **Find It for Me** (carikan untuk saya). Tidak perlu
  menyalin file dan tidak perlu mulai ulang.
- **Gambar Lebih Jelas pada 3D Resolution (Resolusi 3D) Rendah:** Tanah dan dinding lebih detail saat
  game digambar lebih kecil dari 1280x720.
- **Semua Mod Awalnya Nonaktif untuk Pemain Baru:** Pilih mod kamu di dalam game, di **Settings →
  Mods**. Jika kamu sudah bermain, mod kamu tetap seperti semula.
- **Box Tabs Kini Berfungsi:** Mod ini memberi kotak penyimpanan halaman tambahan. Sebelumnya, mod ini
  tidak pernah aktif.

### Yang baru di PKP1.4.2

- **Opsi kipas dihapus:** Jika kamu memilih kecepatan kipas di **Extras → Fan**, perbarui
  lalu buka aplikasi PKP2NX sekali. [Alasannya (bahasa Inggris)](CHANGELOG.md#pkp142).

### Yang baru di PKP1.4.1

- **Frame Generation (pembuatan frame tambahan) yang lebih mulus:** Hampir semua frame tambahan kini
  sampai ke layar. Dalam pengujian kami di Switch V1, sebelumnya setengahnya hilang. Fitur ini masih
  eksperimental dan mati secara bawaan.
- **Upscaling yang lebih baik:** Dua pilihan baru membuat **3D Resolution** (resolusi 3D) yang lebih
  rendah terlihat lebih jelas: **SGSR 1**, dengan tepi paling tajam, dan **Catmull-Rom**. **Bilinear +
  Sharpening** kini benar-benar mempertajam gambar.
  [Kecepatan dan cara mendapatkannya](docs/settings.md#upscaling) (bahasa Inggris).
- **Editor save yang lengkap:** **PokoHexNX (Beta)** (edit save saya) kini ada di **Extras** dan
  **Saves**. Ubah tas, penghuni, jurus, peningkatan, dan koleksimu, dan setiap perubahan bisa
  dibatalkan. Editor ini mencadangkan save-mu dulu dan bisa memasukkan perubahanmu ke dalam game
  untukmu.
- **Nama yang lebih jelas:** **Picture** kini menjadi **Graphics Settings**, **This App** menjadi
  **App Settings**, **Steady Speed** menjadi **Prioritize Performance** (utamakan performa), dan
  **Always Sharp** menjadi **Prioritize Graphics** (utamakan grafis).
- **Mouse USB (eksperimental):** Pakai mouse USB sebagai penunjuk di dalam game saat konsol berada
  di dock. Lepaskan dulu kedua Joy-Con dari konsol.
- **Custom tetap terpilih:** Aplikasi tidak lagi menampilkan pilihan lain setelah kamu memilih
  **Custom**.
- **Tiga bug game diperbaiki:** Kamu bisa langsung memasak di panci pesta kepingan salju, bisa melepas
  lagi aksesori dari Professor Tangrowth, dan tantangan foto 100.000 poin menampilkan angka yang benar dalam bahasa Inggris.

<details>
<summary><b>Yang baru di PKP1.4</b></summary>

- **Ditulis ulang untuk Pokopia:** Kode yang berawal sebagai Ounce2NX kini menjadi kode kami
  sendiri, dibuat untuk satu game ini. Banyak bug tersembunyi ikut diperbaiki.
- **Tampilan baru:** Kedua aplikasi punya desain baru dengan mode terang dan gelap. Halaman pertama
  aplikasi desktop selalu menampilkan langkahmu berikutnya.
- **Halaman Saves (save):** Cadangkan, pulihkan, dan hapus save di Switch tanpa aplikasi lain.
- **Installer bawaan:** Aplikasi PKP2NX memasang title yang dibuat oleh aplikasi desktop, jadi kamu
  tidak lagi memerlukan installer terpisah.
- **Berbagi core CPU ke-4 (opsional):** Sekitar 5% lebih banyak frame per detik di Switch Lite dan
  Switch V1 kami, keduanya di-overclock ke CPU 1224 MHz dan GPU 845 MHz. Mati secara bawaan.
- **Lighter Shaders (shader lebih ringan, opsional):** Kerja chip grafis lebih ringan saat bayangan
  dimatikan. Mati secara bawaan.
  [Fungsinya dan alasannya](docs/settings.md#lighter-shaders) (bahasa Inggris).
- **Mulai lebih cepat dan build shader lebih cepat:** Sebuah Switch Lite mencapai layar judul dalam
  sekitar 74 detik, sebelumnya 112. Build shader memakan waktu sekitar 40% lebih singkat di laptop
  Windows kecil.
- **Layar pemuatan dan lewati layar judul:** Pilih gambar untuk saat mulai, atau langsung masuk ke
  save-mu.

</details>

Semua perubahan, perbaikan, dan masalah yang diketahui ada di [changelog](CHANGELOG.md#pkp144)
(bahasa Inggris).

### Masalah yang Diketahui di PKP1.4.4

- **Frame Generation (pembuatan frame tambahan):** Fitur ini masih eksperimental. Tombol bereaksi
  sedikit lebih lambat saat fitur ini aktif.
- **Mouse USB:** Baru dicoba dengan Razer Naga Trinity, dan itu sebelum perbaikan bidikan. Mouse
  lain belum diuji. Jika mouse-mu tidak berfungsi, tolong beri tahu kami mereknya.
- **Versi game 3.0.1:** Belum didukung. Untuk sekarang, tetaplah di 3.0.0.

### Sedang Dikerjakan

- **Versi game 3.0.1:** Kami sedang menyiapkan PKP2NX untuk versi ini.
- **Performa:** Kami sedang mengupayakan frame rate yang lebih tinggi di kota yang ramai.

Rencana dapat berubah sebelum rilis.

<a id="updating-to-pkp144"></a><a id="updating-to-pkp143"></a><a id="updating-to-pkp142"></a><a id="updating-to-pkp141"></a>
## Memperbarui ke PKP1.4.4

Save, pengaturan, dan paket shader yang sudah jadi tetap aman. Tetap cadangkan save-mu dengan
**JKSV** dulu (menu homebrew → JKSV → Pokopia → Back Up).

| Kamu punya | Lakukan ini |
|---|---|
| **PKP1.4.1, PKP1.4.2, PKP1.4.3** | Di Switch, buka aplikasi PKP2NX lalu masuk ke **App Settings → Updates**. Jika pembaruan nonaktif, pilih **Turn Updates On / Off** dulu. Lalu pilih **Check for Update**. Setelah pembaruan, buka aplikasi sekali. Di Mac dan Linux, buka aplikasi desktop dan terima pembaruannya. **Di Windows, unduh aplikasi desktop yang baru** dari [halaman rilis](../../releases) lalu ekstrak ke folder baru. Tombol **Update Now** berfungsi di Windows mulai PKP1.4.4. |
| **PKP1.4** | Di Switch, buka aplikasi PKP2NX lalu masuk ke **This App → Updates**. Jika pembaruan nonaktif, pilih **Turn Updates On / Off** dulu. Lalu pilih **Check for Update**. Di Mac dan Linux, buka aplikasi desktop dan terima pembaruannya. **Di Windows, unduh aplikasi desktop yang baru** dari [halaman rilis](../../releases) lalu ekstrak ke folder baru. Tombol **Update Now** berfungsi di Windows mulai PKP1.4.4. |
| **PKP1.3 sampai PKP1.3.2** | Di Switch, buka aplikasi PKP2NX lalu masuk ke **System → Updates**. Jika pembaruan nonaktif, pilih **Turn Updates On / Off** dulu. Lalu pilih **Check for Update**. Di Mac dan Linux, buka aplikasi desktop dan terima pembaruannya. **Di Windows, unduh aplikasi desktop yang baru** dari [halaman rilis](../../releases) lalu ekstrak ke folder baru. Tombol **Update Now** berfungsi di Windows mulai PKP1.4.4. |
| **PKP1.3 sampai PKP1.3.2, dan kamu memakai Link Play** | Lakukan langkah di atas. Lalu, di aplikasi desktop, pilih **Prepare Pokopia** (siapkan Pokopia) dan **Copy and Install** (salin dan pasang). Di Switch, buka aplikasi PKP2NX dan pilih **Install** (pasang). Lakukan ini di setiap konsol yang kamu pakai bermain bersama: konsol dengan title lama tidak bisa melihat konsol dengan title baru. |
| **PKP1.2.3 atau lebih lama** | <a id="updating-to-pkp13"></a>Ikuti dulu [langkah PKP1.3](https://pkp2nx.com/install#update-13) sekali. Langkah itu mem-build ulang title agar save-mu bisa melewati 64 MiB. |
| **Versi game 2.0.1a** | Perbarui aplikasi desktop, lalu salin lagi game ke konsol. Pembaruan langsung dari konsol memerlukan versi game 3.0.0. |
| **Versi mana pun di atas, setelah memperbarui** | **Disarankan, tidak wajib:** [build ulang paket shader](#rebuild-141) agar gambar di bawah 1280x720 lebih jernih. |
| **Baru memakai PKP2NX** | Mulai dari [Mulai cepat](#quick-start). |

Aplikasi menamai halaman ini **App Settings** mulai PKP1.4.1, **This App** di PKP1.4, dan **System**
di versi sebelumnya.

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
   Catatan untuk tiap sistem ada di bawah.
2. **Pilih file kuncimu:** Buka **Settings → Open Setup** (pengaturan → buka penyiapan).
3. **Hubungkan Switch-mu:** Buka **Connection** (koneksi), pilih Wi-Fi (FTP), kabel USB, atau folder
   kartu SD, lalu pilih **Test the Connection** (uji koneksi).
4. **Tambahkan dump-mu:** Di halaman pertama, pilih **Choose the Folder** (pilih folder).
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

<details>
<summary><strong>Catatan Windows</strong></summary>

1. Unduh `PKP2NX-windows-x86_64.zip` dari [Releases](../../releases) dan
   ekstrak ke path sederhana yang hanya berisi karakter ASCII (misalnya
   `C:\PKP2NX`, tanpa spasi atau karakter non-ASCII di path).
2. Jalankan `bin\pkp2nx-gui.exe`. Jika Windows Defender SmartScreen
   memperingatkan aplikasi tanpa tanda tangan, klik **More info** -> **Run anyway**.
3. Di **Connection**, gunakan **Wi-Fi (FTP)**, **USB Cable** (kabel USB), atau **SD Card Folder**
   (folder kartu SD).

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
3. Buka `PKP2NX.app`. Di **Connection**, gunakan **Wi-Fi (FTP)** atau **SD Card Folder** (folder
   kartu SD). macOS tidak punya driver MTP bawaan untuk penyalinan lewat USB.

</details>

## FAQ

**Bagaimana cara memperbarui PKP2NX?**
Buka aplikasi PKP2NX di menu homebrew, lalu masuk ke **App Settings → Updates** (**This App** di
PKP1.4, **System** di versi sebelumnya). Aplikasi ini memasang pembaruan bertanda tangan tanpa
komputer. Jika kamu datang dari PKP1.2.3 atau lebih lama, kamu perlu aplikasi desktop sekali: lihat
[Memperbarui ke PKP1.4.4](#updating-to-pkp144).

<a id="rebuild-141"></a>**Apakah saya harus mem-build ulang paket shader untuk PKP1.4.4?**
Tidak, tetapi kami menyarankannya jika kamu memakai **Prioritize Performance** (bawaan) atau **3D Resolution** di
bawah 1280x720. Ini menambahkan **SGSR 1** dan **Catmull-Rom**, dan membuat **Bilinear + Sharpening**, pilihan
bawaan, benar-benar mempertajam gambar. Di aplikasi desktop, buka **See Every Step → Shader Pack**, pilih **Build
Again** (build lagi), lalu kembali ke halaman pertama dan pilih **Copy and Install**. Jika paketmu dibuat dengan PKP1.4, hanya tiga shader kecil
yang baru; paket yang lebih lama butuh waktu lebih banyak. Dengan **Prioritize Graphics**, ini tidak diperlukan. Jika kamu sudah menghapus folder kerja shader, semuanya
di-build ulang, dan itu bisa memakan waktu berjam-jam.
Jika kamu sudah mem-build ulang paketnya dengan PKP1.4.1, kamu tidak perlu mengulanginya.

**Penyimpanan gagal dengan pesan "not enough free storage space".**
Itu batas 64 MiB dari sebelum PKP1.3 ([#5](../../issues/5)). Buat cadangan dengan JKSV, lalu ikuti
[langkah PKP1.3](https://pkp2nx.com/install#update-13).

**Pembaruan membuat keadaan lebih buruk. Bagaimana cara kembali?**
**App Settings → Updates → Undo Last Update** (batalkan pembaruan terakhir) mengembalikan file
sebelumnya, selama kamu belum memilih **Keep This Update** (pertahankan pembaruan ini). Jika
aplikasinya sama sekali tidak mau terbuka, buka aplikasi terpisah **PKP2NX Rescue** di menu
homebrew.

**Game menampilkan layar hitam lalu kembali ke menu HOME.**
Switch memberi tahu jika ada file game yang hilang di kartu SD: pilih lagi **Copy and Install** di
aplikasi desktop. Jika layarnya hanya tetap hitam, konsol belum punya paket shader: pilih **Prepare
Pokopia**, lalu salin lagi.

**Jam game atau sebuah event mulai dengan selisih beberapa jam.**
Atur baris **Time zone** di tab Time pada menu Mods ke zona waktu konsolmu
(versi game 3.0.0).

**Apakah jalan saat di-dock? Di OLED?**
Di dock: ya, menurut seorang anggota Discord yang bermain berjam-jam di dock tanpa
error. Kami sendiri belum mengujinya. OLED: chip dan memorinya sama dengan Switch V2,
jadi seharusnya berjalan sama, tetapi kami belum mencobanya. Kami menguji dalam mode
genggam di Switch V1, V2, dan Lite.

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
