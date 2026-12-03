set(_public_headers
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
    include/janus/base/TempSessionCleanup.h
    include/janus/base/ThreadPoolTuning.h
    include/janus/base/TranslationManager.h
    include/janus/base/Win32ComScope.h
    include/janus/base/WinRtApartmentScope.h
)

set(_sources
    src/PerfTrace.cpp
    src/AutostartManager.cpp
    src/ByteSizeFormat.cpp
    src/CrashHandler.cpp
    src/GlobalHotkeyManager.cpp
    src/Logger.cpp
    src/ConfigStore.cpp
    src/NetworkProxyPolicy.cpp
    src/SingleInstanceGuard.cpp
    src/TempSessionCleanup.cpp
    src/ThreadPoolTuning.cpp
    src/TranslationManager.cpp
    src/Win32ComScope.cpp
)

# One QtCore-only implementation, shared by the host facade and standalone
# helpers. Host DLLs use janus-base, never their own static session state.
add_library(janus-perf-core STATIC
    src/PerfTraceBatch.h
    src/PerfTraceCore.h src/PerfTraceCore.cpp
    src/PerfProcessSampler.h src/PerfProcessSampler.cpp
    src/PerfTraceExport.h src/PerfTraceExport.cpp
)
target_include_directories(janus-perf-core PRIVATE include)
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
endif()

if(JANUS_HAS_BREAKPAD AND WIN32)
    target_compile_definitions(janus-base PRIVATE
        $<$<NOT:$<CONFIG:Debug>>:JANUS_HAS_BREAKPAD=1>
        $<$<NOT:$<CONFIG:Debug>>:_ALLOW_MSC_VER_MISMATCH>)
    target_link_libraries(janus-base PRIVATE
        $<$<NOT:$<CONFIG:Debug>>:janus::breakpad>)
endif()
