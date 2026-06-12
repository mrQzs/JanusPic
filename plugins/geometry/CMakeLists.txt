janus_add_plugin(geometry
    ID        com.janus.geometry
    MANIFEST  plugin.json
    SOURCES
        src/GeometryPlugin.cpp
        src/GeometryEngine.cpp
        src/GeometryEngine.h
    LINKS
        Qt6::Core
        Qt6::Widgets
        janus::janus-plugin-sdk
        janus::janus-core
        janus::janus-ui
        janus::janus-base
)

# 任意角度旋转走 OpenCV（运行时 DLL 已由 janus-core 的 POST_BUILD 复制到 exe 目录）。
if(JANUS_HAS_OPENCV)
    target_compile_definitions(geometry PRIVATE JANUS_HAS_OPENCV=1 CV_IGNORE_DEBUG_BUILD_GUARD)
    target_link_libraries(geometry PRIVATE ${JANUS_OPENCV_LIBS})
endif()
