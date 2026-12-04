if(JANUS_PLUGINS_HEADLESS)
    janus_add_plugin_engine(mosaic-engine
        SOURCES
            src/MosaicEngine.cpp
            src/MosaicEngine.h
            src/MosaicModel.cpp
            src/MosaicModel.h
        LINKS
            Qt6::Core
            Qt6::Gui
            janus::janus-plugin-sdk
            janus::janus-core
            janus::janus-base
    )
    return()
endif()

janus_add_plugin(mosaic
    ID        com.janus.mosaic
    MANIFEST  plugin.json
    SOURCES
        src/MosaicPlugin.cpp
        src/MosaicEngine.cpp
        src/MosaicEngine.h
        src/MosaicModel.cpp
        src/MosaicModel.h
        src/MosaicDialog.cpp
        src/MosaicDialog.h
    LINKS
        Qt6::Core
        Qt6::Widgets
        janus::janus-plugin-sdk
        janus::janus-core
        janus::janus-ui-kit
        janus::janus-base
)
