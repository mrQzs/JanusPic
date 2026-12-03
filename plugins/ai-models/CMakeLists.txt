janus_add_plugin(ai-models
    ID        com.janus.ai-models
    MANIFEST  plugin.json
    SOURCES
        src/AiModelsPlugin.cpp
        src/AiModelsDialog.cpp
        src/AiModelsDialog.h
        src/AiDeviceDialog.cpp
        src/AiDeviceDialog.h
        src/AiDialogParts.cpp
        src/AiDialogParts.h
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
