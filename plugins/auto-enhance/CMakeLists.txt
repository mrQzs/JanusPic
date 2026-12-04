if(JANUS_PLUGINS_HEADLESS)
    janus_add_plugin_engine(auto-enhance-engine
        SOURCES
            src/AutoEnhanceEngine.cpp
            src/AutoEnhanceEngine.h
        LINKS
            Qt6::Core
            Qt6::Concurrent
            Qt6::Gui
            janus::janus-plugin-sdk
            janus::janus-core
            janus::janus-base
            janus::imgkernel
    )
    return()
endif()

janus_add_plugin(auto-enhance
    ID        com.janus.auto-enhance
    MANIFEST  plugin.json
    SOURCES
        src/AutoEnhancePlugin.cpp
        src/AutoEnhanceEngine.cpp
        src/AutoEnhanceEngine.h
    LINKS
        Qt6::Core
        Qt6::Concurrent
        Qt6::Widgets
        janus::janus-plugin-sdk
        janus::janus-core
        janus::janus-ui-kit
        janus::janus-base
        janus::imgkernel
)

# T11:CLAHE/SSR 由 janus::imgkernel(自研静态库)提供,OpenCV 链接/
# DLL 拷贝/delay-load 已随换实现退场,Debug 三策略全可用。
