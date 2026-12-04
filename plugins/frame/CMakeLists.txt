if(JANUS_PLUGINS_HEADLESS)
    janus_add_plugin_engine(frame-engine
        SOURCES
            src/FrameEngine.cpp
            src/FrameEngine.h
        LINKS
            Qt6::Core
            Qt6::Gui
            janus::janus-plugin-sdk
            janus::janus-core
            janus::janus-base
    )
    return()
endif()

janus_add_plugin(frame
    ID        com.janus.frame
    MANIFEST  plugin.json
    SOURCES
        src/FramePlugin.cpp
        src/FrameEngine.cpp
        src/FrameEngine.h
        src/FrameDialog.cpp
        src/FrameDialog.h
        src/FrameOperation.cpp
        src/FrameOperation.h
    LINKS
        Qt6::Core
        Qt6::Widgets
        janus::janus-plugin-sdk
        janus::janus-core
        janus::janus-ui-kit
        janus::janus-base
)
