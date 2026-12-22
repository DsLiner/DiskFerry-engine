<!-- languages: keep this line the same in every README -->
[English](README.md) · [한국어](README.ko.md) · [日本語](README.ja.md) · [简体中文](README.zh-CN.md) · [繁體中文](README.zh-TW.md) · **Español** · [Português](README.pt.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [Русский](README.ru.md) · [Türkçe](README.tr.md) · [Bahasa Indonesia](README.id.md) · [Tiếng Việt](README.vi.md) · [ไทย](README.th.md) · [हिन्दी](README.hi.md) · [العربية](README.ar.md)

# Motor NTFS de DiskFerry

> Esta es una traducción. Si difiere del [README en inglés](README.md), prevalece el texto en inglés.

Código fuente del programa motor NTFS que ejecuta la app de Android DiskFerry
(`lib/arm64-v8a/libntfs_engine.so` dentro de la app). Cada versión de la app se etiqueta aquí con el mismo
número (`v1.0.0`, ...), así que la etiqueta es el código fuente exacto del motor de esa versión.

El motor es software libre bajo la GNU General Public License, versión 2 o (a tu elección) cualquier versión
posterior; consulta `COPYING`. Es un programa independiente: la app lo inicia como proceso hijo y se comunica
con él solo mediante un protocolo de petición/respuesta sobre un socket local (descrito al principio de
`engine.c`). La interfaz de usuario de la app no forma parte de este programa.

## Contenido

- `ntfs-3g/` — libntfs-3g 2026.11.30 (Tuxera Inc. y colaboradores), fuentes de la biblioteca sin modificar
  más los archivos `config-*.h` usados para Android y para las pruebas de escritorio.
- `engine.c` — el servidor de socket (protocolo, registro de identificadores, ciclo de vida del proceso).
- `usb_bot.c`, `usb_uas.c` — transportes USB Mass Storage (Bulk-Only y USB Attached SCSI) sobre usbfs de Linux.
- `blockdev.c`, `partition.c`, `ntfs_bridge.c`, `trace.c` — caché de bloques, tablas de particiones, la API
  de archivos sobre libntfs-3g y la traza de diagnóstico.
- `CMakeLists.txt` — el script de compilación para Android.
- `test-host/` — entorno de pruebas de escritorio (disco USB emulado, pruebas del protocolo).

## Compilación

Para Android, como hace la app, con Android NDK r29 (29.0.14206865):

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

El resultado, `build/libntfs_engine.so`, es un ejecutable (Android solo deja que las apps ejecuten programas
desde su carpeta de bibliotecas nativas, donde los archivos deben llamarse `lib*.so`).

En un escritorio Linux, `make -C test-host` compila el motor con un disco USB emulado (`test-host/engine_host`)
y los programas de prueba; `test-host/run_all.sh` ejecuta las pruebas.
