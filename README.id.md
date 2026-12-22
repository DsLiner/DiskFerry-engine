<!-- languages: keep this line the same in every README -->
[English](README.md) · [한국어](README.ko.md) · [日本語](README.ja.md) · [简体中文](README.zh-CN.md) · [繁體中文](README.zh-TW.md) · [Español](README.es.md) · [Português](README.pt.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [Русский](README.ru.md) · [Türkçe](README.tr.md) · **Bahasa Indonesia** · [Tiếng Việt](README.vi.md) · [ไทย](README.th.md) · [हिन्दी](README.hi.md) · [العربية](README.ar.md)

# Mesin NTFS DiskFerry

> Ini adalah terjemahan. Jika ada perbedaan, [versi asli bahasa Inggris](README.md) yang berlaku.

Repositori ini berisi kode sumber mesin NTFS yang berjalan di dalam aplikasi Android DiskFerry
(`lib/arm64-v8a/libntfs_engine.so`). Setiap kali aplikasi dirilis, di sini juga dibuat tag dengan nomor
versi yang sama (misalnya `v1.0.0`). Kode pada tag itu sama persis dengan mesin yang ada di versi aplikasi
tersebut.

Mesin ini adalah perangkat lunak bebas. Anda boleh menggunakannya sesuai ketentuan GNU General Public
License versi 2 atau, jika mau, versi mana pun yang lebih baru (lihat `COPYING`). Mesin ini terpisah dari
aplikasi: aplikasi menjalankannya sebagai proses anak dan hanya bertukar permintaan dan respons lewat soket
lokal (protokolnya dijelaskan di awal `engine.c`). Antarmuka aplikasi tidak termasuk dalam program ini.

## Isi

- `ntfs-3g/` — libntfs-3g 2026.11.30 (Tuxera Inc. dan kontributor). Kode pustakanya tidak diubah; yang
  ditambahkan hanya file `config-*.h` untuk Android dan untuk pengujian di komputer.
- `engine.c` — server soket yang menangani protokol, handle, serta mulai dan berakhirnya proses.
- `usb_bot.c`, `usb_uas.c` — lapisan transport yang berkomunikasi dengan penyimpanan USB lewat usbfs di
  Linux (Bulk-Only dan USB Attached SCSI).
- `blockdev.c`, `partition.c`, `ntfs_bridge.c`, `trace.c` — cache blok, tabel partisi, API file berbasis
  libntfs-3g, dan log diagnostik.
- `CMakeLists.txt` — skrip build untuk Android.
- `test-host/` — pengujian yang dijalankan di komputer (disk USB simulasi dan pengujian protokol).

## Cara build

Untuk mem-build mesin ini bagi Android seperti di aplikasinya, gunakan Android NDK r29 (29.0.14206865):

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

Hasilnya, `build/libntfs_engine.so`, dari namanya terlihat seperti pustaka, padahal ini program yang bisa
dijalankan. Sebab, di Android aplikasi hanya boleh menjalankan program dari folder pustaka native miliknya,
dan file di folder itu harus bernama `lib*.so`.

Di komputer Linux, `make -C test-host` mem-build mesin dengan disk USB simulasi (`test-host/engine_host`)
beserta program pengujiannya, dan `test-host/run_all.sh` menjalankan pengujiannya.
