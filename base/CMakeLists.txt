set(_public_headers
    include/janus/base/Logger.h
    include/janus/base/ConfigStore.h
)

set(_sources
    src/Logger.cpp
    src/ConfigStore.cpp
)

janus_add_module(janus-base
    PUBLIC_HEADERS_DIR include
    SOURCES        ${_public_headers} ${_sources}
    PUBLIC_LINKS   Qt6::Core
    EXPORT_MACRO   JANUS_BASE_API
    EXPORT_HEADER  janus/base/janus_base_export.h
)

target_compile_definitions(janus-base PRIVATE JANUS_BASE_BUILD)
