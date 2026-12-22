<!-- languages: keep this line the same in every README -->
[English](README.md) · [한국어](README.ko.md) · [日本語](README.ja.md) · [简体中文](README.zh-CN.md) · [繁體中文](README.zh-TW.md) · [Español](README.es.md) · [Português](README.pt.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · **Русский** · [Türkçe](README.tr.md) · [Bahasa Indonesia](README.id.md) · [Tiếng Việt](README.vi.md) · [ไทย](README.th.md) · [हिन्दी](README.hi.md) · [العربية](README.ar.md)

# Движок NTFS для DiskFerry

> Это перевод. Если он расходится с [английским оригиналом](README.md), верен оригинал.

Здесь хранится исходный код движка NTFS, который работает внутри Android-приложения DiskFerry
(`lib/arm64-v8a/libntfs_engine.so`). Для каждой выпущенной версии приложения здесь создаётся тег с тем же
номером (например, `v1.0.0`). Он указывает ровно на тот исходный код движка, который вошёл в эту версию.

Движок — свободная программа: его можно использовать на условиях GNU General Public License версии 2 или, по
вашему выбору, любой более поздней (см. `COPYING`). Это отдельная от приложения программа: приложение
запускает движок как дочерний процесс и лишь обменивается с ним запросами и ответами через локальный сокет
(протокол описан в начале `engine.c`). Интерфейс приложения в эту программу не входит.

## Что внутри

- `ntfs-3g/` — libntfs-3g 2026.11.30 (Tuxera Inc. и другие авторы). Код библиотеки не изменён, добавлены
  только файлы `config-*.h` для Android и для тестов на компьютере.
- `engine.c` — сервер сокетов: отвечает за протокол, дескрипторы, запуск и завершение процесса.
- `usb_bot.c`, `usb_uas.c` — транспортный уровень, который общается с USB-накопителем через usbfs в Linux
  (Bulk-Only и USB Attached SCSI).
- `blockdev.c`, `partition.c`, `ntfs_bridge.c`, `trace.c` — кэш блоков, таблицы разделов, файловый API на
  основе libntfs-3g и журнал диагностики.
- `CMakeLists.txt` — скрипт сборки для Android.
- `test-host/` — тесты, которые запускаются на компьютере (имитация USB-диска и проверка протокола).

## Сборка

Чтобы собрать движок для Android так же, как в приложении, используйте Android NDK r29 (29.0.14206865):

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

Полученный файл `build/libntfs_engine.so` по названию похож на библиотеку, но это исполняемая программа.
Дело в том, что приложения на Android могут запускать программы только из своей папки с нативными
библиотеками, а файлы в ней должны называться `lib*.so`.

На компьютере с Linux команда `make -C test-host` собирает движок с имитацией USB-диска
(`test-host/engine_host`) и тестовые программы, а `test-host/run_all.sh` запускает тесты.
