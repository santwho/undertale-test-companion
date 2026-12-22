# Standalone build of the Undertale companion module (title 010080B00AD66000).
# It needs nothing but this repository: the three Eden Duo SDK headers it compiles against are
# vendored in sdk/ (same ABI as the Eden Duo checkout the package targets) and stb_image.h in
# third_party/.
#
#   Android: cmake -S native/undertale -B build-android -G Ninja \
#              -DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake \
#              -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-24 -DANDROID_STL=c++_static \
#              -DCMAKE_BUILD_TYPE=Release
#   Linux:   cmake -S native/undertale -B build-linux -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake_minimum_required(VERSION 3.22)
project(undertale-companion-module LANGUAGES CXX)

if(ANDROID AND NOT ANDROID_STL STREQUAL "c++_static")
    message(FATAL_ERROR "Native DSMod modules must use -DANDROID_STL=c++_static")
endif()

set(MODULES_DIR "${CMAKE_CURRENT_LIST_DIR}/../modules")
add_library(undertale_module SHARED
    "${MODULES_DIR}/010080B00AD66000.cpp"
    "${MODULES_DIR}/undertale_gm_reader.h")
target_compile_features(undertale_module PRIVATE cxx_std_20)
target_include_directories(undertale_module PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/sdk"
    "${CMAKE_CURRENT_LIST_DIR}/third_party"
    "${MODULES_DIR}")
set_target_properties(undertale_module PROPERTIES
    PREFIX ""
    OUTPUT_NAME "010080B00AD66000"
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
target_link_options(undertale_module PRIVATE
    "-Wl,--no-undefined"
    "-Wl,--version-script=${CMAKE_CURRENT_LIST_DIR}/exports.map")
if(ANDROID)
    target_link_options(undertale_module PRIVATE "-Wl,--exclude-libs,ALL")
endif()
