janus_add_plugin(resize
    ID        com.janus.resize
    MANIFEST  plugin.json
    SOURCES
        src/ResizePlugin.cpp
        src/ResizeEngine.cpp
        src/ResizeEngine.h
        src/ResizeDialog.cpp
        src/ResizeDialog.h
    LINKS
        Qt6::Core
        Qt6::Widgets
        janus::janus-plugin-sdk
        janus::janus-core
        janus::janus-ui
        janus::janus-base
)

# 插值核走 OpenCV（运行时 DLL 已由 janus-core 的 POST_BUILD 复制到 exe 目录）。
if(JANUS_HAS_OPENCV)
    target_compile_definitions(resize PRIVATE JANUS_HAS_OPENCV=1 CV_IGNORE_DEBUG_BUILD_GUARD)
    target_link_libraries(resize PRIVATE ${JANUS_OPENCV_LIBS})
endif()
