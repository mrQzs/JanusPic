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
        janus::janus-ui
        janus::janus-base
)

# K-Means 主色聚类走 OpenCV(运行时 DLL 已由 janus-core POST_BUILD 复制到 exe 目录)。
# 经 janus::opencv 门控:Debug 配置自动禁用,降级到直方图取主色。
if(JANUS_HAS_OPENCV)
    target_link_libraries(palette PRIVATE janus::opencv)
endif()
