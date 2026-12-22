<!-- languages: keep this line the same in every README -->
[English](README.md) · [한국어](README.ko.md) · [日本語](README.ja.md) · [简体中文](README.zh-CN.md) · **繁體中文** · [Español](README.es.md) · [Português](README.pt.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [Русский](README.ru.md) · [Türkçe](README.tr.md) · [Bahasa Indonesia](README.id.md) · [Tiếng Việt](README.vi.md) · [ไทย](README.th.md) · [हिन्दी](README.hi.md) · [العربية](README.ar.md)

# DiskFerry NTFS 引擎

> 本文為翻譯。如與[英文原文](README.md)有出入，以英文原文為準。

這個儲存庫是 DiskFerry Android 應用程式中所執行的 NTFS 引擎（`lib/arm64-v8a/libntfs_engine.so`）的原始碼。應用程式每次推出新版本，這裡都會加上相同版本號碼的標籤（例如 `v1.0.0`）。標籤指向的原始碼，與該版本應用程式中的引擎完全一致。

引擎是自由軟體，您可以依照 GNU General Public License 第 2 版的條款使用，也可以選擇任何更新的版本（見 `COPYING`）。引擎是獨立於應用程式的程式：應用程式將它當成子行程啟動，只透過本機 socket 與它交換請求和回應（通訊協定的說明在 `engine.c` 開頭）。應用程式的介面不屬於這個程式。

## 目錄結構

- `ntfs-3g/` — libntfs-3g 2026.11.30（Tuxera Inc. 及貢獻者）。函式庫的原始碼未經修改，只加入了用於 Android 和桌面測試的 `config-*.h` 檔案。
- `engine.c` — socket 伺服器，負責通訊協定、控制代碼管理，以及行程的啟動和結束。
- `usb_bot.c`、`usb_uas.c` — 透過 Linux usbfs 與 USB 儲存裝置通訊的傳輸層（Bulk-Only 和 USB Attached SCSI）。
- `blockdev.c`、`partition.c`、`ntfs_bridge.c`、`trace.c` — 區塊快取、分割區表、以 libntfs-3g 為基礎的檔案 API、診斷追蹤。
- `CMakeLists.txt` — Android 建置指令碼。
- `test-host/` — 在桌面系統上執行的測試（模擬 USB 磁碟、通訊協定測試）。

## 建置

若要像應用程式一樣建置 Android 版本，請使用 Android NDK r29（29.0.14206865）執行：

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

建置後得到的 `build/libntfs_engine.so` 看名稱像是函式庫，其實是執行檔。這是因為 Android 只允許應用程式執行原生函式庫資料夾中的程式，而該資料夾中的檔案必須命名為 `lib*.so`。

在 Linux 桌面系統上，執行 `make -C test-host` 可以建置使用模擬 USB 磁碟的引擎（`test-host/engine_host`）和測試程式，執行 `test-host/run_all.sh` 可以進行測試。
