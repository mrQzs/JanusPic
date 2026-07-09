set(_public_headers
    include/janus/core/ICoreContext.h
    include/janus/core/IImageSource.h
    include/janus/core/IDocumentSession.h
    include/janus/core/IDirectoryNavigator.h
    include/janus/core/IPyramidViewer.h
    include/janus/core/ImageMetadata.h
    include/janus/core/Precision.h
    include/janus/core/QuickSaver.h
    include/janus/core/RecentFiles.h
    include/janus/core/SafeSaver.h
    include/janus/core/FrameCache.h
    include/janus/core/CoreContext.h
    include/janus/core/OklchColor.h
    include/janus/core/ThemeTokens.h
    include/janus/core/ThemeStyleSheet.h
)

set(_sources
    src/CoreContext.cpp
    src/OklchColor.cpp
    src/ThemeTokens.cpp
    src/ThemeStyleSheet.cpp
    src/DirectoryNavigator.cpp
    src/DirectoryNavigator.h
    src/DocumentSession.cpp
    src/DocumentSession.h
    src/ImageMetadata.cpp
    src/ImageSourceRegistry.cpp
    src/ImageSourceRegistry.h
    src/Precision.cpp
    src/QtImageSource.cpp
    src/QtImageSource.h
    src/SvgImageSource.cpp
    src/SvgImageSource.h
    src/WicRuntime.cpp
    src/WicRuntime.h
    src/WicImageSource.cpp
    src/WicImageSource.h
    src/FloatNormalize.cpp
    src/FloatNormalize.h
    src/QuickSaver.cpp
    src/RecentFiles.cpp
    src/SafeSaver.cpp
)

if(JANUS_HAS_TIFF)
    list(APPEND _sources
        src/TiffImageSource.cpp
        src/TiffImageSource.h
    )
endif()

if(JANUS_HAS_LIBRAW)
    list(APPEND _sources
        src/RawImageSource.cpp
        src/RawImageSource.h
    )
endif()

if(JANUS_HAS_OPENCV)
    list(APPEND _sources
        src/OpenCvImageSource.cpp
        src/OpenCvImageSource.h
    )
endif()

if(JANUS_HAS_LIBHEIF)
    list(APPEND _sources
        src/HeifImageSource.cpp
        src/HeifImageSource.h
    )
endif()

janus_add_module(janus-core
    PUBLIC_HEADERS_DIR include
    SOURCES        ${_public_headers} ${_sources}
    PUBLIC_LINKS   Qt6::Core Qt6::Gui janus::janus-base janus::janus-plugin-sdk
    EXPORT_MACRO   JANUS_CORE_API
    EXPORT_HEADER  janus/core/janus_core_export.h
)

target_compile_definitions(janus-core PRIVATE JANUS_CORE_BUILD)

# F12/P37:SVG 矢量图预览。Qt6::Svg 为顶层必需组件(UI 已用),常驻无需门控。
target_link_libraries(janus-core PRIVATE Qt6::Svg)

# R1/T6:WIC 兜底源基建。Windows 系统组件(Win7+ 恒有),零部署增量、
# 双配置可用,不设 JANUS_HAS_* 门控(设计 T6 §3)。
target_link_libraries(janus-core PRIVATE windowscodecs ole32)

# svgz 限界解压需 zlib(gzip inflate;qUncompress 只认 Qt 私有 zlib 头,不可用)。
# 得到则启用 svgz,否则优雅降级为仅 svg。
if(JANUS_HAS_ZLIB)
    target_compile_definitions(janus-core PRIVATE JANUS_SVG_HAS_ZLIB=1)
    target_link_libraries(janus-core PRIVATE janus::zlib)
    add_custom_command(TARGET janus-core POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${JANUS_ZLIB_RUNTIME_DLLS}
                "$<TARGET_FILE_DIR:janus-core>"
        COMMENT "Copying zlib runtime DLL next to janus-core (SVG .svgz)"
        VERBATIM
    )
endif()

if(JANUS_HAS_OPENCV)
    # 经 janus::opencv 门控:Debug 配置自动禁用(仅 Release 库,混链是 UB)。
    target_link_libraries(janus-core PRIVATE janus::opencv)
    add_custom_command(TARGET janus-core POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${JANUS_OPENCV_RUNTIME_DLLS}
                "$<TARGET_FILE_DIR:janus-core>"
        COMMENT "Copying OpenCV runtime DLLs next to janus-core"
        VERBATIM
    )
endif()

if(JANUS_HAS_TIFF)
    target_compile_definitions(janus-core PRIVATE JANUS_HAS_TIFF=1)
    target_link_libraries(janus-core PRIVATE TIFF::tiff)
    add_custom_command(TARGET janus-core POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${JANUS_TIFF_RUNTIME_DLLS}
                "$<TARGET_FILE_DIR:janus-core>"
        COMMENT "Copying TIFF runtime DLLs next to janus-core"
        VERBATIM
    )
endif()

if(JANUS_HAS_LIBRAW)
    target_compile_definitions(janus-core PRIVATE JANUS_HAS_LIBRAW=1)
    target_link_libraries(janus-core PRIVATE janus::libraw)
    add_custom_command(TARGET janus-core POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${JANUS_LIBRAW_RUNTIME_DLLS}
                "$<TARGET_FILE_DIR:janus-core>"
        COMMENT "Copying LibRaw runtime DLLs next to janus-core"
        VERBATIM
    )
endif()

if(JANUS_HAS_LIBHEIF)
    target_compile_definitions(janus-core PRIVATE JANUS_HAS_LIBHEIF=1)
    target_link_libraries(janus-core PRIVATE janus::libheif)
    add_custom_command(TARGET janus-core POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${JANUS_LIBHEIF_RUNTIME_DLLS}
                "$<TARGET_FILE_DIR:janus-core>"
        COMMENT "Copying libheif runtime DLLs next to janus-core"
        VERBATIM
    )
endif()

if(JANUS_HAS_LIBEXIF)
    target_compile_definitions(janus-core PRIVATE JANUS_HAS_LIBEXIF=1)
    target_link_libraries(janus-core PRIVATE janus::libexif)
    add_custom_command(TARGET janus-core POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${JANUS_LIBEXIF_RUNTIME_DLLS}
                "$<TARGET_FILE_DIR:janus-core>"
        COMMENT "Copying libexif runtime DLLs next to janus-core"
        VERBATIM
    )
endif()
