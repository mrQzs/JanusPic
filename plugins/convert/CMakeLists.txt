if(JANUS_PLUGINS_HEADLESS)
    janus_add_plugin_engine(convert-engine
        SOURCES
            src/ConvertEngine.cpp
            src/ConvertEngine.h
        LINKS
            Qt6::Core
            Qt6::Concurrent
            Qt6::Gui
            janus::janus-plugin-sdk
            janus::janus-core
            janus::janus-base
    )
    if(TARGET janus::libraw)
        target_link_libraries(convert-engine PRIVATE janus::libraw)
        target_compile_definitions(convert-engine PRIVATE JANUS_CONVERT_HAS_LIBRAW=1)
    endif()
    return()
endif()

janus_add_plugin(convert
    ID        com.janus.convert
    MANIFEST  plugin.json
    SOURCES
        src/ConvertPlugin.cpp
        src/ConvertEngine.cpp
        src/ConvertEngine.h
        src/ConvertDialog.cpp
        src/ConvertDialog.h
    LINKS
        Qt6::Core
        Qt6::Concurrent
        Qt6::Widgets
        janus::janus-plugin-sdk
        janus::janus-core
        janus::janus-ui-kit
        janus::janus-base
)

# RAW 全尺寸解码经 LibRaw（与内核 RawImageSource 同库；DLL 已随内核复制）。
# 无 LibRaw 的环境降级为用当前显示图冲洗。
if(TARGET janus::libraw)
    target_link_libraries(convert PRIVATE janus::libraw)
    target_compile_definitions(convert PRIVATE JANUS_CONVERT_HAS_LIBRAW=1)
endif()
