janus_add_plugin(redeye
    ID        com.janus.redeye
    MANIFEST  plugin.json
    SOURCES
        src/RedEyePlugin.cpp
        src/RedEyeEngine.cpp
        src/RedEyeEngine.h
    LINKS
        Qt6::Core
        Qt6::Widgets
        janus::janus-plugin-sdk
        janus::janus-core
        janus::janus-ui-kit
        janus::janus-base
)
