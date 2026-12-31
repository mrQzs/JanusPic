set(_public_headers
    include/janus/core/CorePlatformRegistry.h
    include/janus/core/ApngDecoder.h
    include/janus/core/ICoreContext.h
    include/janus/core/IImageSource.h
    include/janus/core/IDocumentSession.h
    include/janus/core/IDocumentPixelStorage.h
    include/janus/core/EditorSession.h
    include/janus/core/EditRecord.h
    include/janus/core/ExactImageBacking.h
    include/janus/core/ExactImageBackingStore.h
    include/janus/core/ExactImageBackingProof.h
    include/janus/core/ExactImagePyramid.h
    include/janus/core/IDirectoryNavigator.h
    include/janus/core/IPyramidViewer.h
    include/janus/core/IImagePyramid.h
    include/janus/core/ImageExportSafety.h
    include/janus/core/ImageMetadata.h
    include/janus/core/MetadataPrivacy.h
    include/janus/core/ImageAttributes.h
    include/janus/core/JxlLosslessCodec.h
    include/janus/core/LibraryIndexStore.h
    include/janus/core/IScreenshotCloudSyncProvider.h
    include/janus/core/ScreenshotLibraryStore.h
    include/janus/core/XmpSidecar.h
    include/janus/core/DisplayColor.h
    include/janus/core/DisplayColorLut3D.h
    include/janus/core/DuplicateFinder.h
    include/janus/core/ExrDisplay.h
    include/janus/core/ImageFilterSimd.h
    include/janus/core/Precision.h
    include/janus/core/QuickSaver.h
    include/janus/core/RecentFiles.h
    include/janus/core/SafeSaver.h
    include/janus/core/FrameCache.h
    include/janus/core/CoreContext.h
    include/janus/core/ScopedContextFactory.h
    include/janus/core/ArchiveBrowseSession.h
    include/janus/core/SystemThumbnailer.h
    include/janus/core/VideoThumbnailer.h
    include/janus/facade/CoreFacade.h
)

set(_sources
    src/CorePlatformBackend.h
    src/CorePlatformRegistry.cpp
    src/CodecFileAdapters.h
    src/QFileRawDatastream.h
    src/ApngDecoder.cpp
    src/CoreContext.cpp
    src/ScopedPluginContext.cpp
    src/ScopedPluginContext.h
    src/ScopedContextFactory.cpp
    src/DirectoryNavigator.cpp
    src/DirectoryNavigator.h
    src/DocumentSession.cpp
    src/DocumentSession.h
    src/ImagePyramid.cpp
    src/EditorSession.cpp
    src/EditRecord.cpp
    src/RawDevelop.cpp
    src/ExactImageBacking.cpp
    src/ExactImageBackingStore.cpp
    src/ExactImageBackingProof.cpp
    src/ExactImagePyramid.cpp
    src/EditUndoStack.cpp
    src/EditUndoStack.h
    src/ImageExportSafety.cpp
    src/ImageMetadata.cpp
    src/MetadataPrivacy.cpp
    src/ImageAttributes.cpp
    src/BinaryCodecUtils.h
    src/LibExifLoader.h
    src/PyramidSampling.h
    src/JxlLosslessCodec.cpp
    src/LibraryIndexStore.cpp
    src/ScreenshotCloudSyncCoordinator.cpp
    src/ScreenshotLibraryStore.cpp
    src/XmpSidecar.cpp
    src/ImageSourceRegistry.cpp
    src/ImageSourceRegistry.h
    src/CoreSimd.h
    src/ImageFilterSimd.cpp
    src/Precision.cpp
    src/DisplayColor.cpp
    src/DisplayColorLut3D.cpp
    src/DuplicateFinder.cpp
    src/ExrDisplay.cpp
    src/PsdImageSource.cpp
    src/PsdImageSource.h
    src/ExrImageSource.cpp
    src/ExrImageSource.h
    src/TgaImageSource.cpp
    src/TgaImageSource.h
    src/DdsImageSource.cpp
    src/DdsImageSource.h
    src/QtImageSource.cpp
    src/QtImageSource.h
    src/SvgImageSource.cpp
    src/SvgImageSource.h
    src/SystemThumbnailer.cpp
    src/VideoThumbnailer.cpp
    src/FloatNormalize.cpp
    src/FloatNormalize.h
    src/QuickSaver.cpp
    src/RecentFiles.cpp
    src/SafeSaver.cpp
    src/facade/CoreFacade.cpp
)

if(JANUS_HAS_TIFF)
    list(APPEND _sources
        src/TiffImageSource.cpp
        src/TiffImageSource.h
        src/TiffPyramid.cpp
        src/TiffPyramid.h
    )
endif()

if(JANUS_HAS_LIBRAW)
    list(APPEND _sources
        src/RawImageSource.cpp
        src/RawImageSource.h
    )
endif()

if(JANUS_HAS_LIBHEIF)
    list(APPEND _sources
        src/HeifImageSource.cpp
        src/HeifImageSource.h
    )
endif()

if(JANUS_HAS_LIBJXL)
    if(MSVC)
        # 当前随仓库分发的 libjxl 为 /MD Release 静态库；与 MSVC Debug
        # 的 /MDd、_ITERATOR_DEBUG_LEVEL=2 ABI 不兼容。多配置构建中仅在兼容
        # 的非 Debug 配置编译源，Debug 则明确降级为无 JXL 能力。
        list(APPEND _sources
            "$<$<NOT:$<CONFIG:Debug>>:${CMAKE_CURRENT_SOURCE_DIR}/src/JxlImageSource.cpp>"
            src/JxlImageSource.h
        )
    else()
        list(APPEND _sources
            src/JxlImageSource.cpp
            src/JxlImageSource.h
        )
    endif()
endif()

# F21(规划P44)片1/片2:压缩包直读纯核心抽取器 + 会话(libarchive 封装 + ZIP EOCD 零重命名快路)。
if(JANUS_HAS_LIBARCHIVE)
    list(APPEND _sources
        src/ArchiveExtractor.cpp
        src/ArchiveExtractor.h
        src/ArchiveSession.cpp
        src/ArchiveSession.h
    )
endif()

# F21 浏览器工作台 片1:导出浏览会话与 ZIP EOCD 接口(无条件编入;无三方库时走文内 stub,
# 导出面恒在,消费方免条件编译)。
list(APPEND _sources
    src/ArchiveBrowseSession.cpp
    src/ZipCentralDirectory.cpp
    src/ZipCentralDirectory.h
)

if(WIN32)
    list(APPEND _sources
        src/platform/win/WicRuntime.cpp
        src/platform/win/WicRuntime.h
        src/platform/win/WicImageSource.cpp
        src/platform/win/WicImageSource.h
        src/platform/win/DisplayColor_win.cpp
        src/platform/win/SystemThumbnailProvider_win.cpp
        src/platform/win/VideoThumbnailProvider_win.cpp
        src/platform/win/CharsetDecoder_win.cpp
        src/platform/win/CorePlatformBackend_win.cpp
    )
elseif(APPLE)
    list(APPEND _sources
        src/platform/macos/CharsetDecoder_mac.mm
        src/platform/macos/DisplayColor_mac.mm
        src/platform/macos/SystemThumbnailer_mac.mm
        src/platform/macos/VideoThumbnailer_mac.mm
        src/platform/macos/CorePlatformBackend_mac.mm
    )
elseif(JANUS_PLATFORM_HARMONY)
    list(APPEND _sources
        src/platform/harmony/CharsetDecoder_harmony.cpp
        src/platform/harmony/DisplayColor_ohos.cpp
        src/platform/harmony/CorePlatformBackend_harmony.cpp
    )
elseif(UNIX)
    list(APPEND _sources
        src/platform/linux/CharsetDecoder_linux.cpp
        src/platform/linux/DisplayColor_linux.cpp
        src/platform/linux/SystemThumbnailer_linux.cpp
        src/platform/linux/VideoThumbnailer_linux.cpp
        src/platform/linux/CorePlatformBackend_linux.cpp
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

if(MSVC)
    target_compile_options(janus-core PRIVATE "/fp:precise")
elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang|AppleClang")
    target_compile_options(janus-core PRIVATE "-ffp-contract=off")
endif()

janus_target_simd_sources(janus-core
    SSE42 src/CoreSimd_sse42.cpp
    AVX2  src/CoreSimd_avx2.cpp
    NEON  src/CoreSimd_neon.cpp
)

# F12/P37:SVG 矢量图预览。Qt6::Svg 为顶层必需组件(UI 已用),常驻无需门控。
target_link_libraries(janus-core PRIVATE Qt6::Svg Qt6::Concurrent Qt6::Sql)   # B7-T5 RAW 行并行 + B5-T1 图库 SQLite 索引

if(WIN32)
    add_custom_command(TARGET janus-core POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${JANUS_QT_ROOT}/bin/Qt6Sql$<$<CONFIG:Debug>:d>.dll"
            "$<TARGET_FILE_DIR:janus-core>"
        COMMAND ${CMAKE_COMMAND} -E make_directory
            "$<TARGET_FILE_DIR:janus-core>/sqldrivers"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${JANUS_QT_ROOT}/plugins/sqldrivers/qsqlite$<$<CONFIG:Debug>:d>.dll"
            "$<TARGET_FILE_DIR:janus-core>/sqldrivers"
        COMMENT "Deploying Qt6Sql/qsqlite runtime next to janus-core"
        VERBATIM
    )
endif()

# R1/T6:WIC 兜底源基建。Windows 系统组件(Win7+ 恒有),零部署增量、
# 双配置可用,不设 JANUS_HAS_* 门控(设计 T6 §3)。
# F27 片1:Shell 视频缩略图(IShellItemImageFactory/IPropertyStore)。
# shell32/gdi32 在 MSVC 默认库,propsys 不在——显式全列防默认库策略变化。
if(WIN32)
    target_link_libraries(janus-core PRIVATE windowscodecs ole32 shell32 gdi32 propsys mscms)
elseif(APPLE)
    find_package(Iconv REQUIRED)
    target_link_libraries(janus-core PRIVATE
        Iconv::Iconv
        "-framework Accelerate"
        "-framework CoreGraphics"
        "-framework CoreFoundation"
        "-framework AppKit"
        "-framework Foundation"
        "-framework ImageIO"
        "-framework QuickLookThumbnailing"
        "-framework AVFoundation"
        "-framework CoreMedia")
elseif(UNIX AND NOT JANUS_PLATFORM_HARMONY)
    find_package(Iconv REQUIRED)
    target_link_libraries(janus-core PRIVATE Iconv::Iconv ${CMAKE_DL_LIBS})
    find_package(Qt6 ${_janus_qt_min_version} QUIET COMPONENTS DBus)
    if(TARGET Qt6::DBus)
        target_link_libraries(janus-core PRIVATE Qt6::DBus)
        target_compile_definitions(janus-core PRIVATE JANUS_HAS_QT_DBUS=1)
    endif()
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(JANUS_FFMPEG QUIET IMPORTED_TARGET libavformat libavcodec libavutil libswscale)
        if(JANUS_FFMPEG_FOUND)
            target_link_libraries(janus-core PRIVATE PkgConfig::JANUS_FFMPEG)
            target_compile_definitions(janus-core PRIVATE JANUS_HAS_FFMPEG=1)
        endif()
    endif()
    if(JANUS_ENABLE_MULTIMEDIA AND TARGET Qt6::Multimedia)
        target_link_libraries(janus-core PRIVATE Qt6::Multimedia)
        target_compile_definitions(janus-core PRIVATE JANUS_HAS_QT_MULTIMEDIA=1)
    endif()
endif()

# svgz 限界解压需 zlib(gzip inflate;qUncompress 只认 Qt 私有 zlib 头,不可用)。
# 得到则启用 svgz,否则优雅降级为仅 svg。
if(JANUS_HAS_ZLIB)
    target_compile_definitions(janus-core PRIVATE JANUS_SVG_HAS_ZLIB=1 JANUS_HAS_ZLIB=1)
    target_link_libraries(janus-core PRIVATE janus::zlib)
    if(WIN32 AND JANUS_ZLIB_RUNTIME_DLLS)
        add_custom_command(TARGET janus-core POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    ${JANUS_ZLIB_RUNTIME_DLLS}
                    "$<TARGET_FILE_DIR:janus-core>"
            COMMENT "Copying zlib runtime DLL next to janus-core (SVG .svgz)"
            VERBATIM
        )
    endif()
endif()

# R1/T6.5:core 不再依赖 OpenCV(OpenCvImageSource 已删,兜底由
# WicImageSource 承担);T11(2026-07-10)OpenCV 已全仓退场——4 插件
# 算法点换 janus::imgkernel 自研,消费方拷贝/delay-load 机制一并删除。

if(JANUS_HAS_TIFF)
    target_compile_definitions(janus-core PRIVATE JANUS_HAS_TIFF=1)
    target_link_libraries(janus-core PRIVATE TIFF::tiff)
    if(WIN32 AND JANUS_TIFF_RUNTIME_DLLS)
        add_custom_command(TARGET janus-core POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    ${JANUS_TIFF_RUNTIME_DLLS}
                    "$<TARGET_FILE_DIR:janus-core>"
            COMMENT "Copying TIFF runtime DLLs next to janus-core"
            VERBATIM
        )
    endif()
endif()

if(JANUS_HAS_LIBRAW)
    target_compile_definitions(janus-core PRIVATE JANUS_HAS_LIBRAW=1)
    target_link_libraries(janus-core PRIVATE janus::libraw)
    if(WIN32 AND JANUS_LIBRAW_RUNTIME_DLLS)
        add_custom_command(TARGET janus-core POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    ${JANUS_LIBRAW_RUNTIME_DLLS}
                    "$<TARGET_FILE_DIR:janus-core>"
            COMMENT "Copying LibRaw runtime DLLs next to janus-core"
            VERBATIM
        )
    endif()
endif()

if(JANUS_HAS_LIBHEIF)
    target_compile_definitions(janus-core PRIVATE JANUS_HAS_LIBHEIF=1)
    target_link_libraries(janus-core PRIVATE janus::libheif)
    if(WIN32 AND JANUS_LIBHEIF_RUNTIME_DLLS)
        add_custom_command(TARGET janus-core POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    ${JANUS_LIBHEIF_RUNTIME_DLLS}
                    "$<TARGET_FILE_DIR:janus-core>"
            COMMENT "Copying libheif runtime DLLs next to janus-core"
            VERBATIM
        )
    endif()
endif()

# F20(规划P36):libjxl 五库静态编入——无运行时 DLL,无拷贝段;能力
# 与 janus-core.dll 同生死,不存在半配置状态(设计 §2.3/§6)。
if(JANUS_HAS_LIBJXL)
    if(MSVC)
        target_compile_definitions(janus-core PRIVATE
            "$<$<NOT:$<CONFIG:Debug>>:JANUS_HAS_LIBJXL=1>"
            "$<$<AND:$<BOOL:${JANUS_HAS_LIBJXL_ENC}>,$<NOT:$<CONFIG:Debug>>>:JANUS_HAS_LIBJXL_ENC=1>")
        target_link_libraries(janus-core PRIVATE
            "$<$<NOT:$<CONFIG:Debug>>:janus::libjxl>")
    else()
        target_compile_definitions(janus-core PRIVATE
            JANUS_HAS_LIBJXL=1
            "$<$<BOOL:${JANUS_HAS_LIBJXL_ENC}>:JANUS_HAS_LIBJXL_ENC=1>")
        target_link_libraries(janus-core PRIVATE janus::libjxl)
    endif()
endif()

# F21(规划P44):压缩包直读 ZIP/RAR/7z。libarchive SHARED IMPORTED,运行时
# DLL 闭包(archive+zlib1+bz2+liblzma+lz4+zstd)POST_BUILD 拷贝至 janus-core 旁
# (同 libheif/libraw 段;闭包与 zlib1 单源定案见 cmake/JanusThirdParty.cmake)。
# 片0 先接入构建;ArchiveExtractor 等核心源随片1 加入 _sources。
if(JANUS_HAS_LIBARCHIVE)
    target_compile_definitions(janus-core PRIVATE JANUS_HAS_LIBARCHIVE=1)
    target_link_libraries(janus-core PRIVATE janus::libarchive)
    if(WIN32 AND JANUS_LIBARCHIVE_RUNTIME_DLLS)
        add_custom_command(TARGET janus-core POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    ${JANUS_LIBARCHIVE_RUNTIME_DLLS}
                    "$<TARGET_FILE_DIR:janus-core>"
            COMMENT "Copying libarchive runtime DLLs next to janus-core (F21 压缩包直读)"
            VERBATIM
        )
    endif()
endif()

if(JANUS_HAS_LIBEXIF)
    target_compile_definitions(janus-core PRIVATE JANUS_HAS_LIBEXIF=1)
    target_link_libraries(janus-core PRIVATE janus::libexif)
    if(WIN32 AND JANUS_LIBEXIF_RUNTIME_DLLS)
        add_custom_command(TARGET janus-core POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    ${JANUS_LIBEXIF_RUNTIME_DLLS}
                    "$<TARGET_FILE_DIR:janus-core>"
            COMMENT "Copying libexif runtime DLLs next to janus-core"
            VERBATIM
        )
    endif()
endif()

if(MSVC)
    set(_janus_core_delayload_dlls "")
    if(JANUS_HAS_TIFF AND JANUS_TIFF_RUNTIME_DLL)
        list(APPEND _janus_core_delayload_dlls "${JANUS_TIFF_RUNTIME_DLL}")
    endif()
    if(JANUS_HAS_LIBRAW AND JANUS_LIBRAW_DLL)
        list(APPEND _janus_core_delayload_dlls "${JANUS_LIBRAW_DLL}")
    endif()
    if(JANUS_HAS_LIBHEIF AND JANUS_LIBHEIF_DLL)
        list(APPEND _janus_core_delayload_dlls "${JANUS_LIBHEIF_DLL}")
    endif()
    if(JANUS_HAS_LIBARCHIVE AND JANUS_LIBARCHIVE_DLL)
        list(APPEND _janus_core_delayload_dlls "${JANUS_LIBARCHIVE_DLL}")
    endif()
    set(_janus_core_delayload_names "")
    foreach(_dll_path IN LISTS _janus_core_delayload_dlls)
        get_filename_component(_dll_name "${_dll_path}" NAME)
        if(_dll_name)
            list(APPEND _janus_core_delayload_names "${_dll_name}")
        endif()
    endforeach()
    list(REMOVE_DUPLICATES _janus_core_delayload_names)
    if(_janus_core_delayload_names)
        target_link_libraries(janus-core PRIVATE delayimp)
        foreach(_dll_name IN LISTS _janus_core_delayload_names)
            target_link_options(janus-core PRIVATE "/DELAYLOAD:${_dll_name}")
        endforeach()
    endif()
endif()
