<!-- languages: keep this line the same in every README -->
[English](README.md) · [한국어](README.ko.md) · [日本語](README.ja.md) · [简体中文](README.zh-CN.md) · [繁體中文](README.zh-TW.md) · [Español](README.es.md) · [Português](README.pt.md) · [Français](README.fr.md) · **Deutsch** · [Italiano](README.it.md) · [Русский](README.ru.md) · [Türkçe](README.tr.md) · [Bahasa Indonesia](README.id.md) · [Tiếng Việt](README.vi.md) · [ไทย](README.th.md) · [हिन्दी](README.hi.md) · [العربية](README.ar.md)

# DiskFerry-NTFS-Engine

> Dies ist eine Übersetzung. Weicht sie von der [englischen README](README.md) ab, gilt der englische Text.

Quellcode des NTFS-Engine-Programms, das die Android-App DiskFerry ausführt
(`lib/arm64-v8a/libntfs_engine.so` in der App). Jede App-Version wird hier mit derselben Versionsnummer
getaggt (`v1.0.0`, ...), sodass der Tag genau der Quellcode der Engine dieser Version ist.

Die Engine ist freie Software unter der GNU General Public License, Version 2 oder (nach Ihrer Wahl) jeder
späteren Version — siehe `COPYING`. Sie ist ein eigenständiges Programm: Die App startet sie als Kindprozess
und spricht mit ihr nur über ein Anfrage/Antwort-Protokoll über einen lokalen Socket (beschrieben am Anfang
von `engine.c`). Die Benutzeroberfläche der App ist nicht Teil dieses Programms.

## Inhalt

- `ntfs-3g/` — libntfs-3g 2026.11.30 (Tuxera Inc. und Mitwirkende), unveränderte Quellen der Bibliothek sowie
  die `config-*.h`-Dateien für Android und für die Desktop-Tests.
- `engine.c` — der Socket-Server (Protokoll, Handle-Verwaltung, Lebensdauer des Prozesses).
- `usb_bot.c`, `usb_uas.c` — USB-Mass-Storage-Transporte (Bulk-Only und USB Attached SCSI) über Linux-usbfs.
- `blockdev.c`, `partition.c`, `ntfs_bridge.c`, `trace.c` — Block-Cache, Partitionstabellen, die Datei-API
  auf libntfs-3g, Diagnoseprotokoll.
- `CMakeLists.txt` — das Build-Skript für Android.
- `test-host/` — Testumgebung für den Desktop (emuliertes USB-Laufwerk, Protokolltests).

## Bauen

Für Android, wie die App, mit Android NDK r29 (29.0.14206865):

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

Das Ergebnis, `build/libntfs_engine.so`, ist ein ausführbares Programm (Android lässt Apps nur Programme aus
ihrem Ordner für native Bibliotheken starten, und dort müssen Dateien `lib*.so` heißen).

Auf einem Linux-Desktop baut `make -C test-host` die Engine mit einem emulierten USB-Laufwerk
(`test-host/engine_host`) und die Testprogramme; `test-host/run_all.sh` führt die Tests aus.
