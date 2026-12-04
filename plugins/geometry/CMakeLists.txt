if(JANUS_PLUGINS_HEADLESS)
    janus_add_plugin_engine(geometry-engine
        SOURCES
            src/GeometryEngine.cpp
            src/GeometryEngine.h
            src/CropRotateModel.cpp
            src/CropRotateModel.h
            src/TurboJpegTransform.cpp
            src/TurboJpegTransform.h
        LINKS
            Qt6::Core
            Qt6::Gui
            janus::janus-plugin-sdk
            janus::janus-core
            janus::janus-base
            janus::imgkernel
    )
    if(JANUS_HAS_TURBOJPEG)
        target_compile_definitions(geometry-engine PRIVATE JANUS_HAS_TURBOJPEG=1)
        target_link_libraries(geometry-engine PRIVATE janus::turbojpeg)
    endif()
    return()
endif()

janus_add_plugin(geometry
    ID        com.janus.geometry
    MANIFEST  plugin.json
    SOURCES
        src/GeometryPlugin.cpp
        src/GeometryEngine.cpp
        src/GeometryEngine.h
        src/CropRotateModel.cpp
        src/CropRotateModel.h
        src/CropRotateDialog.cpp
        src/CropRotateDialog.h
        src/CropRotateOperation.cpp
        src/CropRotateOperation.h
        src/TurboJpegTransform.cpp
        src/TurboJpegTransform.h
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

# T11:任意角旋转核由 janus::imgkernel(自研静态库)提供,OpenCV 链接/
# DLL 拷贝/delay-load 已随换实现退场,Debug 配置任意角不再禁用。

if(JANUS_HAS_TURBOJPEG)
    target_compile_definitions(geometry PRIVATE JANUS_HAS_TURBOJPEG=1)
    target_link_libraries(geometry PRIVATE janus::turbojpeg)
endif()

# P11 切片 4：jpegtran 随插件部署到 exe 目录（QProcess 运行时调用）。
if(JANUS_HAS_JPEGTRAN)
    target_compile_definitions(geometry PRIVATE JANUS_HAS_JPEGTRAN=1)
    if(JANUS_JPEGTRAN_EXECUTABLE)
        target_compile_definitions(geometry PRIVATE
            JANUS_JPEGTRAN_EXECUTABLE="${JANUS_JPEGTRAN_EXECUTABLE}")
    endif()
endif()
if(WIN32 AND JANUS_HAS_JPEGTRAN)
    add_custom_command(TARGET geometry POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${JANUS_JPEGTRAN_FILES}
            "$<TARGET_FILE_DIR:geometry>/../.."
        COMMENT "Deploying jpegtran for lossless JPEG rotation"
        VERBATIM
    )
endif()
