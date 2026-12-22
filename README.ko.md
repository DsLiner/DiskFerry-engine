<!-- languages: keep this line the same in every README -->
[English](README.md) · **한국어** · [日本語](README.ja.md) · [简体中文](README.zh-CN.md) · [繁體中文](README.zh-TW.md) · [Español](README.es.md) · [Português](README.pt.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [Русский](README.ru.md) · [Türkçe](README.tr.md) · [Bahasa Indonesia](README.id.md) · [Tiếng Việt](README.vi.md) · [ไทย](README.th.md) · [हिन्दी](README.hi.md) · [العربية](README.ar.md)

# DiskFerry NTFS 엔진

> 이 문서는 번역본입니다. [영어 원문](README.md)과 내용이 다르면 영어 원문을 따릅니다.

DiskFerry 안드로이드 앱이 실행하는 NTFS 엔진 프로그램(앱 안의 `lib/arm64-v8a/libntfs_engine.so`)의
소스 코드입니다. 앱을 출시할 때마다 같은 버전으로 이곳에 태그를 붙이므로(`v1.0.0`, ...), 그 태그가 곧
해당 출시판에 들어간 엔진의 정확한 소스입니다.

엔진은 GNU General Public License 버전 2 또는 (선택에 따라) 그 이후 버전으로 배포되는 자유
소프트웨어입니다. `COPYING`을 참고하세요. 엔진은 별도의 프로그램입니다. 앱은 엔진을 자식 프로세스로
실행하고, 로컬 소켓 위의 요청/응답 프로토콜(`engine.c` 첫머리에 설명)로만 엔진과 통신합니다.
앱의 사용자 인터페이스는 이 프로그램에 포함되지 않습니다.

## 구성

- `ntfs-3g/` — libntfs-3g 2026.11.30(Tuxera Inc. 및 기여자). 수정하지 않은 라이브러리 소스와,
  안드로이드 및 데스크톱 테스트에 쓰는 `config-*.h` 파일.
- `engine.c` — 소켓 서버(프로토콜, 핸들 관리, 프로세스 수명).
- `usb_bot.c`, `usb_uas.c` — Linux usbfs 위의 USB 대용량 저장장치 전송(Bulk-Only, USB Attached SCSI).
- `blockdev.c`, `partition.c`, `ntfs_bridge.c`, `trace.c` — 블록 캐시, 파티션 테이블,
  libntfs-3g 위의 파일 API, 진단 기록.
- `CMakeLists.txt` — 안드로이드용 빌드 스크립트.
- `test-host/` — 데스크톱 테스트 도구(에뮬레이트한 USB 디스크, 프로토콜 테스트).

## 빌드

앱과 같은 방식으로 안드로이드용으로 빌드하려면 Android NDK r29(29.0.14206865)로:

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

결과물 `build/libntfs_engine.so`는 실행 파일입니다(안드로이드에서 앱은 네이티브 라이브러리 폴더에 있는
프로그램만 실행할 수 있고, 그 폴더의 파일 이름은 `lib*.so`여야 합니다).

Linux 데스크톱에서는 `make -C test-host`로 에뮬레이트한 USB 디스크를 쓰는 엔진(`test-host/engine_host`)과
테스트 프로그램을 빌드하고, `test-host/run_all.sh`로 테스트를 실행합니다.
