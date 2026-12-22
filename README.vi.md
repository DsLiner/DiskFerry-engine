<!-- languages: keep this line the same in every README -->
[English](README.md) · [한국어](README.ko.md) · [日本語](README.ja.md) · [简体中文](README.zh-CN.md) · [繁體中文](README.zh-TW.md) · [Español](README.es.md) · [Português](README.pt.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [Русский](README.ru.md) · [Türkçe](README.tr.md) · [Bahasa Indonesia](README.id.md) · **Tiếng Việt** · [ไทย](README.th.md) · [हिन्दी](README.hi.md) · [العربية](README.ar.md)

# Công cụ NTFS của DiskFerry

> Đây là bản dịch. Nếu khác với [README tiếng Anh](README.md), văn bản tiếng Anh được ưu tiên.

Mã nguồn của chương trình công cụ NTFS mà ứng dụng Android DiskFerry chạy
(`lib/arm64-v8a/libntfs_engine.so` bên trong ứng dụng). Mỗi bản phát hành ứng dụng được gắn thẻ tại đây với
cùng số phiên bản (`v1.0.0`, ...), vì vậy thẻ đó chính là mã nguồn chính xác của công cụ trong bản phát hành đó.

Công cụ này là phần mềm tự do theo GNU General Public License, phiên bản 2 hoặc (tùy bạn chọn) bất kỳ phiên bản
nào mới hơn — xem `COPYING`. Đây là một chương trình riêng: ứng dụng khởi chạy nó như một tiến trình con và chỉ
giao tiếp với nó qua giao thức yêu cầu/phản hồi trên một socket cục bộ (mô tả ở đầu `engine.c`). Giao diện
người dùng của ứng dụng không thuộc chương trình này.

## Nội dung

- `ntfs-3g/` — libntfs-3g 2026.11.30 (Tuxera Inc. và những người đóng góp), mã nguồn thư viện không chỉnh sửa
  cùng các tệp `config-*.h` dùng cho Android và cho kiểm thử trên máy tính.
- `engine.c` — máy chủ socket (giao thức, quản lý handle, vòng đời tiến trình).
- `usb_bot.c`, `usb_uas.c` — truyền tải USB Mass Storage (Bulk-Only và USB Attached SCSI) trên usbfs của Linux.
- `blockdev.c`, `partition.c`, `ntfs_bridge.c`, `trace.c` — bộ nhớ đệm khối, bảng phân vùng, API tệp trên
  libntfs-3g, nhật ký chẩn đoán.
- `CMakeLists.txt` — tập lệnh build cho Android.
- `test-host/` — bộ kiểm thử trên máy tính (ổ USB giả lập, kiểm thử giao thức).

## Build

Cho Android, giống như ứng dụng, với Android NDK r29 (29.0.14206865):

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

Kết quả, `build/libntfs_engine.so`, là một tệp thực thi (Android chỉ cho ứng dụng chạy chương trình từ thư mục
thư viện native của chúng, nơi tên tệp phải có dạng `lib*.so`).

Trên máy tính Linux, `make -C test-host` build công cụ với một ổ USB giả lập (`test-host/engine_host`) và các
chương trình kiểm thử; `test-host/run_all.sh` chạy các bài kiểm thử.
