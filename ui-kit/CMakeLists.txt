set(_public_headers
    include/janus/uikit/OklchColor.h
    include/janus/uikit/ThemeTokens.h
    include/janus/uikit/ThemeStyleSheet.h
    include/janus/uikit/EditToolKit.h
    include/janus/uikit/JanusSlider.h
    include/janus/uikit/IconRepository.h
    include/janus/uikit/IEditOperation.h
    include/janus/uikit/IImageEditUiService.h
    include/janus/uikit/IDocumentChangeUiService.h
    include/janus/uikit/IThumbnailStripUiService.h
    include/janus/uikit/IHostUiService.h
    include/janus/uikit/ICanvasViewportService.h
    include/janus/uikit/PluginDialogHost.h
    include/janus/uikit/ScreenshotSession.h
)

set(_sources
    resources/janus_qss_assets.qrc
    src/OklchColor.cpp
    src/ThemeTokens.cpp
    src/ThemeStyleSheet.cpp
    src/JanusSlider.cpp
    src/EditToolKit.cpp
    src/IconRepository.cpp
    src/ScreenshotSession.cpp
    src/ScreenshotCapture.cpp
    src/ScreenshotCapture.h
)

janus_add_module(janus-ui-kit
    PUBLIC_HEADERS_DIR include
    SOURCES        ${_public_headers} ${_sources}
    PUBLIC_LINKS   Qt6::Core Qt6::Gui Qt6::Widgets janus::janus-base janus::janus-plugin-sdk janus::janus-core
    PRIVATE_LINKS  Qt6::Svg
    EXPORT_MACRO   JANUS_UI_KIT_API
    EXPORT_HEADER  janus/uikit/janus_uikit_export.h
)

target_compile_definitions(janus-ui-kit PRIVATE JANUS_UI_KIT_BUILD)

if(WIN32)
    target_link_libraries(janus-ui-kit PRIVATE dwmapi user32)
endif()
