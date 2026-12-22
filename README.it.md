<!-- languages: keep this line the same in every README -->
[English](README.md) · [한국어](README.ko.md) · [日本語](README.ja.md) · [简体中文](README.zh-CN.md) · [繁體中文](README.zh-TW.md) · [Español](README.es.md) · [Português](README.pt.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · **Italiano** · [Русский](README.ru.md) · [Türkçe](README.tr.md) · [Bahasa Indonesia](README.id.md) · [Tiếng Việt](README.vi.md) · [ไทย](README.th.md) · [हिन्दी](README.hi.md) · [العربية](README.ar.md)

# Motore NTFS di DiskFerry

> Questa è una traduzione. In caso di differenze vale l'[originale in inglese](README.md).

Questo è il codice sorgente del motore NTFS che gira all'interno dell'app Android DiskFerry
(`lib/arm64-v8a/libntfs_engine.so`). Per ogni versione dell'app viene creato qui un tag con lo stesso numero
(per esempio `v1.0.0`), che rimanda esattamente al codice del motore incluso in quella versione.

Il motore è software libero: puoi usarlo secondo i termini della GNU General Public License, versione 2 o,
se preferisci, qualsiasi versione successiva (vedi `COPYING`). È un programma distinto dall'app: l'app lo
avvia come processo figlio e si limita a scambiare con lui richieste e risposte su un socket locale (il
protocollo è spiegato all'inizio di `engine.c`). L'interfaccia dell'app non fa parte di questo programma.

## Contenuto

- `ntfs-3g/` — libntfs-3g 2026.11.30 (Tuxera Inc. e collaboratori). Il codice della libreria non è stato
  modificato; sono stati aggiunti solo i file `config-*.h` per Android e per i test al computer.
- `engine.c` — il server socket: si occupa del protocollo, degli handle e dell'avvio e della chiusura del
  processo.
- `usb_bot.c`, `usb_uas.c` — il livello di trasporto che comunica con la memoria USB tramite usbfs di Linux
  (Bulk-Only e USB Attached SCSI).
- `blockdev.c`, `partition.c`, `ntfs_bridge.c`, `trace.c` — cache dei blocchi, tabelle delle partizioni, API
  per i file basata su libntfs-3g e registro di diagnostica.
- `CMakeLists.txt` — lo script di compilazione per Android.
- `test-host/` — i test da eseguire al computer (disco USB simulato e test del protocollo).

## Compilazione

Per compilarlo per Android come nell'app, usa Android NDK r29 (29.0.14206865):

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

Il risultato, `build/libntfs_engine.so`, è un eseguibile, anche se dal nome sembra una libreria. Su Android,
infatti, le app possono avviare solo i programmi che si trovano nella loro cartella delle librerie native, e
i file di quella cartella devono chiamarsi `lib*.so`.

Su un computer con Linux, `make -C test-host` compila il motore con un disco USB simulato
(`test-host/engine_host`) e i programmi di test; `test-host/run_all.sh` esegue i test.
