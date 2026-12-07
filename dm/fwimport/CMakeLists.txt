# libfwimport: the optional Mii heads import (MiiFirmware.java). The firmware reader of Peanuts Native's importer (dm/peanuts/import, MIT, see README.md),
# kept as it is, with its icon step left out (nx_icon_stub.c). It reads the player's own prod.keys and firmware .zip and writes the MiiModel files; the app
# carries neither keys nor firmware
cmake_minimum_required(VERSION 3.22)
project(fwimport C)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
get_filename_component(FW_ZSTD ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/zstd/zstddeclib.c ABSOLUTE)
set_source_files_properties(${FW_ZSTD} PROPERTIES COMPILE_OPTIONS "-w" COMPILE_DEFINITIONS "ZSTDLIB_VISIBLE=;ZSTDERRORLIB_VISIBLE=")
add_library(fwimport SHARED
    ${CMAKE_CURRENT_SOURCE_DIR}/nx_crypto.c
    ${CMAKE_CURRENT_SOURCE_DIR}/nx_lz4.c
    ${CMAKE_CURRENT_SOURCE_DIR}/nx_nca.c
    ${CMAKE_CURRENT_SOURCE_DIR}/nx_ncz.c
    ${CMAKE_CURRENT_SOURCE_DIR}/nx_verify.c
    ${CMAKE_CURRENT_SOURCE_DIR}/nx_zip.c
    ${CMAKE_CURRENT_SOURCE_DIR}/nx_direct.c
    ${CMAKE_CURRENT_SOURCE_DIR}/nximport.c
    ${CMAKE_CURRENT_SOURCE_DIR}/nx_icon_stub.c
    ${FW_ZSTD})
target_include_directories(fwimport PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(fwimport PRIVATE -O2 -Wall -Wextra -Wno-unused-parameter -Wno-unused-function -Wno-misleading-indentation -fvisibility=hidden)
if(ANDROID)
  target_sources(fwimport PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/fwimport_jni.c)   # the JNI; a PC build (for a check) has no jni.h
  target_link_options(fwimport PRIVATE -Wl,--no-undefined -Wl,-z,max-page-size=16384 -Wl,-z,common-page-size=16384)
  target_link_libraries(fwimport PRIVATE log z)
else()
  find_package(Threads REQUIRED)
  find_package(ZLIB REQUIRED)
  target_link_libraries(fwimport PRIVATE Threads::Threads ZLIB::ZLIB)
endif()
