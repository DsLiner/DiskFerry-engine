<!-- languages: keep this line the same in every README -->
[English](README.md) · [한국어](README.ko.md) · [日本語](README.ja.md) · [简体中文](README.zh-CN.md) · [繁體中文](README.zh-TW.md) · [Español](README.es.md) · [Português](README.pt.md) · **Français** · [Deutsch](README.de.md) · [Italiano](README.it.md) · [Русский](README.ru.md) · [Türkçe](README.tr.md) · [Bahasa Indonesia](README.id.md) · [Tiếng Việt](README.vi.md) · [ไทย](README.th.md) · [हिन्दी](README.hi.md) · [العربية](README.ar.md)

# Moteur NTFS de DiskFerry

> Ceci est une traduction. En cas de différence, l'[original en anglais](README.md) fait foi.

Voici le code source du moteur NTFS qui tourne dans l'application Android DiskFerry
(`lib/arm64-v8a/libntfs_engine.so`). À chaque version de l'application, une étiquette (tag) du même numéro
est créée ici (par exemple `v1.0.0`) : elle renvoie exactement au code du moteur livré avec cette version.

Le moteur est un logiciel libre : vous pouvez l'utiliser selon les termes de la GNU General Public License,
version 2 ou, si vous préférez, toute version ultérieure (voir `COPYING`). C'est un programme distinct de
l'application : celle-ci le lance comme processus enfant et se contente d'échanger avec lui des requêtes et
des réponses sur un socket local (le protocole est expliqué au début de `engine.c`). L'interface de
l'application ne fait pas partie de ce programme.

## Contenu

- `ntfs-3g/` — libntfs-3g 2026.11.30 (Tuxera Inc. et contributeurs). Le code de la bibliothèque n'a pas été
  modifié ; seuls les fichiers `config-*.h` pour Android et pour les tests sur ordinateur ont été ajoutés.
- `engine.c` — le serveur de sockets : il gère le protocole, les descripteurs (handles) ainsi que le
  démarrage et l'arrêt du processus.
- `usb_bot.c`, `usb_uas.c` — la couche de transport qui communique avec le stockage USB par usbfs, sous
  Linux (Bulk-Only et USB Attached SCSI).
- `blockdev.c`, `partition.c`, `ntfs_bridge.c`, `trace.c` — cache de blocs, tables de partitions, API de
  fichiers fondée sur libntfs-3g et trace de diagnostic.
- `CMakeLists.txt` — le script de compilation pour Android.
- `test-host/` — les tests à lancer sur un ordinateur (disque USB simulé et tests du protocole).

## Compilation

Pour compiler le moteur pour Android comme dans l'application, utilisez Android NDK r29 (29.0.14206865) :

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

Le résultat, `build/libntfs_engine.so`, est un exécutable, même si son nom fait penser à une bibliothèque.
Sous Android, une application ne peut en effet lancer que les programmes de son dossier de bibliothèques
natives, et les fichiers de ce dossier doivent s'appeler `lib*.so`.

Sur un ordinateur sous Linux, `make -C test-host` compile le moteur avec un disque USB simulé
(`test-host/engine_host`) ainsi que les programmes de test ; `test-host/run_all.sh` lance les tests.
