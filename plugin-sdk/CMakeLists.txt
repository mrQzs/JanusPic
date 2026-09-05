set(_public_headers
    include/janus/plugin/IPlugin.h
    include/janus/plugin/PluginMetadata.h
    include/janus/plugin/PluginManager.h
    include/janus/plugin/IScopedContextFactory.h
    include/janus/plugin/EventBus.h
    include/janus/plugin/CommandRegistry.h
    include/janus/plugin/IAutoEnhanceService.h
    include/janus/plugin/IFavoritesService.h
    include/janus/plugin/ThemeTypes.h
    include/janus/plugin/IThemeService.h
    include/janus/plugin/IFilterService.h
    include/janus/plugin/IFrameService.h
    include/janus/plugin/IMattingService.h
    include/janus/plugin/IResizeService.h
    include/janus/plugin/IWatermarkService.h
    include/janus/plugin/ServiceLocator.h
)

set(_sources
    src/PluginMetadata.cpp
    src/PluginManager.cpp
    src/EventBus.cpp
    src/CommandRegistry.cpp
    src/ServiceLocator.cpp
)

janus_add_module(janus-plugin-sdk
    PUBLIC_HEADERS_DIR include
    SOURCES        ${_public_headers} ${_sources}
    PUBLIC_LINKS   Qt6::Core Qt6::Gui janus::janus-base   # IResize/IAutoEnhance/IWatermark 服务头暴露 QImage/QColor/QFont
    EXPORT_MACRO   JANUS_PLUGIN_API
    EXPORT_HEADER  janus/plugin/janus_plugin_export.h
)

target_compile_definitions(janus-plugin-sdk PRIVATE JANUS_PLUGIN_BUILD)
