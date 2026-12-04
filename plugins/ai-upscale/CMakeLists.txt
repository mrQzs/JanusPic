if(JANUS_PLUGINS_HEADLESS)
    janus_add_plugin_engine(ai-upscale-engine
        SOURCES
            src/UpscaleEngine.cpp
            src/UpscaleEngine.h
        LINKS
            Qt6::Core
            Qt6::Concurrent
            Qt6::Gui
            janus::janus-plugin-sdk
            janus::janus-core
            janus::janus-base
            janus::ai
    )
    add_dependencies(ai-upscale-engine JanusAiWorker)
    return()
endif()

janus_add_plugin(ai-upscale
    ID        com.janus.ai-upscale
    MANIFEST  plugin.json
    SOURCES
        src/UpscalePlugin.cpp
        src/UpscaleDialog.cpp
        src/UpscaleDialog.h
        src/UpscaleEngine.cpp
        src/UpscaleEngine.h
        src/UpscalePrecheckDialog.cpp
        src/UpscalePrecheckDialog.h
    LINKS
        Qt6::Core
        Qt6::Concurrent
        Qt6::Widgets
        janus::janus-plugin-sdk
        janus::janus-core
        janus::janus-base
        janus::janus-ui-kit
        janus::ai
)
add_dependencies(ai-upscale JanusAiWorker)
