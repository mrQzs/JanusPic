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
