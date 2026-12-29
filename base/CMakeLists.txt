set(_public_headers
    include/janus/spi/SpiTypes.h
    include/janus/spi/CorePlatformSpi.h
    include/janus/spi/InfraPlatformSpi.h
    include/janus/spi/UiShellPlatformSpi.h
    include/janus/base/BasePlatformRegistry.h
    include/janus/base/PathSemantics.h
    include/janus/base/PerfTrace.h
    include/janus/base/AutostartManager.h
    include/janus/base/ByteSizeFormat.h
    include/janus/base/CrashHandler.h
    include/janus/base/FutureResult.h
    include/janus/base/GlobalHotkeyManager.h
    include/janus/base/Logger.h
    include/janus/base/ConfigStore.h
    include/janus/base/NetworkProxyPolicy.h
    include/janus/base/SingleInstanceGuard.h
    include/janus/base/SimdDispatch.h
    include/janus/base/ParallelStrips.h
    include/janus/base/TempSessionCleanup.h
    include/janus/base/ThreadPoolTuning.h
    include/janus/base/TranslationManager.h
)

set(_sources
    src/BasePlatformHooks.h
    src/BasePlatformRegistry.cpp
    src/PathSemantics.cpp
    src/PerfTrace.cpp
    src/AutostartManager.cpp
    src/ByteSizeFormat.cpp
    src/CrashHandler.cpp
    src/GlobalHotkeyManager.cpp
    src/Logger.cpp
    src/ConfigStore.cpp
    src/NetworkProxyPolicy.cpp
    src/SingleInstanceGuard.cpp
    src/SimdDispatch.cpp
    src/ParallelStrips.cpp
    src/TempSessionCleanup.cpp
    src/ThreadPoolTuning.cpp
    src/TranslationManager.cpp
)

set(_perf_core_sources
    src/PerfTraceBatch.h
    src/PerfTraceCore.h src/PerfTraceCore.cpp
    src/PerfProcessSampler.h
    src/PerfTraceExport.h src/PerfTraceExport.cpp
)

if(WIN32)
    list(APPEND _perf_core_sources src/platform/win/PerfProcessSampler_win.cpp)
    list(APPEND _sources
        src/platform/win/AutostartManager_win.cpp
        src/platform/win/GlobalHotkeyManager_win.cpp
        src/platform/win/CrashReporter_win.cpp
        src/platform/win/FileOps_win.cpp
        src/platform/win/PathCasePolicy_win.cpp
        src/platform/win/BasePlatformBackend_win.cpp
        src/platform/win/Win32ComScope.h
        src/platform/win/Win32ComScope.cpp
        src/platform/win/WinRtApartmentScope.h
    )
elseif(APPLE)
    list(APPEND _perf_core_sources src/platform/macos/PerfProcessSampler_mac.mm)
    list(APPEND _sources
        src/platform/macos/AutostartManager_mac.mm
        src/platform/macos/GlobalHotkeyManager_mac.mm
        src/platform/macos/CrashReporter_mac.mm
        src/platform/macos/FileOps_mac.mm
        src/platform/macos/PathCasePolicy_mac.mm
        src/platform/macos/BasePlatformBackend_mac.mm
    )
elseif(JANUS_PLATFORM_HARMONY)
    list(APPEND _perf_core_sources src/platform/harmony/PerfProcessSampler_harmony.cpp)
    list(APPEND _sources
        src/platform/harmony/AutostartManager_harmony.cpp
        src/platform/harmony/GlobalHotkeyManager_harmony.cpp
        src/platform/harmony/CrashReporter_harmony.cpp
        src/platform/harmony/FileOps_harmony.cpp
        src/platform/harmony/PathCasePolicy_harmony.cpp
        src/platform/harmony/BasePlatformBackend_harmony.cpp
    )
elseif(UNIX)
    list(APPEND _perf_core_sources src/platform/linux/PerfProcessSampler_linux.cpp)
    list(APPEND _sources
        src/platform/linux/AutostartManager_linux.cpp
        src/platform/linux/GlobalHotkeyManager_linux.cpp
        src/platform/linux/CrashReporter_linux.cpp
        src/platform/linux/FileOps_linux.cpp
        src/platform/linux/PathCasePolicy_linux.cpp
        src/platform/linux/BasePlatformBackend_linux.cpp
    )
endif()

# One QtCore-only implementation, shared by the host facade and standalone
# helpers. Host DLLs use janus-base, never their own static session state.
add_library(janus-perf-core STATIC ${_perf_core_sources})
target_include_directories(janus-perf-core PRIVATE include src)
target_compile_definitions(janus-perf-core PRIVATE JANUS_PERF_STATIC)
target_link_libraries(janus-perf-core PUBLIC Qt6::Core)
set_target_properties(janus-perf-core PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(WIN32)
    target_link_libraries(janus-perf-core PRIVATE psapi)
endif()

add_library(janus-perf STATIC src/PerfTrace.cpp include/janus/base/PerfTrace.h)
add_library(janus::perf ALIAS janus-perf)
target_include_directories(janus-perf PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_definitions(janus-perf PUBLIC JANUS_PERF_STATIC)
target_link_libraries(janus-perf PUBLIC Qt6::Core PRIVATE janus-perf-core)
set_target_properties(janus-perf PROPERTIES POSITION_INDEPENDENT_CODE ON)

janus_add_module(janus-base
    PUBLIC_HEADERS_DIR include
    SOURCES        ${_public_headers} ${_sources}
    PUBLIC_LINKS   Qt6::Core
    PRIVATE_LINKS  Qt6::Network janus-perf-core
    EXPORT_MACRO   JANUS_BASE_API
    EXPORT_HEADER  janus/base/janus_base_export.h
)

target_compile_definitions(janus-base PRIVATE JANUS_BASE_BUILD)

if(WIN32)
    target_link_libraries(janus-base PRIVATE ole32)
elseif(APPLE)
    target_link_libraries(janus-base PRIVATE "-framework Foundation" "-framework Carbon")
elseif(JANUS_PLATFORM_HARMONY)
    find_library(JANUS_OHOS_HILOG_LIB hilog_ndk.z)
    if(JANUS_OHOS_HILOG_LIB)
        target_link_libraries(janus-base PRIVATE "${JANUS_OHOS_HILOG_LIB}")
    endif()
elseif(UNIX AND NOT JANUS_PLATFORM_HARMONY)
    target_link_libraries(janus-base PRIVATE ${CMAKE_DL_LIBS})
    find_package(Qt6 ${_janus_qt_min_version} QUIET COMPONENTS DBus)
    if(TARGET Qt6::DBus)
        target_link_libraries(janus-base PRIVATE Qt6::DBus)
        target_compile_definitions(janus-base PRIVATE JANUS_HAS_QT_DBUS=1)
    endif()
endif()

if(JANUS_HAS_BREAKPAD AND WIN32)
    target_compile_definitions(janus-base PRIVATE
        $<$<NOT:$<CONFIG:Debug>>:JANUS_HAS_BREAKPAD=1>
        $<$<NOT:$<CONFIG:Debug>>:_ALLOW_MSC_VER_MISMATCH>)
    target_link_libraries(janus-base PRIVATE
        $<$<NOT:$<CONFIG:Debug>>:janus::breakpad>)
endif()
