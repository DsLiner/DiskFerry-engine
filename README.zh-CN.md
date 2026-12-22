<!-- languages: keep this line the same in every README -->
[English](README.md) · [한국어](README.ko.md) · [日本語](README.ja.md) · **简体中文** · [繁體中文](README.zh-TW.md) · [Español](README.es.md) · [Português](README.pt.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [Русский](README.ru.md) · [Türkçe](README.tr.md) · [Bahasa Indonesia](README.id.md) · [Tiếng Việt](README.vi.md) · [ไทย](README.th.md) · [हिन्दी](README.hi.md) · [العربية](README.ar.md)

# DiskFerry NTFS 引擎

> 本文为译文。如与[英文原文](README.md)有出入，以英文原文为准。

本仓库是 DiskFerry Android 应用中所运行的 NTFS 引擎（`lib/arm64-v8a/libntfs_engine.so`）的源代码。应用每次发布新版本，这里都会打上相同版本号的标签（例如 `v1.0.0`）。标签指向的源代码，与该版本应用中的引擎完全一致。

引擎是自由软件，您可以按照 GNU General Public License 第 2 版的条款使用，也可以选择任何更高版本（见 `COPYING`）。引擎是独立于应用的程序：应用将它作为子进程启动，只通过本地套接字与它交换请求和响应（协议说明见 `engine.c` 开头）。应用的界面不属于这个程序。

## 目录结构

- `ntfs-3g/` — libntfs-3g 2026.11.30（Tuxera Inc. 及贡献者）。库的源代码未作改动，只添加了用于 Android 和桌面测试的 `config-*.h` 文件。
- `engine.c` — 套接字服务器，负责协议、句柄管理以及进程的启动和退出。
- `usb_bot.c`、`usb_uas.c` — 通过 Linux usbfs 与 USB 存储设备通信的传输层（Bulk-Only 和 USB Attached SCSI）。
- `blockdev.c`、`partition.c`、`ntfs_bridge.c`、`trace.c` — 块缓存、分区表、基于 libntfs-3g 的文件 API、诊断跟踪。
- `CMakeLists.txt` — Android 构建脚本。
- `test-host/` — 在桌面系统上运行的测试（模拟 USB 磁盘、协议测试）。

## 构建

要像应用一样构建 Android 版本，请使用 Android NDK r29（29.0.14206865）运行：

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

构建后得到的 `build/libntfs_engine.so` 看名字像是库，其实是可执行文件。这是因为 Android 只允许应用运行原生库目录中的程序，而该目录中的文件必须命名为 `lib*.so`。

在 Linux 桌面系统上，运行 `make -C test-host` 可以构建使用模拟 USB 磁盘的引擎（`test-host/engine_host`）和测试程序，运行 `test-host/run_all.sh` 可以执行测试。
