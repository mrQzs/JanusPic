qt_add_executable(JanusPic
    src/main.cpp
    resources/JanusPic.qrc
)

# exe 图标(资源管理器/任务栏/快捷方式):多尺寸 ICO 经 .rc 编入。
# 同一 ICO 也经 qrc 供 setWindowIcon,窗口图标与 exe 图标逐帧一致。
if(WIN32)
    target_sources(JanusPic PRIVATE resources/JanusPic.rc)
endif()

set_target_properties(JanusPic PROPERTIES
    WIN32_EXECUTABLE TRUE
    OUTPUT_NAME      JanusPic
)

target_link_libraries(JanusPic PRIVATE
    Qt6::Widgets
    janus::janus-base
    janus::janus-plugin-sdk
    janus::janus-core
    janus::janus-ui
)

# The plugins/ subdir runs as a sibling of the .exe so the manager can find it
# at <exe-dir>/plugins/<plugin-id>/. JANUS_PLUGIN_OUTPUT_DIR already points to
# ${JANUS_RUNTIME_OUTPUT_DIR}/plugins.

# Deploy Qt runtime (Qt6Core.dll, plugins/imageformats, etc.) next to the .exe.
if(WIN32)
    add_custom_command(TARGET JanusPic POST_BUILD
        COMMAND "${JANUS_QT_ROOT}/bin/windeployqt.exe"
                --no-translations
                --no-system-d3d-compiler
                --no-opengl-sw
                --no-quick-import
                "$<IF:$<CONFIG:Debug>,--debug,--release>"
                "$<TARGET_FILE:JanusPic>"
        COMMENT "Deploying Qt runtime next to JanusPic.exe"
        VERBATIM
    )
endif()
