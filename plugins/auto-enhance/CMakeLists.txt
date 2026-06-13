janus_add_plugin(auto-enhance
    ID        com.janus.auto-enhance
    MANIFEST  plugin.json
    SOURCES
        src/AutoEnhancePlugin.cpp
        src/AutoEnhanceEngine.cpp
        src/AutoEnhanceEngine.h
    LINKS
        Qt6::Core
        Qt6::Widgets
        janus::janus-plugin-sdk
        janus::janus-core
        janus::janus-ui
        janus::janus-base
)

# Retinex/CLAHE 走 OpenCV（运行时 DLL 已由 janus-core 的 POST_BUILD 复制到 exe 目录）。
if(JANUS_HAS_OPENCV)
    target_compile_definitions(auto-enhance PRIVATE JANUS_HAS_OPENCV=1 CV_IGNORE_DEBUG_BUILD_GUARD)
    target_link_libraries(auto-enhance PRIVATE ${JANUS_OPENCV_LIBS})
endif()
