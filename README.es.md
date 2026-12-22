<!-- languages: keep this line the same in every README -->
[English](README.md) · [한국어](README.ko.md) · [日本語](README.ja.md) · [简体中文](README.zh-CN.md) · [繁體中文](README.zh-TW.md) · **Español** · [Português](README.pt.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [Русский](README.ru.md) · [Türkçe](README.tr.md) · [Bahasa Indonesia](README.id.md) · [Tiếng Việt](README.vi.md) · [ไทย](README.th.md) · [हिन्दी](README.hi.md) · [العربية](README.ar.md)

# Motor NTFS de DiskFerry

> Esta es una traducción. Si difiere del [original en inglés](README.md), prevalece el original.

Este es el código fuente del motor NTFS que funciona dentro de la app DiskFerry para Android
(`lib/arm64-v8a/libntfs_engine.so`). Con cada versión de la app se crea aquí una etiqueta con el mismo
número (por ejemplo, `v1.0.0`), que apunta exactamente al código del motor incluido en esa versión.

El motor es software libre: puedes usarlo según los términos de la GNU General Public License, versión 2 o,
si lo prefieres, cualquier versión posterior (consulta `COPYING`). Es un programa independiente de la app:
esta lo inicia como proceso hijo y solo intercambia con él peticiones y respuestas a través de un socket
local (el protocolo se explica al principio de `engine.c`). La interfaz de la app no forma parte de este
programa.

## Contenido

- `ntfs-3g/` — libntfs-3g 2026.11.30 (Tuxera Inc. y colaboradores). El código de la biblioteca está sin
  modificar; solo se han añadido los archivos `config-*.h` para Android y para las pruebas en el PC.
- `engine.c` — el servidor de sockets: se ocupa del protocolo, de los identificadores (handles) y del inicio
  y el cierre del proceso.
- `usb_bot.c`, `usb_uas.c` — la capa de transporte que se comunica con el almacenamiento USB mediante usbfs
  de Linux (Bulk-Only y USB Attached SCSI).
- `blockdev.c`, `partition.c`, `ntfs_bridge.c`, `trace.c` — caché de bloques, tablas de particiones, API de
  archivos basada en libntfs-3g y registro de diagnóstico.
- `CMakeLists.txt` — el script de compilación para Android.
- `test-host/` — las pruebas que se ejecutan en un PC (disco USB simulado y pruebas del protocolo).

## Compilación

Para compilarlo para Android igual que en la app, usa Android NDK r29 (29.0.14206865):

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

El resultado, `build/libntfs_engine.so`, es un ejecutable, aunque por el nombre parezca una biblioteca. El
motivo es que, en Android, las apps solo pueden ejecutar programas de su carpeta de bibliotecas nativas, y
los archivos de esa carpeta tienen que llamarse `lib*.so`.

En un PC con Linux, `make -C test-host` compila el motor con un disco USB simulado (`test-host/engine_host`)
y los programas de prueba; `test-host/run_all.sh` ejecuta las pruebas.
