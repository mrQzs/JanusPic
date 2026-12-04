set(_public_headers
    include/janus/plugin/IPlugin.h
    include/janus/plugin/PluginMetadata.h
    include/janus/plugin/PluginManager.h
    include/janus/plugin/PluginMarketplace.h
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
    include/janus/plugin/PluginParamSchema.h
    include/janus/plugin/IEditOperationBase.h
)

set(_sources
    src/PluginMetadata.cpp
    src/PluginManager.cpp
    src/PluginMarketplace.cpp
    src/MarketManifest.cpp
    src/MarketManifest.h
    src/MarketIo.cpp
    src/MarketIo.h
    src/MarketSignature.cpp
    src/MarketSignature.h
    src/EventBus.cpp
    src/CommandRegistry.cpp
    src/ServiceLocator.cpp
    src/PluginParamSchema.cpp
    src/EditOperationBase.cpp
)

janus_add_module(janus-plugin-sdk
    PUBLIC_HEADERS_DIR include
    SOURCES        ${_public_headers} ${_sources}
    PUBLIC_LINKS   Qt6::Core Qt6::Gui janus::janus-base   # IResize/IAutoEnhance/IWatermark 服务头暴露 QImage/QColor/QFont
    EXPORT_MACRO   JANUS_PLUGIN_API
    EXPORT_HEADER  janus/plugin/janus_plugin_export.h
)

target_compile_definitions(janus-plugin-sdk PRIVATE JANUS_PLUGIN_BUILD)
set(JANUS_UPDATE_PUBLISHER "JanusPic" CACHE STRING "Expected official Windows signing publisher")
target_compile_definitions(janus-plugin-sdk PRIVATE
    JANUS_UPDATE_PUBLISHER="${JANUS_UPDATE_PUBLISHER}"
    JANUS_MARKET_HOST_VERSION="${PROJECT_VERSION}"
    JANUS_MARKET_BUILD_TYPE="$<CONFIG>")
target_link_libraries(janus-plugin-sdk PRIVATE Qt6::Network)
if(WIN32)
    target_link_libraries(janus-plugin-sdk PRIVATE wintrust crypt32)
endif()
