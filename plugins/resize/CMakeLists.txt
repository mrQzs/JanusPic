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
        Qt6::Concurrent
        Qt6::Widgets
        janus::janus-plugin-sdk
        janus::janus-core
        janus::janus-ui
        janus::janus-base
        janus::imgkernel
)

# T11:插值核由 janus::imgkernel(自研静态库)提供,OpenCV 链接/DLL 拷贝/
# delay-load 已随换实现退场,Debug 配置不再降级。
