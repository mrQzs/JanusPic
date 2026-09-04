set(_public_headers
    include/janus/base/AutostartManager.h
    include/janus/base/CrashHandler.h
    include/janus/base/GlobalHotkeyManager.h
    include/janus/base/Logger.h
    include/janus/base/ConfigStore.h
    include/janus/base/SingleInstanceGuard.h
    include/janus/base/ThreadPoolTuning.h
    include/janus/base/TranslationManager.h
)

set(_sources
    src/AutostartManager.cpp
    src/CrashHandler.cpp
    src/GlobalHotkeyManager.cpp
    src/Logger.cpp
    src/ConfigStore.cpp
    src/SingleInstanceGuard.cpp
    src/ThreadPoolTuning.cpp
    src/TranslationManager.cpp
)

janus_add_module(janus-base
    PUBLIC_HEADERS_DIR include
    SOURCES        ${_public_headers} ${_sources}
    PUBLIC_LINKS   Qt6::Core
    PRIVATE_LINKS  Qt6::Network
    EXPORT_MACRO   JANUS_BASE_API
    EXPORT_HEADER  janus/base/janus_base_export.h
)

target_compile_definitions(janus-base PRIVATE JANUS_BASE_BUILD)

if(JANUS_HAS_BREAKPAD AND WIN32)
    target_compile_definitions(janus-base PRIVATE
        $<$<NOT:$<CONFIG:Debug>>:JANUS_HAS_BREAKPAD=1>
        $<$<NOT:$<CONFIG:Debug>>:_ALLOW_MSC_VER_MISMATCH>)
    target_link_libraries(janus-base PRIVATE
        $<$<NOT:$<CONFIG:Debug>>:janus::breakpad>)
endif()
