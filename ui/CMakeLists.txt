set(_public_headers
    include/janus/ui/IThumbnailStripUiService.h
    include/janus/ui/MainWindow.h
    include/janus/ui/ThemeService.h
)

set(_sources
    src/AerialOverlay.cpp
    src/AerialOverlay.h
    src/ImageView.cpp
    src/ImageView.h
    src/ImagePropertiesDialog.cpp
    src/ImagePropertiesDialog.h
    src/ThumbnailLoader.cpp
    src/ThumbnailLoader.h
    src/ThumbnailModel.cpp
    src/ThumbnailModel.h
    src/MemorySettingsDialog.cpp
    src/MemorySettingsDialog.h
    src/PluginManagerDialog.cpp
    src/PluginManagerDialog.h
    src/RecentHistoryDialog.cpp
    src/RecentHistoryDialog.h
    src/MainWindow.cpp
    src/ThemeService.cpp
    resources/janus_theme.qrc
)

janus_add_module(janus-ui
    PUBLIC_HEADERS_DIR include
    SOURCES        ${_public_headers} ${_sources}
    PUBLIC_LINKS   Qt6::Widgets janus::janus-core janus::janus-plugin-sdk janus::janus-base
    EXPORT_MACRO   JANUS_UI_API
    EXPORT_HEADER  janus/ui/janus_ui_export.h
)

target_compile_definitions(janus-ui PRIVATE JANUS_UI_BUILD)
