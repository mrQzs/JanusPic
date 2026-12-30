# JanusThirdPartyPosix.cmake
# System / Homebrew / vcpkg third-party lookup for POSIX (Linux & macOS).

find_package(PkgConfig QUIET)

set(_janus_posix_prefix_hints "")
set(_janus_libarchive_hints "")
set(_janus_posix_bin_hints "")
if(APPLE)
    foreach(_cand
        "$ENV{HOMEBREW_PREFIX}"
        "$ENV{HOMEBREW_PREFIX}/opt/jpeg-turbo"
        "$ENV{HOME}/homebrew"
        "$ENV{HOME}/homebrew/opt/jpeg-turbo"
        "$ENV{HOME}/janus-deps"
        "/opt/homebrew"
        "/opt/homebrew/opt/jpeg-turbo"
        "/usr/local"
        "/usr/local/opt/jpeg-turbo")
        if(_cand AND EXISTS "${_cand}")
            list(APPEND _janus_posix_prefix_hints "${_cand}")
            if(EXISTS "${_cand}/bin")
                list(APPEND _janus_posix_bin_hints "${_cand}/bin")
            endif()
        endif()
    endforeach()
    foreach(_cand
        "$ENV{HOMEBREW_PREFIX}/opt/libarchive"
        "$ENV{HOME}/homebrew/opt/libarchive"
        "/opt/homebrew/opt/libarchive"
        "/usr/local/opt/libarchive")
        if(_cand AND EXISTS "${_cand}")
            list(APPEND _janus_libarchive_hints "${_cand}")
        endif()
    endforeach()
    list(APPEND _janus_libarchive_hints ${_janus_posix_prefix_hints})
endif()

# ----- Breakpad (Win32-only; S04 provides native POSIX crash reporting) -----
set(JANUS_HAS_BREAKPAD OFF)
message(STATUS "JanusPic: Breakpad disabled on POSIX (native crash reporting via S04 SPI)")

# ----- zlib (SVG .svgz bounded decompression) -------------------------------
find_package(ZLIB QUIET)
if(TARGET ZLIB::ZLIB)
    add_library(janus::zlib INTERFACE IMPORTED)
    set_target_properties(janus::zlib PROPERTIES
        INTERFACE_LINK_LIBRARIES "ZLIB::ZLIB")
    message(STATUS "JanusPic: zlib -> ZLIB::ZLIB")
    set(JANUS_HAS_ZLIB ON)
elseif(PkgConfig_FOUND)
    pkg_check_modules(PC_ZLIB IMPORTED_TARGET QUIET zlib)
    if(PC_ZLIB_FOUND AND TARGET PkgConfig::PC_ZLIB)
        add_library(janus::zlib INTERFACE IMPORTED)
        set_target_properties(janus::zlib PROPERTIES
            INTERFACE_LINK_LIBRARIES "PkgConfig::PC_ZLIB")
        message(STATUS "JanusPic: zlib -> PkgConfig::PC_ZLIB (${PC_ZLIB_VERSION})")
        set(JANUS_HAS_ZLIB ON)
    endif()
endif()
if(NOT JANUS_HAS_ZLIB)
    message(STATUS "JanusPic: zlib not found — SVG .svgz disabled")
endif()

# ----- libtiff (normalized to TIFF::tiff) -----------------------------------
find_package(Tiff CONFIG QUIET HINTS ${_janus_posix_prefix_hints})
if(NOT TARGET TIFF::tiff)
    find_package(TIFF QUIET)
endif()
if(NOT TARGET TIFF::tiff AND NOT TARGET TIFF::TIFF AND PkgConfig_FOUND)
    pkg_check_modules(PC_LIBTIFF IMPORTED_TARGET QUIET libtiff-4)
endif()
if(TARGET TIFF::tiff)
    message(STATUS "JanusPic: libtiff -> TIFF::tiff")
    set(JANUS_HAS_TIFF ON)
elseif(TARGET TIFF::TIFF)
    add_library(TIFF::tiff INTERFACE IMPORTED)
    set_target_properties(TIFF::tiff PROPERTIES
        INTERFACE_LINK_LIBRARIES "TIFF::TIFF")
    message(STATUS "JanusPic: libtiff -> TIFF::TIFF (wrapped as TIFF::tiff)")
    set(JANUS_HAS_TIFF ON)
elseif(PC_LIBTIFF_FOUND AND TARGET PkgConfig::PC_LIBTIFF)
    add_library(TIFF::tiff INTERFACE IMPORTED)
    set_target_properties(TIFF::tiff PROPERTIES
        INTERFACE_LINK_LIBRARIES "PkgConfig::PC_LIBTIFF")
    message(STATUS "JanusPic: libtiff -> PkgConfig::PC_LIBTIFF (${PC_LIBTIFF_VERSION})")
    set(JANUS_HAS_TIFF ON)
else()
    find_path(JANUS_TIFF_INCLUDE_DIR tiffio.h
        HINTS ${_janus_posix_prefix_hints}
        PATH_SUFFIXES include)
    find_library(JANUS_TIFF_LIBRARY
        NAMES tiff libtiff
        HINTS ${_janus_posix_prefix_hints}
        PATH_SUFFIXES lib)
    if(JANUS_TIFF_INCLUDE_DIR AND JANUS_TIFF_LIBRARY)
        add_library(TIFF::tiff UNKNOWN IMPORTED)
        set_target_properties(TIFF::tiff PROPERTIES
            IMPORTED_LOCATION "${JANUS_TIFF_LIBRARY}"
            INTERFACE_INCLUDE_DIRECTORIES "${JANUS_TIFF_INCLUDE_DIR}")
        message(STATUS "JanusPic: libtiff -> ${JANUS_TIFF_LIBRARY}")
        set(JANUS_HAS_TIFF ON)
    else()
        message(STATUS "JanusPic: libtiff not found — TIFF source disabled")
    endif()
endif()

# ----- LibRaw ---------------------------------------------------------------
find_package(libraw CONFIG QUIET HINTS ${_janus_posix_prefix_hints})
if(TARGET libraw::raw_r)
    add_library(janus::libraw INTERFACE IMPORTED)
    set_target_properties(janus::libraw PROPERTIES
        INTERFACE_LINK_LIBRARIES "libraw::raw_r")
    message(STATUS "JanusPic: LibRaw -> libraw::raw_r")
    set(JANUS_HAS_LIBRAW ON)
elseif(TARGET libraw::raw)
    add_library(janus::libraw INTERFACE IMPORTED)
    set_target_properties(janus::libraw PROPERTIES
        INTERFACE_LINK_LIBRARIES "libraw::raw")
    message(STATUS "JanusPic: LibRaw -> libraw::raw")
    set(JANUS_HAS_LIBRAW ON)
else()
    if(PkgConfig_FOUND)
        pkg_check_modules(PC_LIBRAW IMPORTED_TARGET QUIET libraw_r)
        if(NOT PC_LIBRAW_FOUND OR NOT TARGET PkgConfig::PC_LIBRAW)
            pkg_check_modules(PC_LIBRAW IMPORTED_TARGET QUIET libraw)
        endif()
    endif()
    if(PC_LIBRAW_FOUND AND TARGET PkgConfig::PC_LIBRAW)
        add_library(janus::libraw INTERFACE IMPORTED)
        set_target_properties(janus::libraw PROPERTIES
            INTERFACE_LINK_LIBRARIES "PkgConfig::PC_LIBRAW")
        message(STATUS "JanusPic: LibRaw -> PkgConfig::PC_LIBRAW (${PC_LIBRAW_VERSION})")
        set(JANUS_HAS_LIBRAW ON)
    else()
        find_path(JANUS_LIBRAW_INCLUDE_DIR libraw/libraw.h
            HINTS ${_janus_posix_prefix_hints}
            PATH_SUFFIXES include)
        find_library(JANUS_LIBRAW_LIBRARY
            NAMES raw_r raw libraw_r libraw
            HINTS ${_janus_posix_prefix_hints}
            PATH_SUFFIXES lib)
        if(JANUS_LIBRAW_INCLUDE_DIR AND JANUS_LIBRAW_LIBRARY)
            add_library(janus::libraw UNKNOWN IMPORTED)
            set_target_properties(janus::libraw PROPERTIES
                IMPORTED_LOCATION "${JANUS_LIBRAW_LIBRARY}"
                INTERFACE_INCLUDE_DIRECTORIES "${JANUS_LIBRAW_INCLUDE_DIR}")
            message(STATUS "JanusPic: LibRaw -> ${JANUS_LIBRAW_LIBRARY}")
            set(JANUS_HAS_LIBRAW ON)
        endif()
    endif()
endif()
if(NOT JANUS_HAS_LIBRAW)
    message(STATUS "JanusPic: LibRaw not found — RAW source disabled")
endif()

# ----- libheif (requires >= 1.21.0 AND libheif/heif_items.h) ----------------
set(_janus_heif_target "")
set(_janus_heif_version "")
set(_janus_heif_inc_hints "")
find_package(libheif CONFIG QUIET HINTS ${_janus_posix_prefix_hints})
if(TARGET heif)
    set(_janus_heif_target "heif")
    set(_janus_heif_version "${libheif_VERSION}")
    get_target_property(_heif_iface_inc heif INTERFACE_INCLUDE_DIRECTORIES)
    if(_heif_iface_inc)
        foreach(_inc IN LISTS _heif_iface_inc)
            if(NOT _inc MATCHES "\\$<")
                list(APPEND _janus_heif_inc_hints "${_inc}")
            endif()
        endforeach()
    endif()
elseif(PkgConfig_FOUND)
    pkg_check_modules(PC_LIBHEIF IMPORTED_TARGET QUIET libheif)
    if(PC_LIBHEIF_FOUND AND TARGET PkgConfig::PC_LIBHEIF)
        set(_janus_heif_target "PkgConfig::PC_LIBHEIF")
        set(_janus_heif_version "${PC_LIBHEIF_VERSION}")
        list(APPEND _janus_heif_inc_hints ${PC_LIBHEIF_INCLUDE_DIRS} ${PC_LIBHEIF_INCLUDEDIR})
    endif()
endif()

if(_janus_heif_target)
    unset(_janus_heif_items_h CACHE)
    if(_janus_heif_inc_hints)
        find_file(_janus_heif_items_h
            NAMES libheif/heif_items.h
            HINTS ${_janus_heif_inc_hints}
            NO_DEFAULT_PATH)
    else()
        find_file(_janus_heif_items_h NAMES libheif/heif_items.h)
    endif()
    if(_janus_heif_version VERSION_GREATER_EQUAL "1.21.0" AND _janus_heif_items_h)
        add_library(janus::libheif INTERFACE IMPORTED)
        set_target_properties(janus::libheif PROPERTIES
            INTERFACE_LINK_LIBRARIES "${_janus_heif_target}")
        message(STATUS "JanusPic: libheif -> ${_janus_heif_target} (${_janus_heif_version})")
        set(JANUS_HAS_LIBHEIF ON)
    else()
        message(STATUS "JanusPic: libheif ${_janus_heif_version} lacks >= 1.21.0 / libheif/heif_items.h required by HeifImageSource — HEIF disabled")
        set(JANUS_HAS_LIBHEIF OFF)
    endif()
    unset(_janus_heif_items_h CACHE)
else()
    message(STATUS "JanusPic: libheif not found — HEIF source disabled")
endif()

# ----- libjxl (shared .so/.dylib has NO JXL_STATIC_DEFINE) ------------------
set(_janus_jxl_links "")
set(_janus_jxl_is_static FALSE)
find_package(libjxl CONFIG QUIET HINTS ${_janus_posix_prefix_hints})
if(TARGET libjxl::libjxl)
    list(APPEND _janus_jxl_links libjxl::libjxl)
    if(TARGET libjxl::libjxl_threads)
        list(APPEND _janus_jxl_links libjxl::libjxl_threads)
    endif()
elseif(TARGET jxl::jxl)
    list(APPEND _janus_jxl_links jxl::jxl)
    if(TARGET jxl::jxl_threads)
        list(APPEND _janus_jxl_links jxl::jxl_threads)
    endif()
elseif(PkgConfig_FOUND)
    pkg_check_modules(PC_LIBJXL IMPORTED_TARGET QUIET libjxl)
    pkg_check_modules(PC_LIBJXL_THREADS IMPORTED_TARGET QUIET libjxl_threads)
    if(PC_LIBJXL_FOUND AND PC_LIBJXL_THREADS_FOUND AND TARGET PkgConfig::PC_LIBJXL AND TARGET PkgConfig::PC_LIBJXL_THREADS)
        set(_janus_jxl_links "PkgConfig::PC_LIBJXL;PkgConfig::PC_LIBJXL_THREADS")
        foreach(_lib IN LISTS PC_LIBJXL_LINK_LIBRARIES PC_LIBJXL_THREADS_LINK_LIBRARIES)
            if(_lib MATCHES "\\.a$")
                set(_janus_jxl_is_static TRUE)
            endif()
        endforeach()
    endif()
endif()

if(_janus_jxl_links)
    add_library(janus::libjxl INTERFACE IMPORTED)
    set_target_properties(janus::libjxl PROPERTIES
        INTERFACE_LINK_LIBRARIES "${_janus_jxl_links}")
    if(_janus_jxl_is_static)
        set_target_properties(janus::libjxl PROPERTIES
            INTERFACE_COMPILE_DEFINITIONS "JXL_STATIC_DEFINE;JXL_THREADS_STATIC_DEFINE")
    endif()
    message(STATUS "JanusPic: libjxl -> ${_janus_jxl_links} (static=${_janus_jxl_is_static})")
    set(JANUS_HAS_LIBJXL ON)
    set(JANUS_HAS_LIBJXL_ENC ON)
else()
    find_path(JANUS_LIBJXL_INCLUDE_DIR jxl/decode.h
        HINTS ${_janus_posix_prefix_hints}
        PATH_SUFFIXES include)
    find_path(JANUS_LIBJXL_ENC_INCLUDE_DIR jxl/encode.h
        HINTS ${_janus_posix_prefix_hints}
        PATH_SUFFIXES include)
    find_library(JANUS_LIBJXL_DEC_LIBRARY
        NAMES jxl jxl_dec
        HINTS ${_janus_posix_prefix_hints}
        PATH_SUFFIXES lib)
    find_library(JANUS_LIBJXL_THREADS_LIBRARY
        NAMES jxl_threads
        HINTS ${_janus_posix_prefix_hints}
        PATH_SUFFIXES lib)
    if(JANUS_LIBJXL_INCLUDE_DIR AND JANUS_LIBJXL_DEC_LIBRARY AND JANUS_LIBJXL_THREADS_LIBRARY)
        set(_jxl_fallback_libs "${JANUS_LIBJXL_DEC_LIBRARY};${JANUS_LIBJXL_THREADS_LIBRARY}")
        if(JANUS_LIBJXL_DEC_LIBRARY MATCHES "\\.a$")
            set(_janus_jxl_is_static TRUE)
            foreach(_dep IN ITEMS jxl_cms hwy brotlienc brotlidec brotlicommon)
                string(TOUPPER "${_dep}" _dep_var)
                find_library(JANUS_LIBJXL_${_dep_var}_LIBRARY
                    NAMES ${_dep}
                    HINTS ${_janus_posix_prefix_hints}
                    PATH_SUFFIXES lib)
                if(JANUS_LIBJXL_${_dep_var}_LIBRARY)
                    list(APPEND _jxl_fallback_libs "${JANUS_LIBJXL_${_dep_var}_LIBRARY}")
                endif()
            endforeach()
        endif()
        add_library(janus::libjxl INTERFACE IMPORTED)
        set_target_properties(janus::libjxl PROPERTIES
            INTERFACE_INCLUDE_DIRECTORIES "${JANUS_LIBJXL_INCLUDE_DIR}"
            INTERFACE_LINK_LIBRARIES "${_jxl_fallback_libs}")
        if(_janus_jxl_is_static)
            set_target_properties(janus::libjxl PROPERTIES
                INTERFACE_COMPILE_DEFINITIONS "JXL_STATIC_DEFINE;JXL_THREADS_STATIC_DEFINE;JXL_CMS_STATIC_DEFINE")
        endif()
        message(STATUS "JanusPic: libjxl -> ${JANUS_LIBJXL_DEC_LIBRARY} (static=${_janus_jxl_is_static})")
        set(JANUS_HAS_LIBJXL ON)
        if(JANUS_LIBJXL_ENC_INCLUDE_DIR AND NOT JANUS_LIBJXL_DEC_LIBRARY MATCHES "jxl_dec")
            set(JANUS_HAS_LIBJXL_ENC ON)
        endif()
    else()
        message(STATUS "JanusPic: libjxl not found — JXL source disabled")
    endif()
endif()

# ----- libarchive (with Homebrew keg-only opt/libarchive hints) -------------
find_package(LibArchive QUIET HINTS ${_janus_libarchive_hints})
if(TARGET LibArchive::LibArchive)
    add_library(janus::libarchive INTERFACE IMPORTED)
    set_target_properties(janus::libarchive PROPERTIES
        INTERFACE_LINK_LIBRARIES "LibArchive::LibArchive")
    message(STATUS "JanusPic: libarchive -> LibArchive::LibArchive (${LibArchive_VERSION})")
    set(JANUS_HAS_LIBARCHIVE ON)
else()
    if(PkgConfig_FOUND)
        pkg_check_modules(PC_LIBARCHIVE IMPORTED_TARGET QUIET libarchive)
    endif()
    if(PC_LIBARCHIVE_FOUND AND TARGET PkgConfig::PC_LIBARCHIVE)
        add_library(janus::libarchive INTERFACE IMPORTED)
        set_target_properties(janus::libarchive PROPERTIES
            INTERFACE_LINK_LIBRARIES "PkgConfig::PC_LIBARCHIVE")
        message(STATUS "JanusPic: libarchive -> PkgConfig::PC_LIBARCHIVE (${PC_LIBARCHIVE_VERSION})")
        set(JANUS_HAS_LIBARCHIVE ON)
    else()
        find_path(JANUS_LIBARCHIVE_INCLUDE_DIR archive.h
            HINTS ${_janus_libarchive_hints}
            PATH_SUFFIXES include)
        find_library(JANUS_LIBARCHIVE_LIBRARY
            NAMES archive libarchive
            HINTS ${_janus_libarchive_hints}
            PATH_SUFFIXES lib)
        if(JANUS_LIBARCHIVE_INCLUDE_DIR AND JANUS_LIBARCHIVE_LIBRARY)
            add_library(janus::libarchive UNKNOWN IMPORTED)
            set_target_properties(janus::libarchive PROPERTIES
                IMPORTED_LOCATION "${JANUS_LIBARCHIVE_LIBRARY}"
                INTERFACE_INCLUDE_DIRECTORIES "${JANUS_LIBARCHIVE_INCLUDE_DIR}")
            message(STATUS "JanusPic: libarchive -> ${JANUS_LIBARCHIVE_LIBRARY}")
            set(JANUS_HAS_LIBARCHIVE ON)
        endif()
    endif()
endif()
if(NOT JANUS_HAS_LIBARCHIVE)
    message(STATUS "JanusPic: libarchive not found — archive reading disabled")
endif()

# ----- libexif --------------------------------------------------------------
if(PkgConfig_FOUND)
    pkg_check_modules(PC_LIBEXIF IMPORTED_TARGET QUIET libexif)
endif()
if(PC_LIBEXIF_FOUND AND TARGET PkgConfig::PC_LIBEXIF)
    add_library(janus::libexif INTERFACE IMPORTED)
    set_target_properties(janus::libexif PROPERTIES
        INTERFACE_LINK_LIBRARIES "PkgConfig::PC_LIBEXIF")
    message(STATUS "JanusPic: libexif -> PkgConfig::PC_LIBEXIF (${PC_LIBEXIF_VERSION})")
    set(JANUS_HAS_LIBEXIF ON)
else()
    find_path(JANUS_LIBEXIF_INCLUDE_DIR libexif/exif-data.h
        HINTS ${_janus_posix_prefix_hints}
        PATH_SUFFIXES include)
    find_library(JANUS_LIBEXIF_LIBRARY
        NAMES exif libexif
        HINTS ${_janus_posix_prefix_hints}
        PATH_SUFFIXES lib)
    if(JANUS_LIBEXIF_INCLUDE_DIR AND JANUS_LIBEXIF_LIBRARY)
        add_library(janus::libexif UNKNOWN IMPORTED)
        set_target_properties(janus::libexif PROPERTIES
            IMPORTED_LOCATION "${JANUS_LIBEXIF_LIBRARY}"
            INTERFACE_INCLUDE_DIRECTORIES "${JANUS_LIBEXIF_INCLUDE_DIR}")
        message(STATUS "JanusPic: libexif -> ${JANUS_LIBEXIF_LIBRARY}")
        set(JANUS_HAS_LIBEXIF ON)
    else()
        message(STATUS "JanusPic: libexif not found — EXIF reading disabled")
    endif()
endif()

# ----- jpegtran (lossless JPEG rotation CLI tool) ---------------------------
find_program(JANUS_JPEGTRAN_EXECUTABLE
    NAMES jpegtran
    HINTS ${_janus_posix_bin_hints})
if(JANUS_JPEGTRAN_EXECUTABLE)
    message(STATUS "JanusPic: jpegtran -> ${JANUS_JPEGTRAN_EXECUTABLE}")
    set(JANUS_HAS_JPEGTRAN ON)
else()
    message(STATUS "JanusPic: jpegtran not found — lossless JPEG rotation disabled")
    set(JANUS_HAS_JPEGTRAN OFF)
endif()

# ----- turbojpeg (in-process lossless JPEG transform via tjTransform) -------
set(_janus_turbojpeg_found FALSE)
if(APPLE)
    # Prefer static libturbojpeg.a on macOS when present (e.g. Homebrew keg-only
    # arm64) so dylibs do not embed non-relocatable /Users/... install_names.
    find_path(JANUS_TURBOJPEG_STATIC_INCLUDE_DIR turbojpeg.h
        HINTS ${_janus_posix_prefix_hints}
        PATH_SUFFIXES include)
    find_library(JANUS_TURBOJPEG_STATIC_LIBRARY
        NAMES libturbojpeg.a
        HINTS ${_janus_posix_prefix_hints}
        PATH_SUFFIXES lib)
    if(JANUS_TURBOJPEG_STATIC_INCLUDE_DIR AND JANUS_TURBOJPEG_STATIC_LIBRARY)
        add_library(janus::turbojpeg UNKNOWN IMPORTED)
        set_target_properties(janus::turbojpeg PROPERTIES
            IMPORTED_LOCATION "${JANUS_TURBOJPEG_STATIC_LIBRARY}"
            INTERFACE_INCLUDE_DIRECTORIES "${JANUS_TURBOJPEG_STATIC_INCLUDE_DIR}")
        message(STATUS "JanusPic: turbojpeg -> ${JANUS_TURBOJPEG_STATIC_LIBRARY} (static)")
        set(_janus_turbojpeg_found TRUE)
    endif()
endif()
if(NOT _janus_turbojpeg_found)
    find_package(libjpeg-turbo CONFIG QUIET HINTS ${_janus_posix_prefix_hints})
    if(TARGET libjpeg-turbo::turbojpeg)
        add_library(janus::turbojpeg INTERFACE IMPORTED)
        set_target_properties(janus::turbojpeg PROPERTIES
            INTERFACE_LINK_LIBRARIES "libjpeg-turbo::turbojpeg")
        message(STATUS "JanusPic: turbojpeg -> libjpeg-turbo::turbojpeg")
        set(_janus_turbojpeg_found TRUE)
    elseif(TARGET libjpeg-turbo::turbojpeg-static)
        add_library(janus::turbojpeg INTERFACE IMPORTED)
        set_target_properties(janus::turbojpeg PROPERTIES
            INTERFACE_LINK_LIBRARIES "libjpeg-turbo::turbojpeg-static")
        message(STATUS "JanusPic: turbojpeg -> libjpeg-turbo::turbojpeg-static")
        set(_janus_turbojpeg_found TRUE)
    elseif(PkgConfig_FOUND)
        pkg_check_modules(PC_LIBTURBOJPEG IMPORTED_TARGET QUIET libturbojpeg)
        if(PC_LIBTURBOJPEG_FOUND AND TARGET PkgConfig::PC_LIBTURBOJPEG)
            add_library(janus::turbojpeg INTERFACE IMPORTED)
            set_target_properties(janus::turbojpeg PROPERTIES
                INTERFACE_LINK_LIBRARIES "PkgConfig::PC_LIBTURBOJPEG")
            message(STATUS "JanusPic: turbojpeg -> PkgConfig::PC_LIBTURBOJPEG (${PC_LIBTURBOJPEG_VERSION})")
            set(_janus_turbojpeg_found TRUE)
        endif()
    endif()
endif()
if(NOT _janus_turbojpeg_found)
    find_path(JANUS_TURBOJPEG_INCLUDE_DIR turbojpeg.h
        HINTS ${_janus_posix_prefix_hints}
        PATH_SUFFIXES include)
    find_library(JANUS_TURBOJPEG_LIBRARY
        NAMES turbojpeg libturbojpeg
        HINTS ${_janus_posix_prefix_hints}
        PATH_SUFFIXES lib)
    if(JANUS_TURBOJPEG_INCLUDE_DIR AND JANUS_TURBOJPEG_LIBRARY)
        add_library(janus::turbojpeg UNKNOWN IMPORTED)
        set_target_properties(janus::turbojpeg PROPERTIES
            IMPORTED_LOCATION "${JANUS_TURBOJPEG_LIBRARY}"
            INTERFACE_INCLUDE_DIRECTORIES "${JANUS_TURBOJPEG_INCLUDE_DIR}")
        message(STATUS "JanusPic: turbojpeg -> ${JANUS_TURBOJPEG_LIBRARY}")
        set(_janus_turbojpeg_found TRUE)
    endif()
endif()
if(_janus_turbojpeg_found)
    set(JANUS_HAS_TURBOJPEG ON)
else()
    message(STATUS "JanusPic: turbojpeg not found — in-process tjTransform disabled")
    set(JANUS_HAS_TURBOJPEG OFF)
endif()
