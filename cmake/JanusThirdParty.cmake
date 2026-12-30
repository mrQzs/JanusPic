# JanusThirdParty.cmake
# Multi-mode third-party dependency router: LOCAL_WIN32, SYSTEM_OR_VCPKG, OHOS_PREBUILT.
# Preserves deterministic Qt-only baseline when JANUS_ENABLE_THIRDPARTY=OFF.

option(JANUS_ENABLE_THIRDPARTY "Enable locally pre-built optional dependencies" ON)
option(JANUS_REQUIRE_ARCHIVE "Fail configure when libarchive is unavailable" OFF)

if(NOT JANUS_ENABLE_THIRDPARTY)
    if(JANUS_REQUIRE_ARCHIVE)
        message(FATAL_ERROR "JANUS_REQUIRE_ARCHIVE needs JANUS_ENABLE_THIRDPARTY=ON")
    endif()
    foreach(_feature TIFF LIBRAW LIBHEIF LIBARCHIVE LIBJXL LIBJXL_ENC LIBEXIF BREAKPAD JPEGTRAN TURBOJPEG ZLIB)
        set(JANUS_HAS_${_feature} FALSE)
    endforeach()
    message(STATUS "JanusPic: Qt baseline (optional third-party dependencies disabled)")
    return()
endif()

if(WIN32)
    set(_janus_default_tp_mode "LOCAL_WIN32")
elseif(JANUS_PLATFORM_HARMONY OR OHOS OR CMAKE_SYSTEM_NAME MATCHES "^(OHOS|HarmonyOS)$")
    set(_janus_default_tp_mode "OHOS_PREBUILT")
else()
    set(_janus_default_tp_mode "SYSTEM_OR_VCPKG")
endif()

set(JANUS_THIRDPARTY_MODE "${_janus_default_tp_mode}" CACHE STRING
    "Third-party lookup strategy: LOCAL_WIN32, SYSTEM_OR_VCPKG, OHOS_PREBUILT")
set_property(CACHE JANUS_THIRDPARTY_MODE PROPERTY STRINGS
    LOCAL_WIN32 SYSTEM_OR_VCPKG OHOS_PREBUILT)

foreach(_feature TIFF LIBRAW LIBHEIF LIBARCHIVE LIBJXL LIBJXL_ENC LIBEXIF BREAKPAD JPEGTRAN TURBOJPEG ZLIB)
    set(JANUS_HAS_${_feature} OFF)
endforeach()
foreach(_dll_list JANUS_TIFF_RUNTIME_DLLS JANUS_LIBRAW_RUNTIME_DLLS JANUS_LIBHEIF_RUNTIME_DLLS
                  JANUS_LIBARCHIVE_RUNTIME_DLLS JANUS_LIBEXIF_RUNTIME_DLLS JANUS_ZLIB_RUNTIME_DLLS
                  JANUS_JPEGTRAN_FILES)
    set(${_dll_list} "")
endforeach()

message(STATUS "JanusPic: third-party mode = ${JANUS_THIRDPARTY_MODE}")

if(JANUS_THIRDPARTY_MODE STREQUAL "LOCAL_WIN32")
    include("${CMAKE_CURRENT_LIST_DIR}/JanusThirdPartyWin32.cmake")
elseif(JANUS_THIRDPARTY_MODE STREQUAL "SYSTEM_OR_VCPKG")
    include("${CMAKE_CURRENT_LIST_DIR}/JanusThirdPartyPosix.cmake")
elseif(JANUS_THIRDPARTY_MODE STREQUAL "OHOS_PREBUILT")
    include("${CMAKE_CURRENT_LIST_DIR}/JanusThirdPartyOhos.cmake")
else()
    message(FATAL_ERROR
        "Unsupported JANUS_THIRDPARTY_MODE '${JANUS_THIRDPARTY_MODE}'. "
        "Expected one of: LOCAL_WIN32, SYSTEM_OR_VCPKG, OHOS_PREBUILT.")
endif()

if(JANUS_REQUIRE_ARCHIVE AND NOT JANUS_HAS_LIBARCHIVE)
    message(FATAL_ERROR
        "JANUS_REQUIRE_ARCHIVE=ON but libarchive capability is disabled "
        "(mode=${JANUS_THIRDPARTY_MODE}).")
endif()
