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
    LINKS
        Qt6::Core
        Qt6::Widgets
        janus::janus-plugin-sdk
        janus::janus-core
        janus::janus-ui
        janus::janus-base
)

# 任意角度旋转走 OpenCV(T6.5:core 已退 OpenCV,运行时 DLL 由消费方自取)。
# 经 janus::opencv 门控:Debug 配置自动禁用(仅 Release 库,混链是 UB),该功能降级不可用。
if(JANUS_HAS_OPENCV)
    target_link_libraries(geometry PRIVATE janus::opencv)
    janus_copy_opencv_runtime(geometry)
    janus_delayload_opencv(geometry MODULES core imgproc)   # T10.2:load 不拖 OpenCV
endif()

# P11 切片 4：jpegtran 随插件部署到 exe 目录（QProcess 运行时调用）。
if(WIN32 AND JANUS_HAS_JPEGTRAN)
    add_custom_command(TARGET geometry POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${JANUS_JPEGTRAN_FILES}
            "$<TARGET_FILE_DIR:geometry>/../.."
        COMMENT "Deploying jpegtran for lossless JPEG rotation"
        VERBATIM
    )
endif()
