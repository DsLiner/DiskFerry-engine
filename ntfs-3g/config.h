/* Selects the autoconf-generated configuration for the target.
 * config-android.h: ./configure --host=aarch64-linux-android (NDK r29, API 26)
 * config-host.h:    ./configure on x86_64 Linux (used only by the host test harness)
 * Both with: --disable-ntfs-3g --disable-ntfsprogs --disable-plugins --disable-mtab
 *            --without-uuid --without-hd --disable-device-default-io-ops */
#if defined(__ANDROID__)
#include "config-android.h"
#else
#include "config-host.h"
#endif
