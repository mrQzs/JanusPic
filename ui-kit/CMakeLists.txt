set(_public_headers
    include/janus/uikit/OklchColor.h
    include/janus/uikit/ThemeTokens.h
    include/janus/uikit/ThemeStyleSheet.h
    include/janus/uikit/EditToolKit.h
    include/janus/uikit/JanusSlider.h
    include/janus/uikit/IconRepository.h
    include/janus/uikit/IEditOperation.h
    include/janus/uikit/IGpuGradingPreviewService.h
    include/janus/uikit/IImageEditUiService.h
    include/janus/uikit/IDocumentChangeUiService.h
    include/janus/uikit/IThumbnailStripUiService.h
    include/janus/uikit/IHostUiService.h
    include/janus/uikit/ICanvasViewportService.h
    include/janus/uikit/PluginDialogHost.h
    include/janus/uikit/VectorAnnotationDoc.h
    include/janus/uikit/InlineAnnotationBar.h
    include/janus/uikit/PinWindow.h
    include/janus/uikit/PinWindowManager.h
    include/janus/uikit/PngClipboardExporter.h
    include/janus/uikit/ScrollCaptureController.h
    include/janus/uikit/ScreenshotPostPipeline.h
    include/janus/uikit/ScreenshotSession.h
    include/janus/uikit/DisplayScreenBridge.h
    include/janus/uikit/UiKitPlatformRegistry.h
)

set(_sources
    resources/janus_qss_assets.qrc
    src/OklchColor.cpp
    src/ThemeTokens.cpp
    src/ThemeStyleSheet.cpp
    src/JanusSlider.cpp
    src/EditToolKit.cpp
    src/IconRepository.cpp
    src/VectorAnnotationDoc.cpp
    src/InlineAnnotationBar.cpp
    src/PinWindow.cpp
    src/PinWindowManager.cpp
    src/PngClipboardExporter.cpp
    src/ScrollCaptureController.cpp
    src/ScreenshotPostPipeline.cpp
    src/ScreenshotSession.cpp
    src/ScreenshotCapture.cpp
    src/ScreenshotCapture.h
    src/UiKitPlatformBackend.h
    src/DisplayScreenBridge.cpp
    src/UiKitPlatformRegistry.cpp
)

if(WIN32)
    list(APPEND _sources
        src/platform/win/DisplayScreenBridge_win.cpp
        src/platform/win/ScreenshotCapture_win.cpp
        src/platform/win/UiElementDetector_win.cpp
        src/platform/win/UiElementDetector_win.h
        src/platform/win/WgcCaptureEngine_win.cpp
        src/platform/win/WgcCaptureEngine_win.h
    )
elseif(APPLE)
    list(APPEND _sources
        src/platform/macos/DisplayScreenBridge_mac.mm
        src/platform/macos/ScreenshotCapture_mac.mm
    )
    set_source_files_properties(src/platform/macos/ScreenshotCapture_mac.mm PROPERTIES
        COMPILE_OPTIONS "-fobjc-arc")
elseif(JANUS_PLATFORM_HARMONY)
    list(APPEND _sources
        src/platform/harmony/DisplayScreenBridge_harmony.cpp
        src/platform/harmony/ScreenshotCapture_harmony.cpp
    )
elseif(UNIX)
    list(APPEND _sources
        src/platform/linux/DisplayScreenBridge_linux.cpp
        src/platform/linux/ScreenshotCapture_linux.cpp
    )
endif()

janus_add_module(janus-ui-kit
    PUBLIC_HEADERS_DIR include
    SOURCES        ${_public_headers} ${_sources}
    PUBLIC_LINKS   Qt6::Core Qt6::Gui Qt6::Widgets janus::janus-base janus::janus-plugin-sdk janus::janus-core
    PRIVATE_LINKS  Qt6::Svg Qt6::Concurrent
    EXPORT_MACRO   JANUS_UI_KIT_API
    EXPORT_HEADER  janus/uikit/janus_uikit_export.h
)

target_compile_definitions(janus-ui-kit PRIVATE JANUS_UI_KIT_BUILD)

if(WIN32)
    target_link_libraries(janus-ui-kit PRIVATE dwmapi user32 gdi32 d3d11 dxgi ole32 oleaut32 oleacc windowsapp)
elseif(APPLE)
    target_link_libraries(janus-ui-kit PRIVATE
        "-framework AppKit"
        "-framework CoreGraphics"
        "-framework Foundation"
        "-framework CoreMedia"
        "-framework CoreVideo"
        "-framework QuartzCore"
        "-weak_framework ScreenCaptureKit")
elseif(UNIX AND NOT JANUS_PLATFORM_HARMONY)
    target_link_libraries(janus-ui-kit PRIVATE ${CMAKE_DL_LIBS})
    find_package(Qt6 ${_janus_qt_min_version} QUIET COMPONENTS DBus)
    if(TARGET Qt6::DBus)
        target_link_libraries(janus-ui-kit PRIVATE Qt6::DBus)
        target_compile_definitions(janus-ui-kit PRIVATE JANUS_HAS_QT_DBUS=1)
    endif()
endif()
