if(JANUS_PLUGINS_HEADLESS)
    janus_add_plugin_engine(resize-engine
        SOURCES
            src/ResizeEngine.cpp
            src/ResizeEngine.h
            src/EncodedArtifact.cpp
            src/EncodedArtifact.h
            src/ResizeExportWorker.cpp
            src/ResizeExportWorker.h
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

janus_add_plugin(resize
    ID        com.janus.resize
    MANIFEST  plugin.json
    SOURCES
        src/ResizePlugin.cpp
        src/ResizeEngine.cpp
        src/ResizeEngine.h
        src/ResizeDialog.cpp
        src/ResizeDialog.h
        src/ResizeOperation.cpp
        src/ResizeOperation.h
        src/EncodedArtifact.cpp
        src/EncodedArtifact.h
        src/ResizeExportWorker.cpp
        src/ResizeExportWorker.h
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

# T11:插值核由 janus::imgkernel(自研静态库)提供,OpenCV 链接/DLL 拷贝/
# delay-load 已随换实现退场,Debug 配置不再降级。

# Standalone .jplug packages collect this directory too, so the GPL notices
# must travel with the plugin as well as with the full portable application.
set(_resize_notices
    "${PROJECT_SOURCE_DIR}/licenses/snow-apps/GPL-3.0-or-later.txt"
    "${PROJECT_SOURCE_DIR}/licenses/snow-apps/snow_image_viewer-COPYRIGHT.txt"
    "${PROJECT_SOURCE_DIR}/licenses/snow-apps/snow_shot-COPYRIGHT.txt"
    "${PROJECT_SOURCE_DIR}/licenses/snow-apps/NOTICE.md")
set_property(TARGET resize APPEND PROPERTY LINK_DEPENDS
    ${_resize_notices} "${PROJECT_SOURCE_DIR}/LICENSE" "${PROJECT_SOURCE_DIR}/LICENSING.md")
add_custom_command(TARGET resize POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:resize>/licenses/snow-apps"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_resize_notices}
        "$<TARGET_FILE_DIR:resize>/licenses/snow-apps"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${PROJECT_SOURCE_DIR}/LICENSE"
        "$<TARGET_FILE_DIR:resize>/licenses/Apache-2.0.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${PROJECT_SOURCE_DIR}/LICENSING.md"
        "$<TARGET_FILE_DIR:resize>/LICENSING.md"
    VERBATIM)
