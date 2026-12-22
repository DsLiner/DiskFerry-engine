<!-- languages: keep this line the same in every README -->
[English](README.md) · [한국어](README.ko.md) · [日本語](README.ja.md) · [简体中文](README.zh-CN.md) · [繁體中文](README.zh-TW.md) · [Español](README.es.md) · [Português](README.pt.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · **Italiano** · [Русский](README.ru.md) · [Türkçe](README.tr.md) · [Bahasa Indonesia](README.id.md) · [Tiếng Việt](README.vi.md) · [ไทย](README.th.md) · [हिन्दी](README.hi.md) · [العربية](README.ar.md)

# Motore NTFS di DiskFerry

> Questa è una traduzione. In caso di differenze con il [README in inglese](README.md), vale il testo inglese.

Codice sorgente del programma motore NTFS eseguito dall'app Android DiskFerry
(`lib/arm64-v8a/libntfs_engine.so` all'interno dell'app). Ogni versione dell'app viene contrassegnata qui con
un tag dello stesso numero (`v1.0.0`, ...), quindi il tag è esattamente il sorgente del motore di quella versione.

Il motore è software libero distribuito con la GNU General Public License, versione 2 o (a tua scelta)
qualsiasi versione successiva — vedi `COPYING`. È un programma separato: l'app lo avvia come processo figlio
e comunica con esso solo tramite un protocollo richiesta/risposta su un socket locale (descritto all'inizio di
`engine.c`). L'interfaccia utente dell'app non fa parte di questo programma.

## Contenuto

- `ntfs-3g/` — libntfs-3g 2026.11.30 (Tuxera Inc. e collaboratori), sorgenti della libreria non modificati
  più i file `config-*.h` usati per Android e per i test su desktop.
- `engine.c` — il server socket (protocollo, registro degli handle, ciclo di vita del processo).
- `usb_bot.c`, `usb_uas.c` — trasporti USB Mass Storage (Bulk-Only e USB Attached SCSI) su usbfs di Linux.
- `blockdev.c`, `partition.c`, `ntfs_bridge.c`, `trace.c` — cache dei blocchi, tabelle delle partizioni, API
  dei file sopra libntfs-3g, traccia di diagnostica.
- `CMakeLists.txt` — lo script di build per Android.
- `test-host/` — ambiente di test per desktop (disco USB emulato, test del protocollo).

## Compilazione

Per Android, come fa l'app, con Android NDK r29 (29.0.14206865):

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

Il risultato, `build/libntfs_engine.so`, è un eseguibile (Android permette alle app di eseguire programmi solo
dalla loro cartella delle librerie native, dove i file devono chiamarsi `lib*.so`).

Su un desktop Linux, `make -C test-host` compila il motore con un disco USB emulato (`test-host/engine_host`)
e i programmi di test; `test-host/run_all.sh` esegue i test.
