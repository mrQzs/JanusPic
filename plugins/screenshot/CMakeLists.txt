janus_add_plugin(screenshot
    ID        com.janus.screenshot
    MANIFEST  plugin.json
    SOURCES
        src/ScreenshotPlugin.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/ScreenshotCapture.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/ScreenshotCapture.h
    LINKS
        Qt6::Core
        Qt6::Concurrent
        Qt6::Gui
        Qt6::Widgets
        janus::janus-base
        janus::janus-plugin-sdk
        janus::janus-core
)

target_include_directories(screenshot PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)

if(WIN32)
    target_link_libraries(screenshot PRIVATE dwmapi user32)
endif()
