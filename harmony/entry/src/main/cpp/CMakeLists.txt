cmake_minimum_required(VERSION 3.28)
project(janus_napi LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

get_filename_component(JANUS_REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../../.." ABSOLUTE)

set(JANUS_HEADLESS_CORE_ONLY ON CACHE BOOL "Build core/SDK without UI widgets" FORCE)
set(JANUS_PLUGINS_HEADLESS ON CACHE BOOL "Build pure algorithm plugin engines" FORCE)
set(JANUS_ENABLE_QRHI_WIDGET OFF CACHE BOOL "Disable QRhiWidget on HarmonyOS" FORCE)
set(JANUS_ENABLE_MULTIMEDIA OFF CACHE BOOL "Disable QtMultimedia on HarmonyOS" FORCE)
set(JANUS_REQUIRE_EXACT_QT_PATCH OFF CACHE BOOL "Allow non-exact Qt6 patch" FORCE)

if(NOT TARGET janus::janus-core)
    add_subdirectory("${JANUS_REPO_ROOT}" "${CMAKE_CURRENT_BINARY_DIR}/janus_core_build" EXCLUDE_FROM_ALL)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Concurrent)

add_library(janus_napi SHARED
    JanusNapiModule.cpp
    NapiCoreHost.h
    NapiCoreHost.cpp
    NapiCanvasRenderer.h
    NapiCanvasRenderer.cpp
    NapiPluginBridge.h
    NapiPluginBridge.cpp
    NapiAiBridge.h
    NapiAiBridge.cpp
)

set_target_properties(janus_napi PROPERTIES
    OUTPUT_NAME "janus_napi"
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    BUILD_RPATH "$ORIGIN"
    INSTALL_RPATH "$ORIGIN"
)

target_include_directories(janus_napi PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${JANUS_REPO_ROOT}/plugins/color-adjust/src"
    "${JANUS_REPO_ROOT}/plugins/filters/src"
    "${JANUS_REPO_ROOT}/plugins/geometry/src"
    "${JANUS_REPO_ROOT}/plugins/auto-enhance/src"
    "${JANUS_REPO_ROOT}/plugins/frame/src"
    "${JANUS_REPO_ROOT}/plugins/watermark/src"
    "${JANUS_REPO_ROOT}/plugins/mosaic/src"
    "${JANUS_REPO_ROOT}/plugins/lens-correction/src"
    "${JANUS_REPO_ROOT}/plugins/redeye/src"
    "${JANUS_REPO_ROOT}/plugins/palette/src"
    "${JANUS_REPO_ROOT}/plugins/qrcode/src"
    "${JANUS_REPO_ROOT}/plugins/matting/src"
    "${JANUS_REPO_ROOT}/plugins/ai-upscale/src"
    "${JANUS_REPO_ROOT}/plugins/ai-inpaint/src"
    "${JANUS_REPO_ROOT}/plugins/ocr/src"
)

set(_janus_napi_engines
    color-adjust-engine
    filters-engine
    geometry-engine
    auto-enhance-engine
    frame-engine
    watermark-engine
    mosaic-engine
    lens-correction-engine
    redeye-engine
    palette-engine
    qrcode-engine
    ai-matting-engine
    ai-upscale-engine
    ai-inpaint-engine
    ocr-engine
)

if(JANUS_ENABLE_GPL_PLUGINS)
    target_compile_definitions(janus_napi PRIVATE JANUS_HAS_GPL_PLUGINS=1)
    target_include_directories(janus_napi PRIVATE "${JANUS_REPO_ROOT}/plugins/resize/src")
    list(APPEND _janus_napi_engines resize-engine)
endif()

target_link_libraries(janus_napi PRIVATE
    janus::janus-core
    janus::janus-plugin-sdk
    janus::janus-base
    janus::imgkernel
    janus::ai
    Qt6::Core
    Qt6::Gui
    Qt6::Concurrent
    ${_janus_napi_engines}
)

foreach(_ndk_lib IN ITEMS ace_ndk.z ace_napi.z native_window hilog_ndk.z ohfileuri EGL GLESv3 vulkan)
    string(MAKE_C_IDENTIFIER "JANUS_NDK_${_ndk_lib}" _ndk_var)
    find_library(${_ndk_var} "${_ndk_lib}")
    if(${_ndk_var})
        target_link_libraries(janus_napi PRIVATE "${${_ndk_var}}")
    else()
        if(OHOS)
            target_link_libraries(janus_napi PRIVATE "${_ndk_lib}")
        endif()
    endif()
endforeach()
