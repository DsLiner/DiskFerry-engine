<!-- languages: keep this line the same in every README -->
[English](README.md) · [한국어](README.ko.md) · [日本語](README.ja.md) · **简体中文** · [繁體中文](README.zh-TW.md) · [Español](README.es.md) · [Português](README.pt.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [Русский](README.ru.md) · [Türkçe](README.tr.md) · [Bahasa Indonesia](README.id.md) · [Tiếng Việt](README.vi.md) · [ไทย](README.th.md) · [हिन्दी](README.hi.md) · [العربية](README.ar.md)

# DiskFerry NTFS 引擎

> 本文是译文。如与[英文原文](README.md)不一致，以英文原文为准。

这是 DiskFerry Android 应用所运行的 NTFS 引擎程序（应用中的 `lib/arm64-v8a/libntfs_engine.so`）的源代码。
应用每次发布时，都会在这里打上相同版本的标签（`v1.0.0` 等），因此该标签就是那个版本中引擎的确切源代码。

本引擎是依据 GNU General Public License 第 2 版或（由你选择）任何更高版本发布的自由软件，详见 `COPYING`。
引擎是一个独立的程序：应用将它作为子进程启动，只通过本地套接字上的请求/响应协议（在 `engine.c`
开头说明）与它通信。应用的用户界面不属于本程序。

## 内容

- `ntfs-3g/` — libntfs-3g 2026.11.30（Tuxera Inc. 及贡献者），未经修改的库源代码，以及 Android 和桌面测试
  所用的 `config-*.h` 文件。
- `engine.c` — 套接字服务器（协议、句柄管理、进程生命周期）。
- `usb_bot.c`、`usb_uas.c` — 基于 Linux usbfs 的 USB 大容量存储传输（Bulk-Only 和 USB Attached SCSI）。
- `blockdev.c`、`partition.c`、`ntfs_bridge.c`、`trace.c` — 块缓存、分区表、基于 libntfs-3g 的文件 API、
  诊断跟踪。
- `CMakeLists.txt` — Android 构建脚本。
- `test-host/` — 桌面测试工具（模拟的 USB 磁盘、协议测试）。

## 构建

与应用相同，针对 Android 使用 Android NDK r29（29.0.14206865）构建：

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

生成的 `build/libntfs_engine.so` 是一个可执行文件（Android 只允许应用运行其原生库文件夹中的程序，
而该文件夹中的文件名必须是 `lib*.so`）。

在 Linux 桌面上，`make -C test-host` 会构建使用模拟 USB 磁盘的引擎（`test-host/engine_host`）和测试程序，
`test-host/run_all.sh` 运行测试。
