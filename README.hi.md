<!-- languages: keep this line the same in every README -->
[English](README.md) · [한국어](README.ko.md) · [日本語](README.ja.md) · [简体中文](README.zh-CN.md) · [繁體中文](README.zh-TW.md) · [Español](README.es.md) · [Português](README.pt.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [Русский](README.ru.md) · [Türkçe](README.tr.md) · [Bahasa Indonesia](README.id.md) · [Tiếng Việt](README.vi.md) · [ไทย](README.th.md) · **हिन्दी** · [العربية](README.ar.md)

# DiskFerry NTFS इंजन

> यह अनुवाद है। अगर यह [अंग्रेज़ी README](README.md) से अलग हो, तो अंग्रेज़ी पाठ मान्य होगा।

उस NTFS इंजन प्रोग्राम का सोर्स कोड जिसे DiskFerry Android ऐप चलाता है (ऐप के अंदर
`lib/arm64-v8a/libntfs_engine.so`)। ऐप की हर रिलीज़ को यहां उसी वर्शन के टैग (`v1.0.0`, ...) से चिह्नित
किया जाता है, इसलिए वह टैग उस रिलीज़ के इंजन का बिल्कुल सही सोर्स है।

यह इंजन GNU General Public License, वर्शन 2 या (आपकी पसंद से) उसके बाद के किसी भी वर्शन के तहत मुफ़्त
सॉफ़्टवेयर है — `COPYING` देखें। यह एक अलग प्रोग्राम है: ऐप इसे चाइल्ड प्रोसेस के रूप में शुरू करता है और
इससे सिर्फ़ लोकल सॉकेट पर अनुरोध/जवाब प्रोटोकॉल (`engine.c` की शुरुआत में बताया गया) के ज़रिए बात करता है।
ऐप का यूज़र इंटरफ़ेस इस प्रोग्राम का हिस्सा नहीं है।

## सामग्री

- `ntfs-3g/` — libntfs-3g 2026.11.30 (Tuxera Inc. और योगदानकर्ता), बिना बदलाव के लाइब्रेरी सोर्स, साथ में
  Android और डेस्कटॉप टेस्ट के लिए इस्तेमाल होने वाली `config-*.h` फ़ाइलें।
- `engine.c` — सॉकेट सर्वर (प्रोटोकॉल, हैंडल रजिस्ट्री, प्रोसेस का जीवनकाल)।
- `usb_bot.c`, `usb_uas.c` — Linux usbfs पर USB Mass Storage ट्रांसपोर्ट (Bulk-Only और USB Attached SCSI)।
- `blockdev.c`, `partition.c`, `ntfs_bridge.c`, `trace.c` — ब्लॉक कैश, पार्टिशन टेबल, libntfs-3g के ऊपर
  फ़ाइल API, डायग्नोस्टिक ट्रेस।
- `CMakeLists.txt` — Android के लिए बिल्ड स्क्रिप्ट।
- `test-host/` — डेस्कटॉप टेस्ट हार्नेस (एम्युलेट की गई USB डिस्क, प्रोटोकॉल टेस्ट)।

## बिल्ड करना

Android के लिए, जैसे ऐप करता है, Android NDK r29 (29.0.14206865) के साथ:

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

नतीजा, `build/libntfs_engine.so`, एक एक्ज़ीक्यूटेबल है (Android ऐप्स को सिर्फ़ उनके नेटिव लाइब्रेरी फ़ोल्डर
से प्रोग्राम चलाने देता है, जहां फ़ाइलों के नाम `lib*.so` होने चाहिए)।

Linux डेस्कटॉप पर `make -C test-host` एम्युलेट की गई USB डिस्क वाला इंजन (`test-host/engine_host`) और टेस्ट
प्रोग्राम बनाता है; `test-host/run_all.sh` टेस्ट चलाता है।
