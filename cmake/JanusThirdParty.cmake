# JanusThirdParty.cmake
# Locates the locally pre-built dependencies under ${JANUS_3RDPARTY_DIR}.
# Each find creates an imported target so consumers use modern target_link_libraries.

if(NOT DEFINED JANUS_3RDPARTY_DIR)
    set(JANUS_3RDPARTY_DIR "${CMAKE_SOURCE_DIR}/3rdparty"
        CACHE PATH "Pre-built local dependencies directory")
endif()

if(NOT EXISTS "${JANUS_3RDPARTY_DIR}")
    message(FATAL_ERROR
        "JANUS_3RDPARTY_DIR '${JANUS_3RDPARTY_DIR}' does not exist. "
        "Set -DJANUS_3RDPARTY_DIR=<path> or place pre-built libs at <repo>/3rdparty.")
endif()

message(STATUS "JanusPic: 3rdparty root = ${JANUS_3RDPARTY_DIR}")

# ----- OpenCV (ships its own CMake config) -------------------------------
# The local OpenCV build includes the CUDA modules and therefore its
# OpenCVConfig.cmake re-runs `find_host_package(CUDA 12.8)`. We make linkage
# opt-in: skeleton modules don't need OpenCV yet, and turning it on without
# CUDA installed would fail configure for everyone. Flip JANUS_USE_OPENCV ON
# once CUDA 12.8 is on the build machine (or once a non-CUDA OpenCV ships).
option(JANUS_USE_OPENCV "Enable OpenCV via the local 3rdparty pre-built tree" OFF)
set(JANUS_HAS_OPENCV OFF)
if(JANUS_USE_OPENCV)
    set(OpenCV_DIR "${JANUS_3RDPARTY_DIR}/opencv/lib" CACHE PATH "" FORCE)
    find_package(OpenCV CONFIG QUIET)
    if(OpenCV_FOUND)
        message(STATUS "JanusPic: OpenCV ${OpenCV_VERSION} -> ${OpenCV_DIR}")
        set(JANUS_HAS_OPENCV ON)
    else()
        message(WARNING "JanusPic: OpenCV requested but not found at ${OpenCV_DIR}.")
    endif()
else()
    message(STATUS "JanusPic: OpenCV disabled (set JANUS_USE_OPENCV=ON to enable, requires CUDA 12.8).")
endif()

# ----- libtiff (ships its own CMake config) ------------------------------
set(Tiff_DIR "${JANUS_3RDPARTY_DIR}/libtiff/lib/cmake/tiff" CACHE PATH "" FORCE)
find_package(Tiff CONFIG QUIET)
if(Tiff_FOUND)
    message(STATUS "JanusPic: libtiff -> ${Tiff_DIR}")
    set(JANUS_HAS_TIFF ON)
else()
    message(STATUS "JanusPic: libtiff not found at ${Tiff_DIR} — TIFF source disabled.")
    set(JANUS_HAS_TIFF OFF)
endif()

# ----- LibRaw (raw headers + raw.lib/raw_r.lib) --------------------------
set(_libraw_root "${JANUS_3RDPARTY_DIR}/libraw")
find_path(JANUS_LIBRAW_INCLUDE_DIR libraw/libraw.h
    HINTS "${_libraw_root}/include"
    NO_DEFAULT_PATH)
find_library(JANUS_LIBRAW_LIBRARY
    NAMES raw raw_r libraw libraw_r
    HINTS "${_libraw_root}/lib"
    NO_DEFAULT_PATH)
if(JANUS_LIBRAW_INCLUDE_DIR AND JANUS_LIBRAW_LIBRARY)
    add_library(janus::libraw UNKNOWN IMPORTED)
    set_target_properties(janus::libraw PROPERTIES
        IMPORTED_LOCATION             "${JANUS_LIBRAW_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${JANUS_LIBRAW_INCLUDE_DIR}")
    message(STATUS "JanusPic: LibRaw -> ${JANUS_LIBRAW_LIBRARY}")
    set(JANUS_HAS_LIBRAW ON)
else()
    message(STATUS "JanusPic: LibRaw not found under ${_libraw_root} — RAW source disabled.")
    set(JANUS_HAS_LIBRAW OFF)
endif()

# ----- Breakpad client (Windows static libs) -----------------------------
set(_breakpad_root "${JANUS_3RDPARTY_DIR}/breakpad")
find_path(JANUS_BREAKPAD_INCLUDE_DIR client/windows/handler/exception_handler.h
    HINTS "${_breakpad_root}/include"
    NO_DEFAULT_PATH)
find_library(JANUS_BREAKPAD_CLIENT_LIBRARY
    NAMES libbreakpad_client breakpad_client
    HINTS "${_breakpad_root}/lib"
    NO_DEFAULT_PATH)
find_library(JANUS_BREAKPAD_LIBRARY
    NAMES libbreakpad breakpad
    HINTS "${_breakpad_root}/lib"
    NO_DEFAULT_PATH)
if(JANUS_BREAKPAD_INCLUDE_DIR AND JANUS_BREAKPAD_CLIENT_LIBRARY)
    add_library(janus::breakpad INTERFACE IMPORTED)
    target_include_directories(janus::breakpad INTERFACE "${JANUS_BREAKPAD_INCLUDE_DIR}")
    target_link_libraries(janus::breakpad INTERFACE
        "${JANUS_BREAKPAD_CLIENT_LIBRARY}"
        "$<$<BOOL:${JANUS_BREAKPAD_LIBRARY}>:${JANUS_BREAKPAD_LIBRARY}>")
    message(STATUS "JanusPic: Breakpad client -> ${JANUS_BREAKPAD_CLIENT_LIBRARY}")
    set(JANUS_HAS_BREAKPAD ON)
else()
    message(STATUS "JanusPic: Breakpad not found under ${_breakpad_root} — crash dumps disabled.")
    set(JANUS_HAS_BREAKPAD OFF)
endif()
