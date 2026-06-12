janus_add_plugin(keybindings
    ID        com.janus.keybindings
    MANIFEST  plugin.json
    SOURCES
        src/KeybindingsPlugin.cpp
        src/KeybindingsStore.cpp
        src/KeybindingsStore.h
        src/KeybindingsDialog.cpp
        src/KeybindingsDialog.h
    LINKS
        Qt6::Core
        Qt6::Widgets
        janus::janus-plugin-sdk
        janus::janus-core
        janus::janus-base
)
