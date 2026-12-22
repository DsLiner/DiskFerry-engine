<!-- languages: keep this line the same in every README -->
[English](README.md) · [한국어](README.ko.md) · [日本語](README.ja.md) · [简体中文](README.zh-CN.md) · [繁體中文](README.zh-TW.md) · [Español](README.es.md) · [Português](README.pt.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [Русский](README.ru.md) · [Türkçe](README.tr.md) · **Bahasa Indonesia** · [Tiếng Việt](README.vi.md) · [ไทย](README.th.md) · [हिन्दी](README.hi.md) · [العربية](README.ar.md)

# Mesin NTFS DiskFerry

> Ini adalah terjemahan. Jika berbeda dengan [README berbahasa Inggris](README.md), teks bahasa Inggris yang berlaku.

Kode sumber program mesin NTFS yang dijalankan aplikasi Android DiskFerry
(`lib/arm64-v8a/libntfs_engine.so` di dalam aplikasi). Setiap rilis aplikasi diberi tag di sini dengan versi
yang sama (`v1.0.0`, ...), sehingga tag tersebut adalah kode sumber persis mesin pada rilis itu.

Mesin ini adalah perangkat lunak bebas di bawah GNU General Public License, versi 2 atau (sesuai pilihan Anda)
versi yang lebih baru — lihat `COPYING`. Mesin ini program terpisah: aplikasi menjalankannya sebagai proses anak
dan berkomunikasi dengannya hanya melalui protokol permintaan/respons lewat soket lokal (dijelaskan di awal
`engine.c`). Antarmuka pengguna aplikasi bukan bagian dari program ini.

## Isi

- `ntfs-3g/` — libntfs-3g 2026.11.30 (Tuxera Inc. dan kontributor), sumber pustaka tanpa perubahan beserta
  file `config-*.h` yang dipakai untuk Android dan untuk pengujian desktop.
- `engine.c` — server soket (protokol, pencatatan handle, siklus hidup proses).
- `usb_bot.c`, `usb_uas.c` — transport USB Mass Storage (Bulk-Only dan USB Attached SCSI) di atas usbfs Linux.
- `blockdev.c`, `partition.c`, `ntfs_bridge.c`, `trace.c` — cache blok, tabel partisi, API file di atas
  libntfs-3g, jejak diagnostik.
- `CMakeLists.txt` — skrip build untuk Android.
- `test-host/` — perangkat uji desktop (disk USB yang diemulasikan, uji protokol).

## Build

Untuk Android, seperti yang dilakukan aplikasi, dengan Android NDK r29 (29.0.14206865):

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

Hasilnya, `build/libntfs_engine.so`, adalah file yang dapat dieksekusi (Android hanya mengizinkan aplikasi
menjalankan program dari folder pustaka native-nya, dan file di sana harus bernama `lib*.so`).

Di desktop Linux, `make -C test-host` membangun mesin dengan disk USB yang diemulasikan
(`test-host/engine_host`) dan program uji; `test-host/run_all.sh` menjalankan pengujian.
