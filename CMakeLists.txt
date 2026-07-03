cmake_minimum_required(VERSION 3.28)

project(JanusPic
    VERSION      2.0.0
    DESCRIPTION  "JanusPic Viewer — micro-kernel + plugin-based image viewer"
    LANGUAGES    CXX
)

# ---------------------------------------------------------------------------
# Global project settings
# ---------------------------------------------------------------------------
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_INCLUDE_CURRENT_DIR ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)

# Output everything next to the .exe so the launched binary finds DLLs.
set(JANUS_RUNTIME_OUTPUT_DIR "${CMAKE_BINARY_DIR}/bin")
set(JANUS_PLUGIN_OUTPUT_DIR  "${JANUS_RUNTIME_OUTPUT_DIR}/plugins")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${JANUS_RUNTIME_OUTPUT_DIR}")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${JANUS_RUNTIME_OUTPUT_DIR}")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

if(MSVC)
    add_compile_options(/W4 /permissive- /Zc:__cplusplus /utf-8 /MP)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/cmake")

# ---------------------------------------------------------------------------
# Qt 6 — pinned to the local install requested by the project owner
# ---------------------------------------------------------------------------
if(NOT DEFINED JANUS_QT_ROOT)
    set(JANUS_QT_ROOT "C:/Qt/6.10.1/msvc2022_64" CACHE PATH "Qt 6 install root")
endif()
list(APPEND CMAKE_PREFIX_PATH "${JANUS_QT_ROOT}")

find_package(Qt6 6.10 REQUIRED COMPONENTS Core Gui Widgets Sql Test Concurrent PrintSupport Svg Network)
qt_standard_project_setup()

# ---------------------------------------------------------------------------
# 3rdparty (local pre-built dependencies under ./3rdparty)
# ---------------------------------------------------------------------------
include(JanusThirdParty)

# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------
include(JanusHelpers)

# ---------------------------------------------------------------------------
# Modules
# ---------------------------------------------------------------------------
add_subdirectory(base)
add_subdirectory(plugin-sdk)
add_subdirectory(core)
add_subdirectory(ui)
add_subdirectory(app)
add_subdirectory(plugins)

enable_testing()
add_subdirectory(tests)

# Note: windeployqt is wired up inside app/CMakeLists.txt because
# add_custom_command(TARGET ...) must live in the same directory the target
# was created in.
