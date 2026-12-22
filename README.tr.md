<!-- languages: keep this line the same in every README -->
[English](README.md) · [한국어](README.ko.md) · [日本語](README.ja.md) · [简体中文](README.zh-CN.md) · [繁體中文](README.zh-TW.md) · [Español](README.es.md) · [Português](README.pt.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [Русский](README.ru.md) · **Türkçe** · [Bahasa Indonesia](README.id.md) · [Tiếng Việt](README.vi.md) · [ไทย](README.th.md) · [हिन्दी](README.hi.md) · [العربية](README.ar.md)

# DiskFerry NTFS motoru

> Bu bir çeviridir. Farklılık olursa [İngilizce aslı](README.md) geçerlidir.

Bu depo, DiskFerry Android uygulamasının içinde çalışan NTFS motorunun (`lib/arm64-v8a/libntfs_engine.so`)
kaynak kodunu içerir. Uygulamanın yayımlanan her sürümü için burada da aynı numarayla bir etiket (tag)
oluşturulur (örneğin `v1.0.0`). Etiketin gösterdiği kod, o sürümdeki motorun koduyla birebir aynıdır.

Motor özgür yazılımdır; GNU General Public License sürüm 2'nin veya dilerseniz daha sonraki herhangi bir
sürümün koşullarına göre kullanabilirsiniz (bkz. `COPYING`). Uygulamadan ayrı bir programdır: Uygulama,
motoru alt süreç olarak başlatır ve onunla yalnızca yerel bir soket üzerinden istek ve yanıt alışverişi
yapar (protokol `engine.c` dosyasının başında açıklanmıştır). Uygulamanın arayüzü bu programa dahil
değildir.

## İçindekiler

- `ntfs-3g/` — libntfs-3g 2026.11.30 (Tuxera Inc. ve katkıda bulunanlar). Kütüphanenin kodu değiştirilmemiş,
  yalnızca Android ve bilgisayardaki testler için `config-*.h` dosyaları eklenmiştir.
- `engine.c` — soket sunucusu. Protokolü, tanıtıcıları (handle) ve sürecin başlayıp bitmesini yönetir.
- `usb_bot.c`, `usb_uas.c` — Linux usbfs üzerinden USB depolama aygıtıyla iletişim kuran aktarım katmanı
  (Bulk-Only ve USB Attached SCSI).
- `blockdev.c`, `partition.c`, `ntfs_bridge.c`, `trace.c` — blok önbelleği, bölüm tabloları, libntfs-3g
  tabanlı dosya API'si ve tanılama günlüğü.
- `CMakeLists.txt` — Android için derleme betiği.
- `test-host/` — bilgisayarda çalıştırılan testler (benzetimli USB diski ve protokol testleri).

## Derleme

Motoru uygulamadaki gibi Android için derlemek üzere Android NDK r29 (29.0.14206865) ile şunları çalıştırın:

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

Ortaya çıkan `build/libntfs_engine.so` adına bakılırsa kitaplık gibi görünür, ama aslında çalıştırılabilir
bir programdır. Çünkü Android'de uygulamalar yalnızca yerel kitaplık klasörlerindeki programları
çalıştırabilir ve bu klasördeki dosyaların adı `lib*.so` biçiminde olmak zorundadır.

Linux yüklü bir bilgisayarda `make -C test-host`, benzetimli USB diski kullanan motoru
(`test-host/engine_host`) ve test programlarını derler; `test-host/run_all.sh` testleri çalıştırır.
