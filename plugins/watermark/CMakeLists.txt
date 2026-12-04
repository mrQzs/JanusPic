if(JANUS_PLUGINS_HEADLESS)
    janus_add_plugin_engine(watermark-engine
        SOURCES
            src/WatermarkEngine.cpp
            src/WatermarkEngine.h
        LINKS
            Qt6::Core
            Qt6::Gui
            janus::janus-plugin-sdk
            janus::janus-core
            janus::janus-base
    )
    return()
endif()

janus_add_plugin(watermark
    ID        com.janus.watermark
    MANIFEST  plugin.json
    SOURCES
        src/WatermarkPlugin.cpp
        src/WatermarkEngine.cpp
        src/WatermarkEngine.h
        src/WatermarkDialog.cpp
        src/WatermarkDialog.h
        src/WatermarkOperation.cpp
        src/WatermarkOperation.h
    LINKS
        Qt6::Core
        Qt6::Widgets
        janus::janus-plugin-sdk
        janus::janus-core
        janus::janus-ui-kit
        janus::janus-base
)
