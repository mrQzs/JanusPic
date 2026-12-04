if(JANUS_PLUGINS_HEADLESS)
    janus_add_plugin_engine(filters-engine
        SOURCES
            src/Lut3D.cpp
            src/Lut3D.h
            src/FilterPresets.cpp
            src/FilterPresets.h
        LINKS
            Qt6::Core
            Qt6::Gui
            janus::janus-plugin-sdk
            janus::janus-core
            janus::janus-base
    )
    return()
endif()

janus_add_plugin(filters
    ID        com.janus.filters
    MANIFEST  plugin.json
    SOURCES
        src/FiltersPlugin.cpp
        src/Lut3D.cpp
        src/Lut3D.h
        src/FilterPresets.cpp
        src/FilterPresets.h
        src/FilterDialog.cpp
        src/FilterDialog.h
        src/FilterOperation.cpp
        src/FilterOperation.h
    LINKS
        Qt6::Core
        Qt6::Widgets
        janus::janus-plugin-sdk
        janus::janus-core
        janus::janus-ui-kit
        janus::janus-base
)
