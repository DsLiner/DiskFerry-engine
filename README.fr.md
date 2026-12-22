<!-- languages: keep this line the same in every README -->
[English](README.md) · [한국어](README.ko.md) · [日本語](README.ja.md) · [简体中文](README.zh-CN.md) · [繁體中文](README.zh-TW.md) · [Español](README.es.md) · [Português](README.pt.md) · **Français** · [Deutsch](README.de.md) · [Italiano](README.it.md) · [Русский](README.ru.md) · [Türkçe](README.tr.md) · [Bahasa Indonesia](README.id.md) · [Tiếng Việt](README.vi.md) · [ไทย](README.th.md) · [हिन्दी](README.hi.md) · [العربية](README.ar.md)

# Moteur NTFS de DiskFerry

> Ceci est une traduction. En cas de différence avec le [README en anglais](README.md), le texte anglais fait foi.

Code source du programme moteur NTFS qu'exécute l'appli Android DiskFerry
(`lib/arm64-v8a/libntfs_engine.so` dans l'appli). Chaque version de l'appli est étiquetée ici avec le même
numéro (`v1.0.0`, ...) : l'étiquette est donc exactement la source du moteur de cette version.

Le moteur est un logiciel libre sous GNU General Public License, version 2 ou (à votre choix) toute version
ultérieure — voir `COPYING`. C'est un programme distinct : l'appli le lance comme processus enfant et ne
communique avec lui que par un protocole requête/réponse sur un socket local (décrit au début de `engine.c`).
L'interface utilisateur de l'appli ne fait pas partie de ce programme.

## Contenu

- `ntfs-3g/` — libntfs-3g 2026.11.30 (Tuxera Inc. et contributeurs), sources de la bibliothèque non modifiées,
  plus les fichiers `config-*.h` utilisés pour Android et pour les tests sur ordinateur.
- `engine.c` — le serveur de socket (protocole, registre des descripteurs, cycle de vie du processus).
- `usb_bot.c`, `usb_uas.c` — transports USB Mass Storage (Bulk-Only et USB Attached SCSI) via usbfs de Linux.
- `blockdev.c`, `partition.c`, `ntfs_bridge.c`, `trace.c` — cache de blocs, tables de partitions, API de
  fichiers au-dessus de libntfs-3g, trace de diagnostic.
- `CMakeLists.txt` — le script de compilation pour Android.
- `test-host/` — banc de test sur ordinateur (disque USB émulé, tests du protocole).

## Compilation

Pour Android, comme le fait l'appli, avec Android NDK r29 (29.0.14206865) :

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

Le résultat, `build/libntfs_engine.so`, est un exécutable (Android ne laisse les applis lancer des programmes
que depuis leur dossier de bibliothèques natives, où les fichiers doivent s'appeler `lib*.so`).

Sur un ordinateur Linux, `make -C test-host` compile le moteur avec un disque USB émulé
(`test-host/engine_host`) et les programmes de test ; `test-host/run_all.sh` lance les tests.
