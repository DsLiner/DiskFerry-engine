<!-- languages: keep this line the same in every README -->
[English](README.md) · **한국어** · [日本語](README.ja.md) · [简体中文](README.zh-CN.md) · [繁體中文](README.zh-TW.md) · [Español](README.es.md) · [Português](README.pt.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [Русский](README.ru.md) · [Türkçe](README.tr.md) · [Bahasa Indonesia](README.id.md) · [Tiếng Việt](README.vi.md) · [ไทย](README.th.md) · [हिन्दी](README.hi.md) · [العربية](README.ar.md)

# DiskFerry NTFS 엔진

> 번역본입니다. [영어 원문](README.md)과 내용이 다르면 영어 원문이 우선합니다.

DiskFerry 안드로이드 앱 안에서 실행되는 NTFS 엔진(`lib/arm64-v8a/libntfs_engine.so`)의 소스 코드입니다. 앱을
출시할 때마다 이 저장소에도 같은 버전의 태그(`v1.0.0` 등)를 붙입니다. 태그가 가리키는 소스는 그 버전의 앱에
들어 있는 엔진과 정확히 같습니다.

엔진은 자유 소프트웨어이며, GNU General Public License 버전 2 또는 원하는 경우 그 이후 버전의 조건에 따라 쓸
수 있습니다(`COPYING` 참고). 앱과는 별개의 프로그램입니다. 앱은 엔진을 자식 프로세스로 실행하고, 로컬
소켓으로 요청과 응답만 주고받습니다(프로토콜은 `engine.c` 맨 위에 설명되어 있습니다). 앱의 화면(UI)은 이
프로그램에 포함되지 않습니다.

## 구성

- `ntfs-3g/` — libntfs-3g 2026.11.30(Tuxera Inc. 외 기여자). 라이브러리 소스는 수정하지 않았고,
  안드로이드용과 데스크톱 테스트용 `config-*.h` 파일만 더했습니다.
- `engine.c` — 소켓 서버. 프로토콜, 핸들 관리, 프로세스의 시작과 종료를 맡습니다.
- `usb_bot.c`, `usb_uas.c` — Linux usbfs로 USB 저장장치와 통신하는 전송 계층(Bulk-Only, USB Attached SCSI).
- `blockdev.c`, `partition.c`, `ntfs_bridge.c`, `trace.c` — 블록 캐시, 파티션 테이블, libntfs-3g를 이용한
  파일 API, 진단 기록.
- `CMakeLists.txt` — 안드로이드용 빌드 스크립트.
- `test-host/` — 데스크톱에서 실행하는 테스트(가상 USB 디스크, 프로토콜 테스트).

## 빌드

앱과 똑같이 안드로이드용으로 빌드하려면 Android NDK r29(29.0.14206865)로 다음을 실행합니다.

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

빌드가 끝나면 `build/libntfs_engine.so`가 생깁니다. 이름은 라이브러리 같지만 실행 파일입니다. 안드로이드
앱은 네이티브 라이브러리 폴더에 있는 프로그램만 실행할 수 있고, 이 폴더의 파일 이름은 `lib*.so`여야 하기
때문입니다.

Linux 데스크톱에서는 `make -C test-host`로 가상 USB 디스크를 쓰는 엔진(`test-host/engine_host`)과 테스트
프로그램을 빌드하고, `test-host/run_all.sh`로 테스트를 실행합니다.
