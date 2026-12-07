# SPDX-License-Identifier: GPL-3.0-or-later
# Undertale (Switch) dual-screen companion module: builds 010080B00AD66000.so.
# Standalone on purpose: needs only the SDK headers of an Eden Duo checkout and stb_image.h
# (no fmt / nlohmann / Eden CPM cache). Same settings as dsmod_add_module in native/modules.
cmake_minimum_required(VERSION 3.22)
project(dsmod-undertale LANGUAGES CXX)

if(ANDROID AND NOT ANDROID_STL STREQUAL "c++_static")
    message(FATAL_ERROR "Native DSMod modules must use -DANDROID_STL=c++_static")
endif()
set(EDEN_SOURCE_ROOT "" CACHE PATH "Eden Duo checkout (provides src/core/mods SDK headers)")
set(STB_INCLUDE_DIR "" CACHE PATH "Directory that contains stb_image.h")
if(NOT IS_ABSOLUTE "${EDEN_SOURCE_ROOT}")
    message(FATAL_ERROR "Set -DEDEN_SOURCE_ROOT=/absolute/path/to/eden-duo")
endif()
foreach(header IN ITEMS dsmod_module_abi.h dsmod_module_extensions.h modules/dsmod_module_sdk.h)
    if(NOT EXISTS "${EDEN_SOURCE_ROOT}/src/core/mods/${header}")
        message(FATAL_ERROR "Eden Duo SDK header missing: ${header}")
    endif()
endforeach()
if(NOT EXISTS "${STB_INCLUDE_DIR}/stb_image.h")
    message(FATAL_ERROR "Set -DSTB_INCLUDE_DIR=<dir with stb_image.h>")
endif()

add_library(dsmod-undertale SHARED 010080B00AD66000.cpp ut_gm.h ut_scan.h ut_rooms.h ut_soul.h)
target_compile_features(dsmod-undertale PRIVATE cxx_std_20)
target_include_directories(dsmod-undertale PRIVATE "${CMAKE_CURRENT_LIST_DIR}" "${EDEN_SOURCE_ROOT}/src" "${STB_INCLUDE_DIR}")
target_compile_options(dsmod-undertale PRIVATE "-ffile-prefix-map=${CMAKE_SOURCE_DIR}=." "-fdebug-prefix-map=${CMAKE_SOURCE_DIR}=." -g0)
target_compile_definitions(dsmod-undertale PRIVATE NDEBUG)
set_target_properties(dsmod-undertale PROPERTIES
    PREFIX ""
    OUTPUT_NAME "010080B00AD66000"
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
if(UNIX AND NOT APPLE)
    set(script "{\n    global:\n        eden_dsmod_get_module;\n        eden_dsmod_get_extensions;\n        eden_dsmod_get_font_extensions;\n    local:\n        *;\n};\n")
    set(script_file "${CMAKE_CURRENT_BINARY_DIR}/dsmod-undertale.exports")
    file(GENERATE OUTPUT "${script_file}" CONTENT "${script}")
    target_link_options(dsmod-undertale PRIVATE "-Wl,--no-undefined" "-Wl,--version-script=${script_file}")
    set_property(TARGET dsmod-undertale APPEND PROPERTY LINK_DEPENDS "${script_file}")
endif()
if(ANDROID)
    # 16 KiB ELF alignment, like the Deltarune companion: Android 15+ devices with 16 KiB pages refuse 4 KiB-aligned libraries
    target_link_options(dsmod-undertale PRIVATE "-Wl,--exclude-libs,ALL" "-Wl,-z,max-page-size=16384" "-Wl,-z,common-page-size=16384")
endif()
