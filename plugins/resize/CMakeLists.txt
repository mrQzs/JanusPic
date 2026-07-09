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

# 插值核走 OpenCV(T6.5:core 已退 OpenCV,运行时 DLL 由消费方自取)。
# 经 janus::opencv 门控:Debug 配置自动禁用(仅 Release 库,混链是 UB),降级到 Qt 插值。
if(JANUS_HAS_OPENCV)
    target_link_libraries(resize PRIVATE janus::opencv)
    janus_copy_opencv_runtime(resize)
    janus_delayload_opencv(resize MODULES core imgproc)   # T10.2:load 不拖 OpenCV
endif()
