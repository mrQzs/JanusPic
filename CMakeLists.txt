cmake_minimum_required(VERSION 3.28)

if(APPLE AND (NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET OR CMAKE_OSX_DEPLOYMENT_TARGET STREQUAL ""))
    set(CMAKE_OSX_DEPLOYMENT_TARGET "13.0" CACHE STRING "Minimum macOS deployment version")
endif()

project(JanusPic
    VERSION      1.1.0
    DESCRIPTION  "JanusPic Viewer — micro-kernel + plugin-based image viewer"
    LANGUAGES    C CXX
)

# ---------------------------------------------------------------------------
# Global project settings
# ---------------------------------------------------------------------------
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(APPLE)
    enable_language(OBJCXX)
    set(CMAKE_OBJCXX_STANDARD 20)
    set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
    set(CMAKE_OBJCXX_EXTENSIONS OFF)
endif()

set(CMAKE_INCLUDE_CURRENT_DIR ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)

set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_C_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)

if(OHOS OR CMAKE_SYSTEM_NAME MATCHES "^(OHOS|HarmonyOS)$")
    set(JANUS_PLATFORM_HARMONY TRUE)
else()
    set(JANUS_PLATFORM_HARMONY FALSE)
endif()

# Output everything next to the .exe so the launched binary finds DLLs.
set(JANUS_RUNTIME_OUTPUT_DIR "${CMAKE_BINARY_DIR}/bin")
set(JANUS_PLUGIN_OUTPUT_DIR  "${JANUS_RUNTIME_OUTPUT_DIR}/plugins")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${JANUS_RUNTIME_OUTPUT_DIR}")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${JANUS_RUNTIME_OUTPUT_DIR}")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

set(CMAKE_MACOSX_RPATH ON)
set(CMAKE_BUILD_RPATH_USE_ORIGIN ON)
if(APPLE)
    set(CMAKE_BUILD_RPATH "@loader_path;@executable_path;@executable_path/../Frameworks")
    set(CMAKE_INSTALL_RPATH "@loader_path;@executable_path;@executable_path/../Frameworks")
elseif(UNIX)
    set(CMAKE_BUILD_RPATH "$ORIGIN")
    set(CMAKE_INSTALL_RPATH "$ORIGIN")
endif()

if(MSVC)
    set(JANUS_MSVC_COMPILE_JOBS "" CACHE STRING "Per-project /MP limit (empty uses MSVC default)")
    if(NOT JANUS_MSVC_COMPILE_JOBS STREQUAL "" AND NOT JANUS_MSVC_COMPILE_JOBS MATCHES "^[1-9][0-9]*$")
        message(FATAL_ERROR "JANUS_MSVC_COMPILE_JOBS must be empty or a positive integer")
    endif()
    add_compile_options(/W4 /permissive- /Zc:__cplusplus /utf-8 "/MP${JANUS_MSVC_COMPILE_JOBS}")
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang|AppleClang")
    add_compile_options(-Wall -Wextra -Wpedantic -Wno-unused-parameter)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        add_compile_options(-finput-charset=UTF-8 -fexec-charset=UTF-8)
    endif()
endif()
option(JANUS_ENABLE_COVERAGE "Enable LLVM source-based coverage instrumentation" OFF)
if(JANUS_ENABLE_COVERAGE)
    if(NOT MSVC AND CMAKE_CXX_COMPILER_ID MATCHES "Clang|AppleClang")
        add_compile_options(-fprofile-instr-generate -fcoverage-mapping)
        add_link_options(-fprofile-instr-generate -fcoverage-mapping)
        message(STATUS "JanusPic: LLVM source-based coverage instrumentation enabled")
    else()
        message(FATAL_ERROR "JANUS_ENABLE_COVERAGE requires Clang or AppleClang")
    endif()
endif()
if(UNIX)
    find_package(Threads REQUIRED)
endif()

# T10.3:janus 自有二进制(4 模块+20 插件+exe)Release 开 IPO/LTO(/GL+
# /LTCG,跨 TU 内联)。测试目标不开(LTCG 链接时间×170+ 目标不值,测试
# 链接的是产品 DLL 导出面,语义回归由 ctest 锁)。LTO 引发 ICE/行为异动
# 时 -DJANUS_ENABLE_LTO=OFF 一键回退(设计 T10 §2.5)。
option(JANUS_ENABLE_LTO "janus 自有二进制 Release 开 IPO/LTO" ON)
set(JANUS_LTO_RELEASE OFF)
if(JANUS_ENABLE_LTO)
    include(CheckIPOSupported)
    check_ipo_supported(RESULT _janus_ipo_ok OUTPUT _janus_ipo_msg)
    if(_janus_ipo_ok)
        set(JANUS_LTO_RELEASE ON)
        message(STATUS "JanusPic: IPO/LTO enabled for janus binaries (Release)")
    else()
        message(STATUS "JanusPic: IPO/LTO unsupported — ${_janus_ipo_msg}")
    endif()
endif()
# 统一挂点:janus_add_module/janus_add_plugin(JanusHelpers)与 app 读取。
function(janus_apply_lto target)
    if(JANUS_LTO_RELEASE)
        set_target_properties(${target} PROPERTIES
            INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
    endif()
endfunction()

list(PREPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

# ---------------------------------------------------------------------------
# Qt 6 — pinned to the local install requested by the project owner on Windows
# ---------------------------------------------------------------------------
if(WIN32 AND NOT DEFINED JANUS_QT_ROOT)
    set(JANUS_QT_ROOT "C:/Qt/6.10.1/msvc2022_64" CACHE PATH "Qt 6 install root")
endif()
if(DEFINED JANUS_QT_ROOT AND NOT JANUS_QT_ROOT STREQUAL "")
    list(PREPEND CMAKE_PREFIX_PATH "${JANUS_QT_ROOT}")
elseif(DEFINED ENV{QT_ROOT_DIR} AND NOT "$ENV{QT_ROOT_DIR}" STREQUAL "")
    set(JANUS_QT_ROOT "$ENV{QT_ROOT_DIR}" CACHE PATH "Qt 6 install root")
    list(PREPEND CMAKE_PREFIX_PATH "${JANUS_QT_ROOT}")
endif()

option(JANUS_HEADLESS_CORE_ONLY "Build core/SDK without Qt Widgets UI" ${JANUS_PLATFORM_HARMONY})
option(JANUS_PLUGINS_HEADLESS "Build pure algorithm plugin engines without QWidget UI" ${JANUS_HEADLESS_CORE_ONLY})
if(JANUS_HEADLESS_CORE_ONLY)
    set(JANUS_PLUGINS_HEADLESS ON CACHE BOOL "Build pure algorithm plugin engines without QWidget UI" FORCE)
endif()

option(JANUS_REQUIRE_EXACT_QT_PATCH "Require exact Qt 6.10.1 patch for private RHI ABI" ${WIN32})
if(JANUS_REQUIRE_EXACT_QT_PATCH)
    set(_janus_qt_min_version 6.10)
else()
    set(_janus_qt_min_version 6.4)
endif()

if(JANUS_HEADLESS_CORE_ONLY)
    if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
        find_package(Qt6 ${_janus_qt_min_version} REQUIRED COMPONENTS Core Gui Sql Test Concurrent Svg Network LinguistTools)
    else()
        find_package(Qt6 ${_janus_qt_min_version} REQUIRED COMPONENTS Core Gui Sql Concurrent Svg Network)
    endif()
else()
    find_package(Qt6 ${_janus_qt_min_version} REQUIRED COMPONENTS Core Gui Widgets Sql Test Concurrent PrintSupport Svg Network OpenGL OpenGLWidgets LinguistTools)
endif()

set(_janus_rhi_default ON)
if(Qt6_VERSION VERSION_LESS 6.7 OR JANUS_HEADLESS_CORE_ONLY)
    set(_janus_rhi_default OFF)
endif()
option(JANUS_ENABLE_QRHI_WIDGET "Enable QRhiWidget GPU residency canvas" ${_janus_rhi_default})
set(_janus_multimedia_default ON)
if(JANUS_HEADLESS_CORE_ONLY)
    set(_janus_multimedia_default OFF)
endif()
option(JANUS_ENABLE_MULTIMEDIA "Enable Qt6::Multimedia slideshow background music" ${_janus_multimedia_default})

if(JANUS_ENABLE_MULTIMEDIA AND NOT JANUS_HEADLESS_CORE_ONLY)
    if(JANUS_REQUIRE_EXACT_QT_PATCH)
        find_package(Qt6 6.10.1 EXACT REQUIRED COMPONENTS Multimedia)
    else()
        find_package(Qt6 ${Qt6_VERSION} EXACT REQUIRED COMPONENTS Multimedia)
    endif()
endif()
if(JANUS_ENABLE_QRHI_WIDGET AND NOT JANUS_HEADLESS_CORE_ONLY)
    # QRhi residency experiments are pinned to the installed Qt private ABI and stay inside janus-ui.
    if(JANUS_REQUIRE_EXACT_QT_PATCH)
        find_package(Qt6 6.10.1 EXACT REQUIRED COMPONENTS GuiPrivate)
        find_package(Qt6 6.10.1 EXACT REQUIRED COMPONENTS ShaderTools)
    else()
        find_package(Qt6 ${Qt6_VERSION} EXACT REQUIRED COMPONENTS GuiPrivate)
        find_package(Qt6 ${Qt6_VERSION} EXACT REQUIRED COMPONENTS ShaderTools)
    endif()
endif()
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
add_subdirectory(libs/imgkernel)   # T11:自研算法核静态库(OpenCV 退场)
add_subdirectory(libs/ai)          # Optional model packages; inference only in a child process.
if(NOT JANUS_HEADLESS_CORE_ONLY)
    add_subdirectory(ui-kit)
    add_subdirectory(ui)
    add_subdirectory(app)
endif()
add_subdirectory(plugins)

if(APPLE AND NOT JANUS_HEADLESS_CORE_ONLY AND JANUS_MACOSX_BUNDLE)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(_janus_deploy_qt_root "${JANUS_QT_ROOT}")
    if(NOT _janus_deploy_qt_root AND DEFINED Qt6_DIR)
        get_filename_component(_janus_qt_cmake_dir "${Qt6_DIR}" DIRECTORY)
        get_filename_component(_janus_qt_lib_dir "${_janus_qt_cmake_dir}" DIRECTORY)
        get_filename_component(_janus_deploy_qt_root "${_janus_qt_lib_dir}" DIRECTORY)
    endif()
    set(_janus_bundle_deps JanusPic JanusAiWorker)
    get_property(_janus_plugin_subdirs DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/plugins" PROPERTY SUBDIRECTORIES)
    foreach(_pdir IN LISTS _janus_plugin_subdirs)
        get_property(_ptargets DIRECTORY "${_pdir}" PROPERTY BUILDSYSTEM_TARGETS)
        foreach(_ptgt IN LISTS _ptargets)
            get_target_property(_ptype "${_ptgt}" TYPE)
            if(_ptype STREQUAL "MODULE_LIBRARY")
                list(APPEND _janus_bundle_deps "${_ptgt}")
            endif()
        endforeach()
    endforeach()
    add_custom_target(JanusPicMacBundle ALL
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/scripts/bundle-macos-app.py"
                --app-dir "$<TARGET_BUNDLE_DIR:JanusPic>"
                --runtime-dir "${JANUS_RUNTIME_OUTPUT_DIR}"
                --plugin-dir "${JANUS_PLUGIN_OUTPUT_DIR}"
                --qt-root "${_janus_deploy_qt_root}"
                --entitlements "${CMAKE_CURRENT_SOURCE_DIR}/app/resources/entitlements.plist"
                --icns "${CMAKE_CURRENT_SOURCE_DIR}/app/resources/JanusPic.icns"
        DEPENDS ${_janus_bundle_deps}
        COMMENT "Assembling, relocating, and ad-hoc signing JanusPic.app bundle"
        VERBATIM
    )
endif()

if(NOT JANUS_HEADLESS_CORE_ONLY)
    add_subdirectory(shell)
endif()
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    enable_testing()
    add_subdirectory(tests)
endif()

# A2:one application catalog covers the host, shared modules and all bundled
# plugins.  It is embedded into both the product and the translation smoke
# test, while update_translations remains available for maintainers.
if(NOT JANUS_HEADLESS_CORE_ONLY)
    set(_janus_translation_sources
        JanusPic janus-base janus-plugin-sdk janus-core janus-ui-kit janus-ui janus-ai)
    set(_janus_translation_extra_sources)
    if(NOT JANUS_PLUGINS_HEADLESS)
        if(JANUS_ENABLE_GPL_PLUGINS)
            list(APPEND _janus_translation_sources
                sorting favorites keybindings geometry resize color-adjust auto-enhance ai-matting ai-upscale ai-inpaint ai-models lens-correction
                mosaic watermark annotation frame filters redeye magnifier convert batch
                palette image-to-pdf long-image-split collage screenshot qrcode ocr)
        else()
            list(APPEND _janus_translation_sources
                sorting favorites geometry color-adjust auto-enhance ai-matting ai-upscale ai-inpaint ai-models lens-correction
                mosaic watermark annotation frame filters redeye magnifier convert batch
                palette image-to-pdf long-image-split collage screenshot qrcode ocr)
            list(APPEND _janus_translation_extra_sources
                "${CMAKE_CURRENT_SOURCE_DIR}/plugins/keybindings/src/KeybindingsDialog.cpp"
                "${CMAKE_CURRENT_SOURCE_DIR}/plugins/keybindings/src/KeybindingsPlugin.cpp"
                "${CMAKE_CURRENT_SOURCE_DIR}/plugins/keybindings/src/ShortcutUpdateDialog.cpp"
                "${CMAKE_CURRENT_SOURCE_DIR}/plugins/resize/src/EncodedArtifact.cpp"
                "${CMAKE_CURRENT_SOURCE_DIR}/plugins/resize/src/ResizeDialog.cpp"
                "${CMAKE_CURRENT_SOURCE_DIR}/plugins/resize/src/ResizeExportWorker.cpp"
                "${CMAKE_CURRENT_SOURCE_DIR}/plugins/resize/src/ResizeOperation.cpp"
                "${CMAKE_CURRENT_SOURCE_DIR}/plugins/resize/src/ResizePlugin.cpp")
        endif()
    else()
        file(GLOB_RECURSE _janus_headless_plugin_srcs CONFIGURE_DEPENDS
            "${CMAKE_CURRENT_SOURCE_DIR}/plugins/*.cpp")
        list(APPEND _janus_translation_extra_sources ${_janus_headless_plugin_srcs})
    endif()
    qt_add_translations(
        TARGETS JanusPic tTranslationManager tUiDialogs
        SOURCE_TARGETS ${_janus_translation_sources}
        SOURCES ${_janus_translation_extra_sources}
        TS_FILES "${CMAKE_CURRENT_SOURCE_DIR}/translations/januspic_en_US.ts"
        RESOURCE_PREFIX "/i18n"
        LUPDATE_TARGET janus_update_translations
        LRELEASE_TARGET release_translations_januspic
        LUPDATE_OPTIONS -no-obsolete)
elseif(TARGET tTranslationManager)
    qt_add_translations(
        TARGETS tTranslationManager
        TS_FILES "${CMAKE_CURRENT_SOURCE_DIR}/translations/januspic_en_US.ts"
        RESOURCE_PREFIX "/i18n"
        LRELEASE_TARGET release_translations_januspic)
endif()

# Validate the complete target graph after every module/plugin has been added.
# This also guards ordinary local builds and the signed release workflow.
include(JanusDependencyBoundaries)
cmake_language(DEFER CALL janus_check_dependency_boundaries)

# Note: windeployqt is wired up inside app/CMakeLists.txt because
# add_custom_command(TARGET ...) must live in the same directory the target
# was created in.
