<!-- languages: keep this line the same in every README -->
[English](README.md) · [한국어](README.ko.md) · [日本語](README.ja.md) · [简体中文](README.zh-CN.md) · [繁體中文](README.zh-TW.md) · [Español](README.es.md) · [Português](README.pt.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [Русский](README.ru.md) · [Türkçe](README.tr.md) · [Bahasa Indonesia](README.id.md) · [Tiếng Việt](README.vi.md) · [ไทย](README.th.md) · [हिन्दी](README.hi.md) · **العربية**

<div dir="rtl">

# محرّك NTFS لتطبيق DiskFerry

> هذه ترجمة. إذا اختلفت عن [ملف README بالإنجليزية](README.md)، فالنص الإنجليزي هو المعتمد.

الكود المصدري لبرنامج محرّك NTFS الذي يشغّله تطبيق Android ‏DiskFerry (الملف `lib/arm64-v8a/libntfs_engine.so`
داخل التطبيق). يُوسَم كل إصدار من التطبيق هنا بوسم يحمل رقم الإصدار نفسه (`v1.0.0`، ...)، لذا فالوسم هو الكود
المصدري الدقيق للمحرّك في ذلك الإصدار.

المحرّك برنامج حر مرخّص بموجب GNU General Public License، الإصدار 2 أو (حسب اختيارك) أي إصدار لاحق — راجع
`COPYING`. وهو برنامج مستقل: يشغّله التطبيق كعملية فرعية ولا يتواصل معه إلا عبر بروتوكول طلب/استجابة على مقبس
محلي (موصوف في بداية `engine.c`). واجهة المستخدم الخاصة بالتطبيق ليست جزءًا من هذا البرنامج.

## المحتويات

- `ntfs-3g/` — ‏libntfs-3g 2026.11.30 ‏(Tuxera Inc. والمساهمون)، مصادر المكتبة دون تعديل، إضافة إلى ملفات
  `config-*.h` المستخدمة لـ Android ولاختبارات سطح المكتب.
- `engine.c` — خادم المقبس (البروتوكول، سجل المقابض، دورة حياة العملية).
- `usb_bot.c`، `usb_uas.c` — نقل USB Mass Storage ‏(Bulk-Only وUSB Attached SCSI) فوق usbfs في Linux.
- `blockdev.c`، `partition.c`، `ntfs_bridge.c`، `trace.c` — ذاكرة التخزين المؤقت للكتل، جداول الأقسام،
  واجهة برمجة الملفات فوق libntfs-3g، تتبّع التشخيص.
- `CMakeLists.txt` — سكربت البناء لـ Android.
- `test-host/` — بيئة اختبار لسطح المكتب (قرص USB محاكى، اختبارات البروتوكول).

## البناء

لـ Android، كما يفعل التطبيق، باستخدام Android NDK r29 ‏(29.0.14206865):

</div>

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

<div dir="rtl">

الناتج `build/libntfs_engine.so` ملف تنفيذي (يسمح Android للتطبيقات بتشغيل البرامج من مجلد المكتبات الأصلية
فقط، ويجب أن تكون أسماء الملفات فيه بالشكل `lib*.so`).

على سطح مكتب Linux، يبني الأمر `make -C test-host` المحرّك مع قرص USB محاكى (`test-host/engine_host`) وبرامج
الاختبار، ويشغّل `test-host/run_all.sh` الاختبارات.

</div>
