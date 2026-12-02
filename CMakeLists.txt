cmake_minimum_required(VERSION 3.20)
project(orbit-play-lg C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

set(ORBIT_APP_ID "io.github.consi.orbitplay" CACHE STRING "webOS application id")
set(ORBIT_VERSION "0.8.1" CACHE STRING "Orbit Play product version this port speaks to")
set(ORBIT_WARNINGS -Wall -Wextra -Wshadow -Wno-unused-parameter -Wno-missing-field-initializers -Wno-format-truncation)
set(ORBIT_DEFINES ORBIT_APP_ID="${ORBIT_APP_ID}" ORBIT_VERSION="${ORBIT_VERSION}" _GNU_SOURCE)

# Modules with no platform dependency: also built for the build machine by the tests.
set(CORE_SOURCES
  src/core/util.c
  src/core/log.c
  src/core/json.c
  src/media/hevc.c
  src/app/store.c)

# -DORBIT_HOST_TESTS=ON: build and run the unit tests natively, nothing else.
option(ORBIT_HOST_TESTS "Build the host unit tests only" OFF)
if(ORBIT_HOST_TESTS)
  enable_testing()
  add_executable(test_core tests/test_core.c ${CORE_SOURCES})
  target_include_directories(test_core PRIVATE src)
  target_compile_definitions(test_core PRIVATE ${ORBIT_DEFINES})
  target_compile_options(test_core PRIVATE -g ${ORBIT_WARNINGS})
  target_link_libraries(test_core PRIVATE pthread)
  add_test(NAME core COMMAND test_core)
  return()
endif()

# Opus, static (a pinned copy keeps one .ipk for all TVs)
set(OPUS_BUILD_SHARED_LIBRARY OFF CACHE BOOL "" FORCE)
set(OPUS_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(OPUS_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
set(OPUS_INSTALL_PKG_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
set(OPUS_INSTALL_CMAKE_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
add_subdirectory("${CMAKE_SOURCE_DIR}/.deps/opus-1.5.2" opus EXCLUDE_FROM_ALL)

include(cmake/chiaki.cmake)

add_executable(orbitplay
  src/main.c
  ${CORE_SOURCES}
  src/core/http.c
  # platform: the TV's media pipeline and input devices
  src/platform/chiaki_log.c
  src/platform/ndl.c
  src/platform/luna.c
  src/platform/pad.c
  src/platform/picture.c
  src/platform/screensaver.c
  # net: the PS5 helper, its loader, discovery
  src/net/helper.c
  src/net/loader.c
  src/net/discover.c
  # media: one Remote Play session
  src/media/stream.c
  # app: event loop and the connection flow
  src/app/app.c
  src/app/flow.c
  src/app/flow_setup.c
  src/app/flow_pair.c
  src/app/flow_play.c
  # ui: drawing, toolkit, screens
  src/ui/gfx.c
  src/ui/ui.c
  src/ui/screens.c
  src/ui/screen_home.c
  src/ui/screen_consoles.c
  src/ui/screen_entry.c
  src/ui/screen_review.c
  src/ui/screen_confirm.c
  src/ui/screen_playback.c
  src/ui/screen_controller.c
  src/ui/screen_games.c
  src/ui/screen_stream.c)
target_compile_definitions(orbitplay PRIVATE ${ORBIT_DEFINES})
target_compile_options(orbitplay PRIVATE -O2 ${ORBIT_WARNINGS})
target_include_directories(orbitplay PRIVATE
  src
  "${CMAKE_SYSROOT}/usr/include/SDL2"
  "${CMAKE_SYSROOT}/usr/include/libndl-media")
# The TV's own SDL2, SDL2_ttf and SDL2_image (LG builds them for its Wayland
# compositor). Only calls present in the TV's older copies are used:
# `mise run check` proves it. NDL is opened at runtime (src/platform/ndl.c).
target_link_libraries(orbitplay PRIVATE chiaki
  "${CMAKE_SYSROOT}/usr/lib/libSDL2-2.0.so.0"
  "${CMAKE_SYSROOT}/usr/lib/libSDL2_ttf-2.0.so.0"
  "${CMAKE_SYSROOT}/usr/lib/libSDL2_image-2.0.so.0"
  -static-libgcc)
