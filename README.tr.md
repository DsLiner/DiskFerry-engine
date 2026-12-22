<!-- languages: keep this line the same in every README -->
[English](README.md) · [한국어](README.ko.md) · [日本語](README.ja.md) · [简体中文](README.zh-CN.md) · [繁體中文](README.zh-TW.md) · [Español](README.es.md) · [Português](README.pt.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [Русский](README.ru.md) · **Türkçe** · [Bahasa Indonesia](README.id.md) · [Tiếng Việt](README.vi.md) · [ไทย](README.th.md) · [हिन्दी](README.hi.md) · [العربية](README.ar.md)

# DiskFerry NTFS motoru

> Bu bir çeviridir. [İngilizce README](README.md) ile farklılık olursa İngilizce metin geçerlidir.

DiskFerry Android uygulamasının çalıştırdığı NTFS motoru programının kaynak kodu (uygulamanın içindeki
`lib/arm64-v8a/libntfs_engine.so`). Uygulamanın her sürümü burada aynı sürüm numarasıyla etiketlenir
(`v1.0.0`, ...); yani etiket, o sürümdeki motorun tam kaynak kodudur.

Motor, GNU General Public License sürüm 2 veya (tercihinize göre) daha sonraki herhangi bir sürümü kapsamında
özgür yazılımdır — bkz. `COPYING`. Ayrı bir programdır: uygulama onu bir alt süreç olarak başlatır ve onunla
yalnızca yerel bir soket üzerinden istek/yanıt protokolüyle (`engine.c` dosyasının başında anlatılır) konuşur.
Uygulamanın kullanıcı arayüzü bu programın parçası değildir.

## İçerik

- `ntfs-3g/` — libntfs-3g 2026.11.30 (Tuxera Inc. ve katkıda bulunanlar), değiştirilmemiş kütüphane kaynakları
  ile Android ve masaüstü testleri için kullanılan `config-*.h` dosyaları.
- `engine.c` — soket sunucusu (protokol, tanıtıcı kaydı, süreç ömrü).
- `usb_bot.c`, `usb_uas.c` — Linux usbfs üzerinde USB Mass Storage aktarımları (Bulk-Only ve USB Attached SCSI).
- `blockdev.c`, `partition.c`, `ntfs_bridge.c`, `trace.c` — blok önbelleği, bölüm tabloları, libntfs-3g
  üzerindeki dosya API'si, tanılama izi.
- `CMakeLists.txt` — Android için derleme betiği.
- `test-host/` — masaüstü test ortamı (öykünülen USB disk, protokol testleri).

## Derleme

Android için, uygulamanın yaptığı gibi, Android NDK r29 (29.0.14206865) ile:

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

Sonuç olan `build/libntfs_engine.so` bir çalıştırılabilir dosyadır (Android, uygulamaların yalnızca yerel
kütüphane klasörlerindeki programları çalıştırmasına izin verir; bu klasördeki dosyaların adı `lib*.so`
olmalıdır).

Bir Linux masaüstünde `make -C test-host`, öykünülen bir USB diskle çalışan motoru (`test-host/engine_host`)
ve test programlarını derler; `test-host/run_all.sh` testleri çalıştırır.
