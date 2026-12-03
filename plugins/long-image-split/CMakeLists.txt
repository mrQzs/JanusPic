janus_add_plugin(long-image-split
    ID        com.janus.long-image-split
    MANIFEST  plugin.json
    SOURCES
        src/LongImageSplitPlugin.cpp
        src/LongImageSplitDialog.cpp
        src/LongImageSplitDialog.h
        src/SliceEngine.cpp
        src/SliceEngine.h
    LINKS
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        janus::janus-plugin-sdk
        janus::janus-core
        janus::janus-ui-kit
        janus::janus-base
)
