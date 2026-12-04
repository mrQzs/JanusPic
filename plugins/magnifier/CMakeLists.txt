if(JANUS_PLUGINS_HEADLESS)
    janus_add_plugin_engine(magnifier-engine
        SOURCES
            src/MagnifierEngine.cpp
            src/MagnifierEngine.h
        LINKS
            Qt6::Core
            Qt6::Gui
            janus::janus-plugin-sdk
            janus::janus-core
            janus::janus-base
    )
    return()
endif()

janus_add_plugin(magnifier
    ID        com.janus.magnifier
    MANIFEST  plugin.json
    SOURCES
        src/MagnifierPlugin.cpp
        src/MagnifierEngine.cpp
        src/MagnifierEngine.h
        src/MagnifierWidget.cpp
        src/MagnifierWidget.h
    LINKS
        Qt6::Core
        Qt6::Widgets
        janus::janus-plugin-sdk
        janus::janus-core
        janus::janus-ui-kit
        janus::janus-base
)
