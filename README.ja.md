<!-- languages: keep this line the same in every README -->
[English](README.md) · [한국어](README.ko.md) · **日本語** · [简体中文](README.zh-CN.md) · [繁體中文](README.zh-TW.md) · [Español](README.es.md) · [Português](README.pt.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [Русский](README.ru.md) · [Türkçe](README.tr.md) · [Bahasa Indonesia](README.id.md) · [Tiếng Việt](README.vi.md) · [ไทย](README.th.md) · [हिन्दी](README.hi.md) · [العربية](README.ar.md)

# DiskFerry NTFS エンジン

> この文書は翻訳です。[英語の原文](README.md)と内容が異なる場合は、英語の原文が優先されます。

DiskFerry Android アプリが実行する NTFS エンジン プログラム（アプリ内の `lib/arm64-v8a/libntfs_engine.so`）の
ソースコードです。アプリをリリースするたびに同じバージョンのタグ（`v1.0.0` など）をここに付けるので、
そのタグがそのリリースに含まれるエンジンの正確なソースです。

エンジンは GNU General Public License バージョン 2、または（任意で）それ以降のバージョンのもとで配布される
フリーソフトウェアです。`COPYING` を参照してください。エンジンは独立したプログラムです。アプリはエンジンを
子プロセスとして起動し、ローカル ソケット上のリクエスト/レスポンス プロトコル（`engine.c` の冒頭で説明）
だけでエンジンと通信します。アプリのユーザー インターフェースはこのプログラムに含まれません。

## 内容

- `ntfs-3g/` — libntfs-3g 2026.11.30（Tuxera Inc. および貢献者）。変更していないライブラリのソースと、
  Android とデスクトップのテストに使う `config-*.h` ファイル。
- `engine.c` — ソケット サーバー（プロトコル、ハンドルの管理、プロセスの寿命）。
- `usb_bot.c`、`usb_uas.c` — Linux usbfs 上の USB マス ストレージ転送（Bulk-Only と USB Attached SCSI）。
- `blockdev.c`、`partition.c`、`ntfs_bridge.c`、`trace.c` — ブロック キャッシュ、パーティション テーブル、
  libntfs-3g の上のファイル API、診断トレース。
- `CMakeLists.txt` — Android 用のビルド スクリプト。
- `test-host/` — デスクトップのテスト環境（エミュレートした USB ディスク、プロトコルのテスト）。

## ビルド

アプリと同じく Android 向けに、Android NDK r29（29.0.14206865）でビルドするには:

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

できあがる `build/libntfs_engine.so` は実行ファイルです（Android のアプリはネイティブ ライブラリ フォルダの
プログラムしか実行できず、そのフォルダのファイル名は `lib*.so` でなければなりません）。

Linux デスクトップでは、`make -C test-host` でエミュレートした USB ディスクを使うエンジン
（`test-host/engine_host`）とテスト プログラムをビルドし、`test-host/run_all.sh` でテストを実行します。
