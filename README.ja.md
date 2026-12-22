<!-- languages: keep this line the same in every README -->
[English](README.md) · [한국어](README.ko.md) · **日本語** · [简体中文](README.zh-CN.md) · [繁體中文](README.zh-TW.md) · [Español](README.es.md) · [Português](README.pt.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [Русский](README.ru.md) · [Türkçe](README.tr.md) · [Bahasa Indonesia](README.id.md) · [Tiếng Việt](README.vi.md) · [ไทย](README.th.md) · [हिन्दी](README.hi.md) · [العربية](README.ar.md)

# DiskFerry NTFS エンジン

> これは翻訳です。[英語の原文](README.md)と内容が異なる場合は、原文が優先されます。

Android アプリ DiskFerry の中で動く NTFS エンジン（`lib/arm64-v8a/libntfs_engine.so`）のソースコードです。アプリをリリースするたびに、このリポジトリにも同じバージョンのタグ（`v1.0.0` など）を付けます。タグが指すソースは、そのバージョンのアプリに入っているエンジンとまったく同じものです。

エンジンはフリーソフトウェアで、GNU General Public License のバージョン 2、または任意でそれ以降のバージョンの条件に従って利用できます（`COPYING` を参照）。アプリとは別のプログラムです。アプリはエンジンを子プロセスとして起動し、ローカルソケットでリクエストとレスポンスをやり取りするだけです（プロトコルは `engine.c` の冒頭で説明しています）。アプリの画面（UI）は、このプログラムには含まれません。

## 構成

- `ntfs-3g/` — libntfs-3g 2026.11.30（Tuxera Inc. とコントリビューター）。ライブラリのソースには手を加えず、Android 用とデスクトップテスト用の `config-*.h` だけを追加しています。
- `engine.c` — ソケットサーバー。プロトコル、ハンドルの管理、プロセスの起動と終了を受け持ちます。
- `usb_bot.c`、`usb_uas.c` — Linux の usbfs で USB ストレージと通信する転送層（Bulk-Only と USB Attached SCSI）。
- `blockdev.c`、`partition.c`、`ntfs_bridge.c`、`trace.c` — ブロックキャッシュ、パーティションテーブル、libntfs-3g を使ったファイル API、診断用のトレース。
- `CMakeLists.txt` — Android 用のビルドスクリプト。
- `test-host/` — デスクトップで実行するテスト（仮想 USB ディスク、プロトコルのテスト）。

## ビルド

アプリと同じように Android 向けにビルドするには、Android NDK r29（29.0.14206865）で次を実行します。

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

できあがる `build/libntfs_engine.so` は、名前はライブラリのようですが実行ファイルです。Android のアプリが実行できるのはネイティブライブラリのフォルダにあるプログラムだけで、そこに置くファイルの名前は `lib*.so` でなければならないためです。

Linux のデスクトップでは、`make -C test-host` で仮想 USB ディスクを使うエンジン（`test-host/engine_host`）とテストプログラムをビルドし、`test-host/run_all.sh` でテストを実行します。
