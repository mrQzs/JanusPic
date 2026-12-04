if(JANUS_PLUGINS_HEADLESS)
    janus_add_plugin_engine(collage-engine
        SOURCES
            src/CollageEngine.cpp
            src/CollageEngine.h
        LINKS
            Qt6::Core
            Qt6::Concurrent
            Qt6::Gui
            janus::janus-plugin-sdk
            janus::janus-core
            janus::janus-base
    )
    return()
endif()

janus_add_plugin(collage
    ID        com.janus.collage
    MANIFEST  plugin.json
    SOURCES
        src/CollagePlugin.cpp
        src/CollageDialog.cpp
        src/CollageDialog.h
        src/CollageEngine.cpp
        src/CollageEngine.h
    LINKS
        Qt6::Core
        Qt6::Concurrent
        Qt6::Gui
        Qt6::Widgets
        janus::janus-plugin-sdk
        janus::janus-core
        janus::janus-ui-kit
        janus::janus-base
)
