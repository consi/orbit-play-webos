# libchiaki (chiaki-ng's Remote Play protocol library) built for the TV: only
# what a LAN session needs. PSN holepunching and certificate AIA recovery pull in
# curl, json-c, miniupnpc and libevent; they are replaced by src/chiaki_stubs.c,
# which a LAN-only connection never calls.
set(CHIAKI_DIR "${CMAKE_SOURCE_DIR}/.deps/chiaki-ng" CACHE PATH "chiaki-ng checkout")
set(CHIAKI_LIB "${CHIAKI_DIR}/lib")
set(CHIAKI_TP "${CHIAKI_DIR}/third-party")

# nanopb: generated takion protocol + runtime
find_program(PROTOC protoc REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(PB_OUT "${CMAKE_BINARY_DIR}/chiaki-pb")
file(MAKE_DIRECTORY "${PB_OUT}")
add_custom_command(
  OUTPUT "${PB_OUT}/takion.pb.c" "${PB_OUT}/takion.pb.h"
  COMMAND "${PROTOC}" "-o${PB_OUT}/takion.pb" "-I${CHIAKI_LIB}/protobuf" "${CHIAKI_LIB}/protobuf/takion.proto"
  COMMAND "${Python3_EXECUTABLE}" "${CHIAKI_TP}/nanopb/generator/nanopb_generator.py" -D "${PB_OUT}" "${PB_OUT}/takion.pb"
  DEPENDS "${CHIAKI_LIB}/protobuf/takion.proto"
  WORKING_DIRECTORY "${PB_OUT}")

set(CHIAKI_SOURCES
  common sock session thread base64 http log ctrl rpcrypt takion senkusha
  streamconnection ecdh launchspec random gkcrypt audio audioreceiver audiosender
  videoreceiver frameprocessor packetstats discovery congestioncontrol stoppipe
  reorderqueue discoveryservice feedback feedbacksender controller takionsendbuffer
  time fec regist opusdecoder opusencoder orientation bitstream
  remote/rudp remote/rudpsendbuffer)
list(TRANSFORM CHIAKI_SOURCES PREPEND "${CHIAKI_LIB}/src/")
list(TRANSFORM CHIAKI_SOURCES APPEND ".c")

add_library(chiaki STATIC
  ${CHIAKI_SOURCES}
  "${PB_OUT}/takion.pb.c"
  "${CHIAKI_TP}/nanopb/pb_common.c"
  "${CHIAKI_TP}/nanopb/pb_encode.c"
  "${CHIAKI_TP}/nanopb/pb_decode.c"
  # Reed-Solomon FEC
  "${CHIAKI_TP}/gf-complete/src/gf.c"
  "${CHIAKI_TP}/gf-complete/src/gf_wgen.c"
  "${CHIAKI_TP}/gf-complete/src/gf_w4.c"
  "${CHIAKI_TP}/gf-complete/src/gf_w8.c"
  "${CHIAKI_TP}/gf-complete/src/gf_w16.c"
  "${CHIAKI_TP}/gf-complete/src/gf_w32.c"
  "${CHIAKI_TP}/gf-complete/src/gf_w64.c"
  "${CHIAKI_TP}/gf-complete/src/gf_w128.c"
  "${CHIAKI_TP}/gf-complete/src/gf_rand.c"
  "${CHIAKI_TP}/gf-complete/src/gf_general.c"
  "${CHIAKI_TP}/gf-complete/src/gf_cpu.c"
  "${CHIAKI_TP}/jerasure/src/galois.c"
  "${CHIAKI_TP}/jerasure/src/jerasure.c"
  "${CHIAKI_TP}/jerasure/src/reed_sol.c"
  "${CHIAKI_TP}/jerasure/src/cauchy.c"
  "${CHIAKI_TP}/jerasure/src/liberation.c"
  "${CMAKE_SOURCE_DIR}/src/platform/chiaki_stubs.c")

target_include_directories(chiaki PUBLIC
  "${CHIAKI_LIB}/include"
  "${PB_OUT}"
  "${CHIAKI_TP}/nanopb"
  "${CHIAKI_TP}/jerasure/include"
  "${CHIAKI_TP}/gf-complete/include")
target_include_directories(chiaki PRIVATE "${CHIAKI_LIB}/src")
# chiaki includes <opus/opus.h>; Opus' own tree has the headers at include/.
file(COPY "${CMAKE_SOURCE_DIR}/.deps/opus-1.5.2/include/" DESTINATION "${CMAKE_BINARY_DIR}/opus-inc/opus")
target_include_directories(chiaki PRIVATE "${CMAKE_BINARY_DIR}/opus-inc")
target_compile_definitions(chiaki PUBLIC PB_C99_STATIC_ASSERT _GNU_SOURCE)
target_compile_options(chiaki PRIVATE -O2 -w -include "${CMAKE_SOURCE_DIR}/src/platform/compat_glibc.h")
target_link_libraries(chiaki PUBLIC opus "${CMAKE_SYSROOT}/usr/lib/libcrypto.a" pthread dl m)
