janus_add_plugin(screenshot
    ID        com.janus.screenshot
    MANIFEST  plugin.json
    SOURCES
        src/ScreenshotPlugin.cpp
    LINKS
        Qt6::Core
        Qt6::Concurrent
        Qt6::Gui
        Qt6::Widgets
        janus::janus-base
        janus::janus-plugin-sdk
        janus::janus-core
        janus::janus-ui-kit
        janus::imgkernel
)
