# Cross-compiling for LG webOS TVs with webosbrew's buildroot SDK
# (openlgtv/buildroot-nc4). One 32-bit ARM binary runs on every webOS TV,
# including 64-bit SoCs, whose userland is 32-bit (lib32-starfish).
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR arm)

if(NOT WEBOS_SDK)
  set(WEBOS_SDK "$ENV{WEBOS_SDK}")
endif()
if(NOT WEBOS_SDK)
  set(WEBOS_SDK /sdk/arm-webos-linux-gnueabi_sdk-buildroot)
endif()

set(WEBOS_TRIPLE arm-webos-linux-gnueabi)
set(CMAKE_SYSROOT "${WEBOS_SDK}/${WEBOS_TRIPLE}/sysroot")
set(CMAKE_C_COMPILER "${WEBOS_SDK}/bin/${WEBOS_TRIPLE}-gcc")
set(CMAKE_CXX_COMPILER "${WEBOS_SDK}/bin/${WEBOS_TRIPLE}-g++")
set(CMAKE_AR "${WEBOS_SDK}/bin/${WEBOS_TRIPLE}-gcc-ar" CACHE FILEPATH "")
set(CMAKE_RANLIB "${WEBOS_SDK}/bin/${WEBOS_TRIPLE}-gcc-ranlib" CACHE FILEPATH "")
set(CMAKE_STRIP "${WEBOS_SDK}/bin/${WEBOS_TRIPLE}-strip" CACHE FILEPATH "")

# ARMv7 + NEON with the soft-float calling convention the TV's libraries use.
set(WEBOS_ARCH_FLAGS "-march=armv7-a -mfpu=neon -mfloat-abi=softfp -mthumb")
set(CMAKE_C_FLAGS_INIT "${WEBOS_ARCH_FLAGS} -ffunction-sections -fdata-sections")
set(CMAKE_CXX_FLAGS_INIT "${WEBOS_ARCH_FLAGS} -ffunction-sections -fdata-sections")
set(CMAKE_EXE_LINKER_FLAGS_INIT "-Wl,--gc-sections -Wl,--as-needed")

set(CMAKE_FIND_ROOT_PATH "${CMAKE_SYSROOT}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

set(ENV{PKG_CONFIG_SYSROOT_DIR} "${CMAKE_SYSROOT}")
set(ENV{PKG_CONFIG_LIBDIR} "${CMAKE_SYSROOT}/usr/lib/pkgconfig:${CMAKE_SYSROOT}/usr/share/pkgconfig")
