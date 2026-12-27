if(JANUS_PLUGINS_HEADLESS)
    janus_add_plugin_engine(lens-correction-engine
        SOURCES
            src/LensDatabase.cpp
            src/LensDatabase.h
            src/LensCorrection.cpp
            src/LensCorrection.h
        LINKS
            Qt6::Core
            Qt6::Concurrent
            Qt6::Gui
            janus::janus-plugin-sdk
            janus::janus-core
            janus::janus-base
    )
    file(GLOB _lensfun_xml CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/data/lensfun/*.xml")
    qt_add_resources(lens-correction-engine "lensfun_db" PREFIX "/lensfun" BASE "data/lensfun" FILES ${_lensfun_xml})
    if(TARGET janus::libraw)
        target_link_libraries(lens-correction-engine PRIVATE janus::libraw)
        target_compile_definitions(lens-correction-engine PRIVATE JANUS_LENS_HAS_LIBRAW=1)
    endif()
    return()
endif()

janus_add_plugin(lens-correction
    ID        com.janus.lens-correction
    MANIFEST  plugin.json
    SOURCES
        src/LensPlugin.cpp
        src/LensDatabase.cpp
        src/LensDatabase.h
        src/LensCorrection.cpp
        src/LensCorrection.h
        src/LensOperation.cpp
        src/LensOperation.h
        src/LensDialog.cpp
        src/LensDialog.h
    LINKS
        Qt6::Core
        Qt6::Concurrent
        Qt6::Widgets
        janus::janus-plugin-sdk
        janus::janus-core
        janus::janus-ui-kit
        janus::janus-base
)

# lensfun 镜头库(CC BY-SA 3.0)按 scripts/update-lensfun-db.py 固定的提交放在 data/lensfun,
# 打进插件资源(rcc 压缩后约 1 MB)。
file(GLOB _lensfun_xml CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/data/lensfun/*.xml")
qt_add_resources(lens-correction "lensfun_db" PREFIX "/lensfun" BASE "data/lensfun" FILES ${_lensfun_xml})

# RAW(如 CR3)的镜头信息 libexif 读不到,有 LibRaw 时只解析元数据补上。
if(TARGET janus::libraw)
    target_link_libraries(lens-correction PRIVATE janus::libraw)
    target_compile_definitions(lens-correction PRIVATE JANUS_LENS_HAS_LIBRAW=1)
    if(MSVC AND JANUS_LIBRAW_DLL)
        get_filename_component(_lens_raw_dll "${JANUS_LIBRAW_DLL}" NAME)
        if(_lens_raw_dll)
            target_link_libraries(lens-correction PRIVATE delayimp)
            target_link_options(lens-correction PRIVATE "/DELAYLOAD:${_lens_raw_dll}")
        endif()
    endif()
endif()
