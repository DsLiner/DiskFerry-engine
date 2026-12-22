<!-- languages: keep this line the same in every README -->
[English](README.md) · [한국어](README.ko.md) · [日本語](README.ja.md) · [简体中文](README.zh-CN.md) · [繁體中文](README.zh-TW.md) · [Español](README.es.md) · **Português** · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [Русский](README.ru.md) · [Türkçe](README.tr.md) · [Bahasa Indonesia](README.id.md) · [Tiếng Việt](README.vi.md) · [ไทย](README.th.md) · [हिन्दी](README.hi.md) · [العربية](README.ar.md)

# Mecanismo NTFS do DiskFerry

> Esta é uma tradução. Se houver diferenças, vale o [original em inglês](README.md).

Este é o código-fonte do mecanismo NTFS que roda dentro do app DiskFerry para Android
(`lib/arm64-v8a/libntfs_engine.so`). A cada versão do app, criamos aqui uma tag com o mesmo número (por
exemplo, `v1.0.0`), que aponta exatamente para o código do mecanismo incluído naquela versão.

O mecanismo é software livre: você pode usá-lo nos termos da GNU General Public License, versão 2 ou, se
preferir, qualquer versão posterior (veja `COPYING`). Ele é um programa separado do app: o app o inicia como
processo filho e apenas troca requisições e respostas com ele por um socket local (o protocolo é explicado
no início de `engine.c`). A interface do app não faz parte deste programa.

## Conteúdo

- `ntfs-3g/` — libntfs-3g 2026.11.30 (Tuxera Inc. e colaboradores). O código da biblioteca não foi
  modificado; só acrescentamos os arquivos `config-*.h` para o Android e para os testes no computador.
- `engine.c` — o servidor de socket: cuida do protocolo, dos handles e do início e do fim do processo.
- `usb_bot.c`, `usb_uas.c` — a camada de transporte que conversa com o armazenamento USB pelo usbfs do Linux
  (Bulk-Only e USB Attached SCSI).
- `blockdev.c`, `partition.c`, `ntfs_bridge.c`, `trace.c` — cache de blocos, tabelas de partição, API de
  arquivos baseada na libntfs-3g e registro de diagnóstico.
- `CMakeLists.txt` — o script de build para Android.
- `test-host/` — os testes que rodam no computador (disco USB simulado e testes do protocolo).

## Como compilar

Para compilar para Android do mesmo jeito que no app, use o Android NDK r29 (29.0.14206865):

    cmake -S . -B build \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build --target ntfs_engine

O resultado, `build/libntfs_engine.so`, é um executável, embora pelo nome pareça uma biblioteca. É que, no
Android, os apps só podem executar programas da pasta de bibliotecas nativas, e os arquivos dessa pasta
precisam se chamar `lib*.so`.

Em um computador com Linux, `make -C test-host` compila o mecanismo com um disco USB simulado
(`test-host/engine_host`) e os programas de teste; `test-host/run_all.sh` executa os testes.
