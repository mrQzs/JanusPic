janus_add_plugin(sample-hello
    ID        com.janus.sample-hello
    MANIFEST  plugin.json
    SOURCES   src/HelloPlugin.cpp
    LINKS
        Qt6::Core
        Qt6::Widgets
        janus::janus-plugin-sdk
        janus::janus-core
        janus::janus-base
)
