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
