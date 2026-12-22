<!-- languages: keep this line the same in every README -->
[English](README.md) · [한국어](README.ko.md) · [日本語](README.ja.md) · [简体中文](README.zh-CN.md) · [繁體中文](README.zh-TW.md) · [Español](README.es.md) · [Português](README.pt.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [Русский](README.ru.md) · [Türkçe](README.tr.md) · [Bahasa Indonesia](README.id.md) · [Tiếng Việt](README.vi.md) · [ไทย](README.th.md) · **हिन्दी** · [العربية](README.ar.md)

# DiskFerry का NTFS इंजन

> यह अनुवाद है। अगर यह [अंग्रेज़ी के मूल दस्तावेज़](README.md) से अलग हो, तो मूल दस्तावेज़ ही मान्य होगा।

यहां उस NTFS इंजन का सोर्स कोड है जो DiskFerry के Android ऐप के अंदर चलता है (`lib/arm64-v8a/libntfs_engine.so`)। ऐप
का हर नया वर्शन रिलीज़ होने पर यहां भी उसी नंबर का टैग बनाया जाता है (जैसे, `v1.0.0`)। उस टैग पर ठीक वही सोर्स कोड
मिलता है जो ऐप के उस वर्शन के इंजन का है।

यह इंजन मुक्त सॉफ़्टवेयर है। इसे GNU General Public License के वर्शन 2 या अपनी पसंद से उसके बाद के किसी भी वर्शन की शर्तों पर
इस्तेमाल किया जा सकता है (`COPYING` देखें)। यह ऐप से अलग एक प्रोग्राम है: ऐप इसे चाइल्ड प्रोसेस के तौर पर शुरू करता है और लोकल
सॉकेट के ज़रिए इससे सिर्फ़ अनुरोध और जवाब का लेन-देन करता है (प्रोटोकॉल `engine.c` की शुरुआत में समझाया गया है)। ऐप का इंटरफ़ेस
इस प्रोग्राम का हिस्सा नहीं है।

## यहां क्या-क्या है

- `ntfs-3g/` — libntfs-3g 2026.11.30 (Tuxera Inc. और योगदान देने वाले लोग)। लाइब्रेरी के कोड में कोई बदलाव नहीं किया
  गया है। सिर्फ़ Android और कंप्यूटर पर होने वाले टेस्ट के लिए `config-*.h` फ़ाइलें जोड़ी गई हैं।
- `engine.c` — सॉकेट सर्वर। प्रोटोकॉल, हैंडल और प्रोसेस को शुरू और बंद करने का काम यही संभालता है।
- `usb_bot.c`, `usb_uas.c` — ट्रांसपोर्ट लेयर, जो Linux के usbfs के ज़रिए USB स्टोरेज से बात करती है (Bulk-Only और USB
  Attached SCSI)।
- `blockdev.c`, `partition.c`, `ntfs_bridge.c`, `trace.c` — ब्लॉक कैश, पार्टिशन टेबल, libntfs-3g पर बना फ़ाइल API
  और डायग्नोस्टिक लॉग।
- `CMakeLists.txt` — Android के लिए बिल्ड स्क्रिप्ट।
- `test-host/` — कंप्यूटर पर चलने वाले टेस्ट (नकली USB डिस्क और प्रोटोकॉल के टेस्ट)।

## बिल्ड कैसे करें

ऐप की तरह Android के लिए बिल्ड करने के लिए, Android NDK r29 (29.0.14206865) के साथ यह चलाएं:

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

इससे `build/libntfs_engine.so` बनती है। नाम से यह लाइब्रेरी लगती है, लेकिन असल में यह चलने वाला प्रोग्राम है। वजह यह है कि
Android में ऐप सिर्फ़ अपने नेटिव लाइब्रेरी फ़ोल्डर के प्रोग्राम चला सकते हैं और उस फ़ोल्डर की फ़ाइलों का नाम `lib*.so` जैसा होना
चाहिए।

Linux वाले कंप्यूटर पर `make -C test-host` से नकली USB डिस्क वाला इंजन (`test-host/engine_host`) और टेस्ट प्रोग्राम
बिल्ड होते हैं। टेस्ट `test-host/run_all.sh` से चलते हैं।
