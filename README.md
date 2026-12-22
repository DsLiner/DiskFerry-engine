<!-- languages: keep this line the same in every README -->
**English** · [한국어](README.ko.md) · [日本語](README.ja.md) · [简体中文](README.zh-CN.md) · [繁體中文](README.zh-TW.md) · [Español](README.es.md) · [Português](README.pt.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [Русский](README.ru.md) · [Türkçe](README.tr.md) · [Bahasa Indonesia](README.id.md) · [Tiếng Việt](README.vi.md) · [ไทย](README.th.md) · [हिन्दी](README.hi.md) · [العربية](README.ar.md)

# DiskFerry NTFS engine

Source code of the NTFS engine program that the DiskFerry Android app runs
(`lib/arm64-v8a/libntfs_engine.so` inside the app). Each app release is
tagged here with the same version (`v1.0.0`, ...), so the tag is the exact
source of the engine in that release.

The engine is free software under the GNU General Public License, version 2
or (at your option) any later version — see `COPYING`. It is a separate
program: the app starts it as a child process and talks to it only through
a request/response protocol over a local socket (described at the top of
`engine.c`). The app's user interface is not part of this program.

## Contents

- `ntfs-3g/` — libntfs-3g 2026.11.30 (Tuxera Inc. and contributors),
  unmodified library sources plus the `config-*.h` files used for Android
  and for the desktop tests.
- `engine.c` — the socket server (protocol, handle registry, process life).
- `usb_bot.c`, `usb_uas.c` — USB Mass Storage transports (Bulk-Only and USB
  Attached SCSI) over Linux usbfs.
- `blockdev.c`, `partition.c`, `ntfs_bridge.c`, `trace.c` — block cache,
  partition tables, the file API on top of libntfs-3g, diagnostic trace.
- `CMakeLists.txt` — the build script used for Android.
- `test-host/` — desktop test harness (emulated USB disk, protocol tests).

## Building

For Android, as the app does, with Android NDK r29 (29.0.14206865):

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

The result, `build/libntfs_engine.so`, is an executable (Android lets apps
run programs only from their native library folder, where files must be
named `lib*.so`).

On a Linux desktop, `make -C test-host` builds the engine with an emulated
USB disk (`test-host/engine_host`) and the test programs;
`test-host/run_all.sh` runs the tests.
