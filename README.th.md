<!-- languages: keep this line the same in every README -->
[English](README.md) · [한국어](README.ko.md) · [日本語](README.ja.md) · [简体中文](README.zh-CN.md) · [繁體中文](README.zh-TW.md) · [Español](README.es.md) · [Português](README.pt.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [Русский](README.ru.md) · [Türkçe](README.tr.md) · [Bahasa Indonesia](README.id.md) · [Tiếng Việt](README.vi.md) · **ไทย** · [हिन्दी](README.hi.md) · [العربية](README.ar.md)

# เอนจิน NTFS ของ DiskFerry

> เอกสารนี้เป็นฉบับแปล หากเนื้อหาต่างจาก[ต้นฉบับภาษาอังกฤษ](README.md) ให้ยึดต้นฉบับ

ที่นี่เก็บซอร์สโค้ดของเอนจิน NTFS ที่ทำงานอยู่ภายในแอป DiskFerry สำหรับ Android (`lib/arm64-v8a/libntfs_engine.so`) ทุกครั้งที่ออกแอปเวอร์ชันใหม่ ที่นี่จะมีแท็กหมายเลขเดียวกันด้วย (เช่น `v1.0.0`) ซอร์สโค้ดที่แท็กนั้นตรงกับเอนจินที่อยู่ในแอปเวอร์ชันนั้นทุกประการ

เอนจินนี้เป็นซอฟต์แวร์เสรี ใช้ได้ตามเงื่อนไขของ GNU General Public License เวอร์ชัน 2 หรือจะเลือกเวอร์ชันที่ใหม่กว่าก็ได้ (ดู `COPYING`) เอนจินเป็นโปรแกรมที่แยกจากแอป แอปจะเปิดเอนจินขึ้นมาเป็นโพรเซสลูก และรับส่งกันแค่คำขอกับคำตอบผ่านซ็อกเก็ตภายในเครื่องเท่านั้น (คำอธิบายโปรโตคอลอยู่ที่ต้นไฟล์ `engine.c`) หน้าจอของแอปไม่ได้เป็นส่วนหนึ่งของโปรแกรมนี้

## มีอะไรบ้าง

- `ntfs-3g/` — libntfs-3g 2026.11.30 (Tuxera Inc. และผู้ร่วมพัฒนา) โค้ดของไลบรารีไม่ได้ดัดแปลง เพิ่มเพียงไฟล์ `config-*.h` สำหรับ Android และสำหรับการทดสอบบนคอมพิวเตอร์
- `engine.c` — เซิร์ฟเวอร์ซ็อกเก็ต ดูแลโปรโตคอล แฮนเดิล และการเริ่มและจบโพรเซส
- `usb_bot.c`, `usb_uas.c` — ชั้นรับส่งข้อมูลที่คุยกับที่เก็บข้อมูล USB ผ่าน usbfs ของ Linux (Bulk-Only และ USB Attached SCSI)
- `blockdev.c`, `partition.c`, `ntfs_bridge.c`, `trace.c` — แคชบล็อก ตารางพาร์ติชัน API ไฟล์ที่สร้างบน libntfs-3g และบันทึกการวินิจฉัย
- `CMakeLists.txt` — สคริปต์บิลด์สำหรับ Android
- `test-host/` — การทดสอบที่รันบนคอมพิวเตอร์ (ดิสก์ USB จำลองและการทดสอบโปรโตคอล)

## การบิลด์

หากต้องการบิลด์สำหรับ Android แบบเดียวกับในแอป ให้ใช้ Android NDK r29 (29.0.14206865):

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

ผลลัพธ์คือ `build/libntfs_engine.so` ซึ่งดูจากชื่อเหมือนเป็นไลบรารี แต่จริงๆ แล้วเป็นไฟล์ที่รันได้ เพราะใน Android แอปจะรันได้เฉพาะโปรแกรมที่อยู่ในโฟลเดอร์ไลบรารีเนทีฟของตัวเอง และไฟล์ในโฟลเดอร์นั้นต้องมีชื่อแบบ `lib*.so`

บนคอมพิวเตอร์ที่ใช้ Linux คำสั่ง `make -C test-host` จะบิลด์เอนจินที่ใช้ดิสก์ USB จำลอง (`test-host/engine_host`) พร้อมโปรแกรมทดสอบ ส่วน `test-host/run_all.sh` ใช้รันการทดสอบ
