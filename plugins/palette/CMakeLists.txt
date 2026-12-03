janus_add_plugin(palette
    ID        com.janus.palette
    MANIFEST  plugin.json
    SOURCES
        src/PalettePlugin.cpp
        src/PaletteDialog.cpp
        src/PaletteDialog.h
        src/PaletteEngine.cpp
        src/PaletteEngine.h
    LINKS
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        janus::janus-plugin-sdk
        janus::janus-core
        janus::janus-ui-kit
        janus::janus-base
        janus::imgkernel
)

# T11:K-Means++ 由 janus::imgkernel(自研静态库)提供,OpenCV 链接/
# DLL 拷贝/delay-load 已随换实现退场,Debug 不再降级直方图。
