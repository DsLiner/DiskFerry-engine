<!-- languages: keep this line the same in every README -->
[English](README.md) · [한국어](README.ko.md) · [日本語](README.ja.md) · [简体中文](README.zh-CN.md) · [繁體中文](README.zh-TW.md) · [Español](README.es.md) · [Português](README.pt.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · **Русский** · [Türkçe](README.tr.md) · [Bahasa Indonesia](README.id.md) · [Tiếng Việt](README.vi.md) · [ไทย](README.th.md) · [हिन्दी](README.hi.md) · [العربية](README.ar.md)

# Движок NTFS для DiskFerry

> Это перевод. Если он расходится с [README на английском](README.md), действует английский текст.

Исходный код программы — движка NTFS, которую запускает Android-приложение DiskFerry
(`lib/arm64-v8a/libntfs_engine.so` внутри приложения). Каждый выпуск приложения отмечается здесь тегом
с тем же номером версии (`v1.0.0`, ...), поэтому тег — это точный исходный код движка этого выпуска.

Движок — свободное программное обеспечение по лицензии GNU General Public License версии 2 или
(по вашему выбору) любой более поздней — см. `COPYING`. Это отдельная программа: приложение запускает её как
дочерний процесс и общается с ней только по протоколу «запрос — ответ» через локальный сокет (описан в начале
`engine.c`). Пользовательский интерфейс приложения не входит в эту программу.

## Состав

- `ntfs-3g/` — libntfs-3g 2026.11.30 (Tuxera Inc. и участники), исходный код библиотеки без изменений и файлы
  `config-*.h` для Android и для тестов на компьютере.
- `engine.c` — сокет-сервер (протокол, учёт дескрипторов, жизненный цикл процесса).
- `usb_bot.c`, `usb_uas.c` — транспорты USB Mass Storage (Bulk-Only и USB Attached SCSI) поверх Linux usbfs.
- `blockdev.c`, `partition.c`, `ntfs_bridge.c`, `trace.c` — блочный кэш, таблицы разделов, файловый API поверх
  libntfs-3g, диагностическая трассировка.
- `CMakeLists.txt` — сценарий сборки для Android.
- `test-host/` — тестовый стенд для компьютера (эмулируемый USB-диск, тесты протокола).

## Сборка

Для Android, как это делает приложение, с Android NDK r29 (29.0.14206865):

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

Результат, `build/libntfs_engine.so`, — исполняемый файл (Android позволяет приложениям запускать программы
только из папки нативных библиотек, где имена файлов должны быть вида `lib*.so`).

На компьютере с Linux команда `make -C test-host` собирает движок с эмулируемым USB-диском
(`test-host/engine_host`) и тестовые программы; `test-host/run_all.sh` запускает тесты.
