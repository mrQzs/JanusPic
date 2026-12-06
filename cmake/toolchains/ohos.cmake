# HarmonyOS (OpenHarmony) cross-compilation toolchain for JanusPic headless core,
# imgkernel, AI runtime, pure-algorithm plugins, and libjanus_napi.so.
#
# When OHOS_NDK_HOME is defined and provides native/build/cmake/ohos.toolchain.cmake,
# this file configures JanusPic headless defaults and delegates compiler/sysroot
# setup to the official OHOS NDK toolchain. Otherwise it sets standalone OHOS
# target triples and flags so CMakePresets / static checks remain self-contained.

if(NOT DEFINED OHOS_ARCH OR OHOS_ARCH STREQUAL "")
    set(OHOS_ARCH "arm64-v8a" CACHE STRING "Target HarmonyOS ABI (arm64-v8a or x86_64)")
endif()

if(OHOS_ARCH STREQUAL "arm64-v8a")
    set(_janus_ohos_triple "aarch64-linux-ohos")
    set(_janus_ohos_proc "aarch64")
elseif(OHOS_ARCH STREQUAL "x86_64")
    set(_janus_ohos_triple "x86_64-linux-ohos")
    set(_janus_ohos_proc "x86_64")
else()
    message(FATAL_ERROR "Unsupported OHOS_ARCH='${OHOS_ARCH}' (expected arm64-v8a or x86_64)")
endif()

set(OHOS TRUE)
set(CMAKE_SYSTEM_NAME OHOS)
set(CMAKE_SYSTEM_VERSION 1)
set(CMAKE_SYSTEM_PROCESSOR "${_janus_ohos_proc}")
set(CMAKE_C_COMPILER_TARGET "${_janus_ohos_triple}")
set(CMAKE_CXX_COMPILER_TARGET "${_janus_ohos_triple}")
set(CMAKE_POSITION_INDEPENDENT_CODE ON CACHE BOOL "Enable PIC for HarmonyOS shared libraries")

if(NOT DEFINED OHOS_STL OR OHOS_STL STREQUAL "")
    set(OHOS_STL "c++_shared" CACHE STRING "C++ standard library for OHOS NDK")
endif()
if(NOT DEFINED OHOS_PLATFORM OR OHOS_PLATFORM STREQUAL "")
    set(OHOS_PLATFORM "OHOS" CACHE STRING "Target OHOS platform")
endif()

# Headless core & engine defaults (Qt6::Widgets / QRhiWidget / Multimedia disabled).
set(JANUS_HEADLESS_CORE_ONLY ON CACHE BOOL "Build core/SDK without Qt Widgets UI")
set(JANUS_PLUGINS_HEADLESS ON CACHE BOOL "Build pure algorithm plugin engines without QWidget UI")
set(JANUS_ENABLE_QRHI_WIDGET OFF CACHE BOOL "Disable QRhiWidget on HarmonyOS")
set(JANUS_ENABLE_MULTIMEDIA OFF CACHE BOOL "Disable Qt6::Multimedia on HarmonyOS")
set(JANUS_REQUIRE_EXACT_QT_PATCH OFF CACHE BOOL "Allow non-exact Qt 6 patch on HarmonyOS")

if(DEFINED ENV{OHOS_NDK_HOME} AND NOT "$ENV{OHOS_NDK_HOME}" STREQUAL "")
    set(_janus_ndk_toolchain "$ENV{OHOS_NDK_HOME}/native/build/cmake/ohos.toolchain.cmake")
    if(EXISTS "${_janus_ndk_toolchain}")
        include("${_janus_ndk_toolchain}")
    else()
        set(_janus_ndk_llvm "$ENV{OHOS_NDK_HOME}/native/llvm/bin")
        set(_janus_ndk_sysroot "$ENV{OHOS_NDK_HOME}/native/sysroot")
        if(EXISTS "${_janus_ndk_llvm}/clang")
            set(CMAKE_C_COMPILER "${_janus_ndk_llvm}/clang" CACHE FILEPATH "OHOS C compiler")
            set(CMAKE_CXX_COMPILER "${_janus_ndk_llvm}/clang++" CACHE FILEPATH "OHOS C++ compiler")
        endif()
        if(EXISTS "${_janus_ndk_sysroot}")
            set(CMAKE_SYSROOT "${_janus_ndk_sysroot}" CACHE PATH "OHOS sysroot")
            list(APPEND CMAKE_FIND_ROOT_PATH "${_janus_ndk_sysroot}")
        endif()
    endif()
endif()

if(DEFINED ENV{JANUS_OHOS_QT_ROOT} AND NOT "$ENV{JANUS_OHOS_QT_ROOT}" STREQUAL "")
    if(EXISTS "$ENV{JANUS_OHOS_QT_ROOT}")
        list(PREPEND CMAKE_PREFIX_PATH "$ENV{JANUS_OHOS_QT_ROOT}")
        list(APPEND CMAKE_FIND_ROOT_PATH "$ENV{JANUS_OHOS_QT_ROOT}")
    endif()
endif()
