# JanusThirdPartyOhos.cmake
# Prebuilt third-party lookup scaffold for HarmonyOS Desktop (OHOS_PREBUILT).

if(NOT DEFINED JANUS_3RDPARTY_DIR OR JANUS_3RDPARTY_DIR STREQUAL "")
    set(JANUS_3RDPARTY_DIR "${PROJECT_SOURCE_DIR}/3rdparty"
        CACHE PATH "Pre-built local dependencies directory")
endif()

if(DEFINED OHOS_ARCH AND NOT OHOS_ARCH STREQUAL "")
    set(_janus_ohos_arch "${OHOS_ARCH}")
elseif(CMAKE_SYSTEM_PROCESSOR)
    set(_janus_ohos_arch "${CMAKE_SYSTEM_PROCESSOR}")
else()
    set(_janus_ohos_arch "arm64-v8a")
endif()

set(_janus_ohos_root "${JANUS_3RDPARTY_DIR}/ohos-${_janus_ohos_arch}")

# Breakpad is Win32-only; HarmonyOS uses DFX FaultLogger (S04/S11).
set(JANUS_HAS_BREAKPAD OFF)
message(STATUS "JanusPic: Breakpad disabled on HarmonyOS (DFX FaultLogger via S04/S11)")

if(NOT EXISTS "${_janus_ohos_root}")
    message(STATUS "JanusPic: OHOS prebuilt root '${_janus_ohos_root}' not found — optional prebuilt codecs disabled")
    find_package(ZLIB QUIET)
    if(TARGET ZLIB::ZLIB)
        add_library(janus::zlib INTERFACE IMPORTED)
        set_target_properties(janus::zlib PROPERTIES
            INTERFACE_LINK_LIBRARIES "ZLIB::ZLIB")
        set(JANUS_HAS_ZLIB ON)
        message(STATUS "JanusPic: zlib -> ZLIB::ZLIB (OHOS NDK sysroot)")
    endif()
    return()
endif()

message(STATUS "JanusPic: OHOS prebuilt root = ${_janus_ohos_root}")

# ----- zlib -----------------------------------------------------------------
find_path(JANUS_OHOS_ZLIB_INCLUDE_DIR zlib.h
    HINTS "${_janus_ohos_root}/libzlib/include" "${_janus_ohos_root}/include"
    NO_DEFAULT_PATH)
find_library(JANUS_OHOS_ZLIB_LIBRARY
    NAMES z zlib
    HINTS "${_janus_ohos_root}/libzlib/lib" "${_janus_ohos_root}/lib"
    NO_DEFAULT_PATH)
if(JANUS_OHOS_ZLIB_INCLUDE_DIR AND JANUS_OHOS_ZLIB_LIBRARY)
    add_library(janus::zlib UNKNOWN IMPORTED)
    set_target_properties(janus::zlib PROPERTIES
        IMPORTED_LOCATION "${JANUS_OHOS_ZLIB_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${JANUS_OHOS_ZLIB_INCLUDE_DIR}")
    set(JANUS_HAS_ZLIB ON)
else()
    find_package(ZLIB QUIET)
    if(TARGET ZLIB::ZLIB)
        add_library(janus::zlib INTERFACE IMPORTED)
        set_target_properties(janus::zlib PROPERTIES
            INTERFACE_LINK_LIBRARIES "ZLIB::ZLIB")
        set(JANUS_HAS_ZLIB ON)
    endif()
endif()

# ----- libtiff (normalized to TIFF::tiff) -----------------------------------
find_path(JANUS_OHOS_TIFF_INCLUDE_DIR tiffio.h
    HINTS "${_janus_ohos_root}/libtiff/include" "${_janus_ohos_root}/include"
    NO_DEFAULT_PATH)
find_library(JANUS_OHOS_TIFF_LIBRARY
    NAMES tiff libtiff
    HINTS "${_janus_ohos_root}/libtiff/lib" "${_janus_ohos_root}/lib"
    NO_DEFAULT_PATH)
if(JANUS_OHOS_TIFF_INCLUDE_DIR AND JANUS_OHOS_TIFF_LIBRARY)
    add_library(TIFF::tiff UNKNOWN IMPORTED)
    set_target_properties(TIFF::tiff PROPERTIES
        IMPORTED_LOCATION "${JANUS_OHOS_TIFF_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${JANUS_OHOS_TIFF_INCLUDE_DIR}")
    set(JANUS_HAS_TIFF ON)
endif()

# ----- LibRaw ---------------------------------------------------------------
find_path(JANUS_OHOS_LIBRAW_INCLUDE_DIR libraw/libraw.h
    HINTS "${_janus_ohos_root}/libraw/include" "${_janus_ohos_root}/include"
    NO_DEFAULT_PATH)
find_library(JANUS_OHOS_LIBRAW_LIBRARY
    NAMES raw_r raw libraw_r libraw
    HINTS "${_janus_ohos_root}/libraw/lib" "${_janus_ohos_root}/lib"
    NO_DEFAULT_PATH)
if(JANUS_OHOS_LIBRAW_INCLUDE_DIR AND JANUS_OHOS_LIBRAW_LIBRARY)
    add_library(janus::libraw UNKNOWN IMPORTED)
    set_target_properties(janus::libraw PROPERTIES
        IMPORTED_LOCATION "${JANUS_OHOS_LIBRAW_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${JANUS_OHOS_LIBRAW_INCLUDE_DIR}")
    set(JANUS_HAS_LIBRAW ON)
endif()

# ----- libheif (requires libheif/heif_items.h >= 1.21) ----------------------
find_path(JANUS_OHOS_LIBHEIF_INCLUDE_DIR libheif/heif_items.h
    HINTS "${_janus_ohos_root}/libheif/include" "${_janus_ohos_root}/include"
    NO_DEFAULT_PATH)
find_library(JANUS_OHOS_LIBHEIF_LIBRARY
    NAMES heif libheif
    HINTS "${_janus_ohos_root}/libheif/lib" "${_janus_ohos_root}/lib"
    NO_DEFAULT_PATH)
if(JANUS_OHOS_LIBHEIF_INCLUDE_DIR AND JANUS_OHOS_LIBHEIF_LIBRARY)
    add_library(janus::libheif UNKNOWN IMPORTED)
    set_target_properties(janus::libheif PROPERTIES
        IMPORTED_LOCATION "${JANUS_OHOS_LIBHEIF_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${JANUS_OHOS_LIBHEIF_INCLUDE_DIR}")
    set(JANUS_HAS_LIBHEIF ON)
endif()

# ----- libjxl ---------------------------------------------------------------
find_path(JANUS_OHOS_LIBJXL_INCLUDE_DIR jxl/decode.h
    HINTS "${_janus_ohos_root}/libjxl/include" "${_janus_ohos_root}/include"
    NO_DEFAULT_PATH)
set(_ohos_jxl_libs "")
set(_ohos_jxl_ok ON)
set(_ohos_jxl_is_static FALSE)
foreach(_jxl_name IN ITEMS jxl_dec jxl_threads hwy brotlicommon brotlidec)
    string(TOUPPER "${_jxl_name}" _jxl_var)
    find_library(JANUS_OHOS_LIBJXL_${_jxl_var}_LIBRARY
        NAMES ${_jxl_name}
        HINTS "${_janus_ohos_root}/libjxl/lib" "${_janus_ohos_root}/lib"
        NO_DEFAULT_PATH)
    if(JANUS_OHOS_LIBJXL_${_jxl_var}_LIBRARY)
        list(APPEND _ohos_jxl_libs "${JANUS_OHOS_LIBJXL_${_jxl_var}_LIBRARY}")
        if(JANUS_OHOS_LIBJXL_${_jxl_var}_LIBRARY MATCHES "\\.a$")
            set(_ohos_jxl_is_static TRUE)
        endif()
    elseif(_jxl_name STREQUAL "jxl_dec" OR _jxl_name STREQUAL "jxl_threads")
        set(_ohos_jxl_ok OFF)
    endif()
endforeach()
if(JANUS_OHOS_LIBJXL_INCLUDE_DIR AND _ohos_jxl_ok)
    add_library(janus::libjxl INTERFACE IMPORTED)
    set_target_properties(janus::libjxl PROPERTIES
        INTERFACE_INCLUDE_DIRECTORIES "${JANUS_OHOS_LIBJXL_INCLUDE_DIR}"
        INTERFACE_LINK_LIBRARIES "${_ohos_jxl_libs}")
    if(_ohos_jxl_is_static)
        set_target_properties(janus::libjxl PROPERTIES
            INTERFACE_COMPILE_DEFINITIONS "JXL_STATIC_DEFINE;JXL_THREADS_STATIC_DEFINE")
    endif()
    set(JANUS_HAS_LIBJXL ON)
endif()

# ----- libarchive -----------------------------------------------------------
find_path(JANUS_OHOS_LIBARCHIVE_INCLUDE_DIR archive.h
    HINTS "${_janus_ohos_root}/LibArchive/include" "${_janus_ohos_root}/libarchive/include" "${_janus_ohos_root}/include"
    NO_DEFAULT_PATH)
find_library(JANUS_OHOS_LIBARCHIVE_LIBRARY
    NAMES archive libarchive
    HINTS "${_janus_ohos_root}/LibArchive/lib" "${_janus_ohos_root}/libarchive/lib" "${_janus_ohos_root}/lib"
    NO_DEFAULT_PATH)
if(JANUS_OHOS_LIBARCHIVE_INCLUDE_DIR AND JANUS_OHOS_LIBARCHIVE_LIBRARY)
    add_library(janus::libarchive UNKNOWN IMPORTED)
    set_target_properties(janus::libarchive PROPERTIES
        IMPORTED_LOCATION "${JANUS_OHOS_LIBARCHIVE_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${JANUS_OHOS_LIBARCHIVE_INCLUDE_DIR}")
    set(JANUS_HAS_LIBARCHIVE ON)
endif()

# ----- libexif --------------------------------------------------------------
find_path(JANUS_OHOS_LIBEXIF_INCLUDE_DIR libexif/exif-data.h
    HINTS "${_janus_ohos_root}/libexif/include" "${_janus_ohos_root}/include"
    NO_DEFAULT_PATH)
find_library(JANUS_OHOS_LIBEXIF_LIBRARY
    NAMES exif libexif
    HINTS "${_janus_ohos_root}/libexif/lib" "${_janus_ohos_root}/lib"
    NO_DEFAULT_PATH)
if(JANUS_OHOS_LIBEXIF_INCLUDE_DIR AND JANUS_OHOS_LIBEXIF_LIBRARY)
    add_library(janus::libexif UNKNOWN IMPORTED)
    set_target_properties(janus::libexif PROPERTIES
        IMPORTED_LOCATION "${JANUS_OHOS_LIBEXIF_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${JANUS_OHOS_LIBEXIF_INCLUDE_DIR}")
    set(JANUS_HAS_LIBEXIF ON)
endif()

# ----- jpegtran -------------------------------------------------------------
find_program(JANUS_JPEGTRAN_EXECUTABLE
    NAMES jpegtran
    HINTS "${_janus_ohos_root}/libjpeg-turbo/bin" "${_janus_ohos_root}/bin"
    NO_DEFAULT_PATH)
if(JANUS_JPEGTRAN_EXECUTABLE)
    set(JANUS_HAS_JPEGTRAN ON)
endif()

# ----- turbojpeg ------------------------------------------------------------
find_path(JANUS_OHOS_TURBOJPEG_INCLUDE_DIR turbojpeg.h
    HINTS "${_janus_ohos_root}/libjpeg-turbo/include" "${_janus_ohos_root}/include"
    NO_DEFAULT_PATH)
find_library(JANUS_OHOS_TURBOJPEG_LIBRARY
    NAMES turbojpeg libturbojpeg
    HINTS "${_janus_ohos_root}/libjpeg-turbo/lib" "${_janus_ohos_root}/lib"
    NO_DEFAULT_PATH)
if(JANUS_OHOS_TURBOJPEG_INCLUDE_DIR AND JANUS_OHOS_TURBOJPEG_LIBRARY)
    add_library(janus::turbojpeg UNKNOWN IMPORTED)
    set_target_properties(janus::turbojpeg PROPERTIES
        IMPORTED_LOCATION "${JANUS_OHOS_TURBOJPEG_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${JANUS_OHOS_TURBOJPEG_INCLUDE_DIR}")
    set(JANUS_HAS_TURBOJPEG ON)
endif()
