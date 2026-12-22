<!-- languages: keep this line the same in every README -->
[English](README.md) · [한국어](README.ko.md) · [日本語](README.ja.md) · [简体中文](README.zh-CN.md) · [繁體中文](README.zh-TW.md) · [Español](README.es.md) · **Português** · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [Русский](README.ru.md) · [Türkçe](README.tr.md) · [Bahasa Indonesia](README.id.md) · [Tiếng Việt](README.vi.md) · [ไทย](README.th.md) · [हिन्दी](README.hi.md) · [العربية](README.ar.md)

# Mecanismo NTFS do DiskFerry

> Esta é uma tradução. Se divergir do [README em inglês](README.md), vale o texto em inglês.

Código-fonte do programa do mecanismo NTFS que o app Android DiskFerry executa
(`lib/arm64-v8a/libntfs_engine.so` dentro do app). Cada versão do app recebe aqui uma tag com o mesmo número
(`v1.0.0`, ...), então a tag é exatamente o código-fonte do mecanismo daquela versão.

O mecanismo é software livre sob a GNU General Public License, versão 2 ou (a seu critério) qualquer versão
posterior — veja `COPYING`. Ele é um programa separado: o app o inicia como processo filho e se comunica com
ele apenas por um protocolo de requisição/resposta sobre um socket local (descrito no início de `engine.c`).
A interface do app não faz parte deste programa.

## Conteúdo

- `ntfs-3g/` — libntfs-3g 2026.11.30 (Tuxera Inc. e colaboradores), fontes da biblioteca sem modificações,
  mais os arquivos `config-*.h` usados no Android e nos testes de desktop.
- `engine.c` — o servidor de socket (protocolo, registro de identificadores, ciclo de vida do processo).
- `usb_bot.c`, `usb_uas.c` — transportes USB Mass Storage (Bulk-Only e USB Attached SCSI) sobre o usbfs do Linux.
- `blockdev.c`, `partition.c`, `ntfs_bridge.c`, `trace.c` — cache de blocos, tabelas de partição, a API de
  arquivos sobre a libntfs-3g e o rastreamento de diagnóstico.
- `CMakeLists.txt` — o script de build para Android.
- `test-host/` — ambiente de testes de desktop (disco USB emulado, testes do protocolo).

## Build

Para Android, como o app faz, com o Android NDK r29 (29.0.14206865):

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

O resultado, `build/libntfs_engine.so`, é um executável (o Android só deixa os apps executarem programas da
pasta de bibliotecas nativas, onde os arquivos precisam se chamar `lib*.so`).

Em um desktop Linux, `make -C test-host` compila o mecanismo com um disco USB emulado
(`test-host/engine_host`) e os programas de teste; `test-host/run_all.sh` executa os testes.
