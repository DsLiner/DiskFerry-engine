<!-- languages: keep this line the same in every README -->
[English](README.md) · [한국어](README.ko.md) · [日本語](README.ja.md) · [简体中文](README.zh-CN.md) · [繁體中文](README.zh-TW.md) · [Español](README.es.md) · [Português](README.pt.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [Русский](README.ru.md) · [Türkçe](README.tr.md) · [Bahasa Indonesia](README.id.md) · [Tiếng Việt](README.vi.md) · **ไทย** · [हिन्दी](README.hi.md) · [العربية](README.ar.md)

# เอนจิน NTFS ของ DiskFerry

> เอกสารนี้เป็นฉบับแปล หากเนื้อหาไม่ตรงกับ [README ภาษาอังกฤษ](README.md) ให้ยึดตามฉบับภาษาอังกฤษ

ซอร์สโค้ดของโปรแกรมเอนจิน NTFS ที่แอป Android DiskFerry เรียกใช้ (`lib/arm64-v8a/libntfs_engine.so`
ภายในแอป) แอปทุกรุ่นที่เผยแพร่จะมีแท็กที่นี่ด้วยหมายเลขรุ่นเดียวกัน (`v1.0.0`, ...) ดังนั้นแท็กจึงเป็นซอร์ส
ของเอนจินในรุ่นนั้นอย่างตรงทุกประการ

เอนจินนี้เป็นซอฟต์แวร์เสรีภายใต้ GNU General Public License เวอร์ชัน 2 หรือ (ตามที่คุณเลือก) เวอร์ชัน
ใดก็ได้ที่ใหม่กว่า — ดู `COPYING` เอนจินเป็นโปรแกรมแยกต่างหาก แอปเริ่มเอนจินเป็นโพรเซสลูก และสื่อสารกับเอนจิน
ผ่านโปรโตคอลคำขอ/คำตอบบนซ็อกเก็ตภายในเครื่องเท่านั้น (อธิบายไว้ที่ต้นไฟล์ `engine.c`) ส่วนติดต่อผู้ใช้ของแอป
ไม่ได้เป็นส่วนหนึ่งของโปรแกรมนี้

## เนื้อหา

- `ntfs-3g/` — libntfs-3g 2026.11.30 (Tuxera Inc. และผู้ร่วมพัฒนา) ซอร์สของไลบรารีที่ไม่ได้แก้ไข พร้อมไฟล์
  `config-*.h` ที่ใช้สำหรับ Android และสำหรับการทดสอบบนเดสก์ท็อป
- `engine.c` — เซิร์ฟเวอร์ซ็อกเก็ต (โปรโตคอล, การจัดการแฮนเดิล, อายุของโพรเซส)
- `usb_bot.c`, `usb_uas.c` — การรับส่งแบบ USB Mass Storage (Bulk-Only และ USB Attached SCSI) ผ่าน usbfs ของ Linux
- `blockdev.c`, `partition.c`, `ntfs_bridge.c`, `trace.c` — แคชบล็อก, ตารางพาร์ติชัน, API ไฟล์บน
  libntfs-3g, บันทึกการวินิจฉัย
- `CMakeLists.txt` — สคริปต์บิลด์สำหรับ Android
- `test-host/` — ชุดทดสอบบนเดสก์ท็อป (ดิสก์ USB จำลอง, การทดสอบโปรโตคอล)

## การบิลด์

สำหรับ Android แบบเดียวกับที่แอปทำ ด้วย Android NDK r29 (29.0.14206865):

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

ผลลัพธ์ `build/libntfs_engine.so` เป็นไฟล์ที่รันได้ (Android อนุญาตให้แอปรันโปรแกรมได้เฉพาะจากโฟลเดอร์
ไลบรารีเนทีฟของแอป และไฟล์ในโฟลเดอร์นั้นต้องมีชื่อแบบ `lib*.so`)

บนเดสก์ท็อป Linux คำสั่ง `make -C test-host` จะบิลด์เอนจินที่ใช้ดิสก์ USB จำลอง (`test-host/engine_host`)
และโปรแกรมทดสอบ ส่วน `test-host/run_all.sh` ใช้รันการทดสอบ
