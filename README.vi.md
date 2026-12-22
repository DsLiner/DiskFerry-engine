<!-- languages: keep this line the same in every README -->
[English](README.md) · [한국어](README.ko.md) · [日本語](README.ja.md) · [简体中文](README.zh-CN.md) · [繁體中文](README.zh-TW.md) · [Español](README.es.md) · [Português](README.pt.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [Русский](README.ru.md) · [Türkçe](README.tr.md) · [Bahasa Indonesia](README.id.md) · **Tiếng Việt** · [ไทย](README.th.md) · [हिन्दी](README.hi.md) · [العربية](README.ar.md)

# Công cụ NTFS của DiskFerry

> Đây là bản dịch. Nếu có khác biệt, hãy theo [bản gốc tiếng Anh](README.md).

Kho này chứa mã nguồn của công cụ NTFS chạy bên trong ứng dụng Android DiskFerry
(`lib/arm64-v8a/libntfs_engine.so`). Mỗi khi ứng dụng ra phiên bản mới, ở đây cũng có một tag mang cùng số
phiên bản (ví dụ `v1.0.0`). Mã nguồn tại tag đó giống hệt công cụ có trong phiên bản ứng dụng ấy.

Công cụ này là phần mềm tự do: bạn có thể dùng theo các điều khoản của GNU General Public License phiên bản
2 hoặc, nếu muốn, bất kỳ phiên bản nào mới hơn (xem `COPYING`). Đây là chương trình tách biệt với ứng dụng:
ứng dụng khởi chạy nó dưới dạng tiến trình con và chỉ trao đổi yêu cầu và phản hồi qua một socket cục bộ
(giao thức được giải thích ở đầu tệp `engine.c`). Giao diện của ứng dụng không thuộc chương trình này.

## Nội dung

- `ntfs-3g/` — libntfs-3g 2026.11.30 (Tuxera Inc. và những người đóng góp). Mã của thư viện được giữ nguyên,
  chỉ thêm các tệp `config-*.h` cho Android và cho việc kiểm thử trên máy tính.
- `engine.c` — máy chủ socket, phụ trách giao thức, các handle, việc khởi động và kết thúc tiến trình.
- `usb_bot.c`, `usb_uas.c` — lớp truyền dữ liệu, giao tiếp với bộ nhớ USB qua usbfs của Linux (Bulk-Only và
  USB Attached SCSI).
- `blockdev.c`, `partition.c`, `ntfs_bridge.c`, `trace.c` — bộ nhớ đệm khối, bảng phân vùng, API tệp dựa
  trên libntfs-3g và nhật ký chẩn đoán.
- `CMakeLists.txt` — tập lệnh biên dịch cho Android.
- `test-host/` — các bài kiểm thử chạy trên máy tính (ổ USB giả lập và kiểm thử giao thức).

## Biên dịch

Để biên dịch cho Android giống như trong ứng dụng, hãy dùng Android NDK r29 (29.0.14206865):

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

Kết quả là `build/libntfs_engine.so`. Nhìn tên thì giống thư viện nhưng đây là tệp thực thi. Lý do là trên
Android, ứng dụng chỉ được chạy các chương trình nằm trong thư mục thư viện gốc của mình, và tệp trong thư
mục đó phải có tên dạng `lib*.so`.

Trên máy tính Linux, `make -C test-host` biên dịch công cụ dùng ổ USB giả lập (`test-host/engine_host`) cùng
các chương trình kiểm thử, còn `test-host/run_all.sh` chạy các bài kiểm thử.
