<!-- languages: keep this line the same in every README -->
[English](README.md) · [한국어](README.ko.md) · [日本語](README.ja.md) · [简体中文](README.zh-CN.md) · [繁體中文](README.zh-TW.md) · [Español](README.es.md) · [Português](README.pt.md) · [Français](README.fr.md) · **Deutsch** · [Italiano](README.it.md) · [Русский](README.ru.md) · [Türkçe](README.tr.md) · [Bahasa Indonesia](README.id.md) · [Tiếng Việt](README.vi.md) · [ไทย](README.th.md) · [हिन्दी](README.hi.md) · [العربية](README.ar.md)

# NTFS-Engine von DiskFerry

> Dies ist eine Übersetzung. Bei Abweichungen gilt das [englische Original](README.md).

Hier liegt der Quellcode der NTFS-Engine, die in der Android-App DiskFerry läuft
(`lib/arm64-v8a/libntfs_engine.so`). Zu jeder veröffentlichten Version der App gibt es hier ein Tag mit
derselben Versionsnummer (zum Beispiel `v1.0.0`). Es verweist auf genau den Quellcode der Engine, die in
dieser Version steckt.

Die Engine ist freie Software: Sie können sie unter den Bedingungen der GNU General Public License nutzen,
und zwar in Version 2 oder nach Ihrer Wahl in jeder späteren Version (siehe `COPYING`). Sie ist ein von der
App getrenntes Programm: Die App startet sie als Kindprozess und tauscht mit ihr nur Anfragen und Antworten
über einen lokalen Socket aus (das Protokoll ist am Anfang von `engine.c` erklärt). Die Oberfläche der App
gehört nicht zu diesem Programm.

## Inhalt

- `ntfs-3g/` — libntfs-3g 2026.11.30 (Tuxera Inc. und Mitwirkende). Der Quellcode der Bibliothek ist
  unverändert; hinzugekommen sind nur die Dateien `config-*.h` für Android und für die Tests am PC.
- `engine.c` — der Socket-Server. Er kümmert sich um das Protokoll, die Handles sowie Start und Ende des
  Prozesses.
- `usb_bot.c`, `usb_uas.c` — die Transportschicht, die über usbfs von Linux mit dem USB-Speicher spricht
  (Bulk-Only und USB Attached SCSI).
- `blockdev.c`, `partition.c`, `ntfs_bridge.c`, `trace.c` — Blockcache, Partitionstabellen, Datei-API auf
  Basis von libntfs-3g und Diagnoseprotokoll.
- `CMakeLists.txt` — das Build-Skript für Android.
- `test-host/` — Tests, die am PC laufen (simuliertes USB-Laufwerk und Protokolltests).

## Kompilieren

So wie in der App wird die Engine für Android mit dem Android NDK r29 (29.0.14206865) gebaut:

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

Das Ergebnis, `build/libntfs_engine.so`, sieht dem Namen nach wie eine Bibliothek aus, ist aber ein
ausführbares Programm. Der Grund: Unter Android dürfen Apps nur Programme aus ihrem Ordner für native
Bibliotheken starten, und die Dateien dort müssen `lib*.so` heißen.

Auf einem Linux-PC baut `make -C test-host` die Engine mit einem simulierten USB-Laufwerk
(`test-host/engine_host`) und die Testprogramme; `test-host/run_all.sh` startet die Tests.
