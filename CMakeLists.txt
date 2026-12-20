cmake_minimum_required(VERSION 3.22.1)
project(ntfs_engine C)

# The NTFS engine is a separate executable (GPL-2.0-or-later): libntfs-3g
# 2026.11.30 (unmodified sources) + our USB/SCSI transport + a socket server.
# The app starts it as a child process; nothing of it is loaded into the app.
# Android only installs files named lib*.so from the APK into the native
# library directory (the one place an app may execute files from), hence the
# file name.
file(GLOB NTFS3G_SRC ${CMAKE_CURRENT_SOURCE_DIR}/ntfs-3g/libntfs-3g/*.c)

add_executable(ntfs_engine
        engine.c
        ntfs_bridge.c
        usb_bot.c
        usb_uas.c
        trace.c
        blockdev.c
        partition.c
        ${NTFS3G_SRC})

set_target_properties(ntfs_engine PROPERTIES OUTPUT_NAME "libntfs_engine.so" SUFFIX "")
target_include_directories(ntfs_engine PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/ntfs-3g
        ${CMAKE_CURRENT_SOURCE_DIR}/ntfs-3g/include/ntfs-3g)
target_compile_definitions(ntfs_engine PRIVATE HAVE_CONFIG_H)
target_compile_options(ntfs_engine PRIVATE
        -std=gnu11 -O2 -Wall
        -Wno-address-of-packed-member -Wno-gnu-variable-sized-type-not-at-end
        -ffunction-sections -fdata-sections)
target_link_libraries(ntfs_engine PRIVATE log)
# position independent executable, 16 KB page size devices, dead code removal
target_link_options(ntfs_engine PRIVATE -pie -Wl,-z,max-page-size=16384 -Wl,--gc-sections)
