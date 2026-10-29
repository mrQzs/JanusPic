janus_add_plugin(batch
    ID        com.janus.batch
    MANIFEST  plugin.json
    SOURCES
        src/BatchPlugin.cpp
        src/BatchEngine.cpp
        src/BatchEngine.h
        src/BatchDialog.cpp
        src/BatchDialog.h
        src/FolderWatch.cpp
        src/FolderWatch.h
    LINKS
        Qt6::Core
        Qt6::Concurrent
        Qt6::Widgets
        janus::janus-plugin-sdk
        janus::janus-core
        janus::janus-base
        janus::janus-ui
)
