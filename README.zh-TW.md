<!-- languages: keep this line the same in every README -->
[English](README.md) · [한국어](README.ko.md) · [日本語](README.ja.md) · [简体中文](README.zh-CN.md) · **繁體中文** · [Español](README.es.md) · [Português](README.pt.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [Русский](README.ru.md) · [Türkçe](README.tr.md) · [Bahasa Indonesia](README.id.md) · [Tiếng Việt](README.vi.md) · [ไทย](README.th.md) · [हिन्दी](README.hi.md) · [العربية](README.ar.md)

# DiskFerry NTFS 引擎

> 本文為譯文。如與[英文原文](README.md)不一致，以英文原文為準。

這是 DiskFerry Android 應用程式所執行的 NTFS 引擎程式（應用程式中的 `lib/arm64-v8a/libntfs_engine.so`）的
原始碼。應用程式每次發布時，都會在這裡加上相同版本的標籤（`v1.0.0` 等），因此該標籤就是那個版本中引擎的
確切原始碼。

本引擎是依照 GNU General Public License 第 2 版或（依你選擇）任何更新版本發布的自由軟體，詳見 `COPYING`。
引擎是獨立的程式：應用程式將它作為子程序啟動，只透過本機通訊端上的要求/回應協定（在 `engine.c` 開頭說明）
與它通訊。應用程式的使用者介面不屬於本程式。

## 內容

- `ntfs-3g/` — libntfs-3g 2026.11.30（Tuxera Inc. 及貢獻者），未經修改的程式庫原始碼，以及 Android 和
  桌面測試所用的 `config-*.h` 檔案。
- `engine.c` — 通訊端伺服器（協定、控制代碼管理、程序生命週期）。
- `usb_bot.c`、`usb_uas.c` — 以 Linux usbfs 為基礎的 USB 大量儲存傳輸（Bulk-Only 和 USB Attached SCSI）。
- `blockdev.c`、`partition.c`、`ntfs_bridge.c`、`trace.c` — 區塊快取、分割表、以 libntfs-3g 為基礎的檔案
  API、診斷追蹤。
- `CMakeLists.txt` — Android 建置指令碼。
- `test-host/` — 桌面測試工具（模擬的 USB 磁碟、協定測試）。

## 建置

與應用程式相同，針對 Android 使用 Android NDK r29（29.0.14206865）建置：

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

產生的 `build/libntfs_engine.so` 是可執行檔（Android 只允許應用程式執行其原生程式庫資料夾中的程式，
而該資料夾中的檔名必須是 `lib*.so`）。

在 Linux 桌面上，`make -C test-host` 會建置使用模擬 USB 磁碟的引擎（`test-host/engine_host`）和測試程式，
`test-host/run_all.sh` 則執行測試。
