<!-- languages: keep this line the same in every README -->
[English](README.md) · [한국어](README.ko.md) · [日本語](README.ja.md) · [简体中文](README.zh-CN.md) · [繁體中文](README.zh-TW.md) · [Español](README.es.md) · [Português](README.pt.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [Русский](README.ru.md) · [Türkçe](README.tr.md) · [Bahasa Indonesia](README.id.md) · [Tiếng Việt](README.vi.md) · [ไทย](README.th.md) · [हिन्दी](README.hi.md) · **العربية**

<div dir="rtl">

# محرّك NTFS لتطبيق DiskFerry

> هذه ترجمة. إذا اختلفت عن [الأصل الإنجليزي](README.md)، فالمرجع هو الأصل.

يضم هذا المستودع الكود المصدري لمحرّك NTFS الذي يعمل داخل تطبيق DiskFerry لنظام Android
‏(`lib/arm64-v8a/libntfs_engine.so`). ومع كل إصدار من التطبيق يُنشأ هنا وسم (tag) بالرقم نفسه (مثل `v1.0.0`)،
ويشير هذا الوسم إلى الكود المصدري للمحرّك الموجود في ذلك الإصدار تمامًا.

المحرّك برنامج حر يمكنك استخدامه وفق شروط GNU General Public License، الإصدار 2 أو أي إصدار لاحق إن أردت
(راجع `COPYING`). وهو برنامج منفصل عن التطبيق: يشغّله التطبيق كعملية فرعية، ويقتصر التواصل بينهما على تبادل
الطلبات والردود عبر مقبس محلي (البروتوكول مشروح في بداية `engine.c`). أما واجهة التطبيق فليست جزءًا من هذا
البرنامج.

## المحتويات

- `ntfs-3g/` — ‏libntfs-3g 2026.11.30 ‏(Tuxera Inc. والمساهمون). كود المكتبة دون أي تعديل، وأُضيفت إليه فقط
  ملفات `config-*.h` الخاصة بنظام Android وبالاختبارات على الكمبيوتر.
- `engine.c` — خادم المقبس، ويتولى البروتوكول والمقابض وبدء العملية وإنهاءها.
- `usb_bot.c`، `usb_uas.c` — طبقة النقل التي تتواصل مع وحدة تخزين USB عبر usbfs في Linux ‏(Bulk-Only وUSB
  Attached SCSI).
- `blockdev.c`، `partition.c`، `ntfs_bridge.c`، `trace.c` — ذاكرة تخزين مؤقت للكتل، وجداول الأقسام، وواجهة
  برمجية للملفات مبنية على libntfs-3g، وسجل التشخيص.
- `CMakeLists.txt` — سكربت البناء لنظام Android.
- `test-host/` — اختبارات تُشغَّل على الكمبيوتر (قرص USB افتراضي واختبارات البروتوكول).

## البناء

لبناء المحرّك لنظام Android كما في التطبيق، استخدم Android NDK r29 ‏(29.0.14206865):

</div>

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

<div dir="rtl">

الناتج هو `build/libntfs_engine.so`. يوحي اسمه بأنه مكتبة، لكنه في الواقع ملف تنفيذي؛ فلا يمكن للتطبيقات في
Android سوى تشغيل البرامج الموجودة في مجلد المكتبات الأصلية الخاص بها، ويجب أن تكون أسماء الملفات في هذا
المجلد بالشكل `lib*.so`.

على جهاز كمبيوتر يعمل بنظام Linux، يبني الأمر `make -C test-host` المحرّك مع قرص USB افتراضي
(`test-host/engine_host`) وبرامج الاختبار، ويشغّل `test-host/run_all.sh` الاختبارات.

</div>
