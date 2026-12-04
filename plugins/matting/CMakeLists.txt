if(JANUS_PLUGINS_HEADLESS)
    janus_add_plugin_engine(ai-matting-engine
        SOURCES
            src/MattingEngine.cpp
            src/MattingEngine.h
            src/MattingModelEngine.cpp
            src/MattingModelEngine.h
        LINKS
            Qt6::Core
            Qt6::Concurrent
            Qt6::Gui
            janus::janus-plugin-sdk
            janus::janus-core
            janus::janus-base
            janus::ai
    )
    add_dependencies(ai-matting-engine JanusAiWorker)
    return()
endif()

janus_add_plugin(ai-matting
    ID        com.janus.ai-matting
    MANIFEST  plugin.json
    SOURCES
        src/MattingPlugin.cpp
        src/MattingDialog.cpp
        src/MattingDialog.h
        src/MattingEngine.cpp
        src/MattingEngine.h
        src/MattingModelEngine.cpp
        src/MattingModelEngine.h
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
add_dependencies(ai-matting JanusAiWorker)
