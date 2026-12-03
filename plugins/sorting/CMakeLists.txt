janus_add_plugin(sorting
    ID        com.janus.sorting
    MANIFEST  plugin.json
    SOURCES   src/SortingPlugin.cpp
    LINKS
        Qt6::Core
        Qt6::Widgets
        janus::janus-plugin-sdk
        janus::janus-core
        janus::janus-ui-kit
        janus::janus-base
)
