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
    include/janus/plugin/IOcrService.h
    include/janus/plugin/IQrCodeService.h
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
if(WIN32)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(ARM64|aarch64|arm64)$")
        set(_janus_host_platform "windows-arm64")
    else()
        set(_janus_host_platform "windows-x64")
    endif()
elseif(APPLE)
    if(CMAKE_OSX_ARCHITECTURES MATCHES "arm64" AND NOT CMAKE_OSX_ARCHITECTURES MATCHES "x86_64")
        set(_janus_host_platform "darwin-arm64")
    elseif(CMAKE_OSX_ARCHITECTURES MATCHES "x86_64" AND NOT CMAKE_OSX_ARCHITECTURES MATCHES "arm64")
        set(_janus_host_platform "darwin-x64")
    elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm64|aarch64)$")
        set(_janus_host_platform "darwin-arm64")
    else()
        set(_janus_host_platform "darwin-x64")
    endif()
elseif(JANUS_PLATFORM_HARMONY)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|x64)$")
        set(_janus_host_platform "harmony-x64")
    else()
        set(_janus_host_platform "harmony-arm64")
    endif()
elseif(UNIX)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$")
        set(_janus_host_platform "linux-arm64")
    else()
        set(_janus_host_platform "linux-x64")
    endif()
else()
    set(_janus_host_platform "unknown")
endif()
set(JANUS_HOST_PLATFORM "${_janus_host_platform}" CACHE STRING "Target host platform triplet")

set(JANUS_MARKET_TRUSTED_LEAF_SHA256 "" CACHE STRING "Optional SHA-256 leaf cert pin for official market CMS")
set(JANUS_MARKET_TRUSTED_SPKI_SHA256 "" CACHE STRING "Optional SHA-256 SPKI pin for official market CMS")
set(JANUS_MARKET_TRUSTED_ROOT_PEM "" CACHE STRING "Optional trusted root PEM for official market CMS")

target_compile_definitions(janus-plugin-sdk PRIVATE
    JANUS_UPDATE_PUBLISHER="${JANUS_UPDATE_PUBLISHER}"
    JANUS_HOST_PLATFORM="${JANUS_HOST_PLATFORM}"
    JANUS_MARKET_HOST_VERSION="${PROJECT_VERSION}"
    JANUS_MARKET_BUILD_TYPE="$<CONFIG>"
    JANUS_MARKET_TRUSTED_LEAF_SHA256="${JANUS_MARKET_TRUSTED_LEAF_SHA256}"
    JANUS_MARKET_TRUSTED_SPKI_SHA256="${JANUS_MARKET_TRUSTED_SPKI_SHA256}"
    JANUS_MARKET_TRUSTED_ROOT_PEM="${JANUS_MARKET_TRUSTED_ROOT_PEM}")
target_link_libraries(janus-plugin-sdk PRIVATE Qt6::Network)
if(WIN32)
    target_link_libraries(janus-plugin-sdk PRIVATE wintrust crypt32)
else()
    set(_janus_openssl_hints "")
    if(DEFINED OPENSSL_ROOT_DIR AND NOT "${OPENSSL_ROOT_DIR}" STREQUAL "")
        list(APPEND _janus_openssl_hints "${OPENSSL_ROOT_DIR}")
    endif()
    if(DEFINED ENV{OPENSSL_ROOT_DIR} AND NOT "$ENV{OPENSSL_ROOT_DIR}" STREQUAL "")
        list(APPEND _janus_openssl_hints "$ENV{OPENSSL_ROOT_DIR}")
    endif()
    if(APPLE)
        foreach(_ssl_cand
            "$ENV{HOME}/janus-deps"
            "$ENV{HOMEBREW_PREFIX}/opt/openssl@3"
            "$ENV{HOME}/homebrew/opt/openssl@3"
            "/opt/homebrew/opt/openssl@3"
            "/usr/local/opt/openssl@3")
            if(_ssl_cand AND EXISTS "${_ssl_cand}")
                list(APPEND _janus_openssl_hints "${_ssl_cand}")
            endif()
        endforeach()
        set(_janus_prev_ssl_static "${OPENSSL_USE_STATIC_LIBS}")
        set(OPENSSL_USE_STATIC_LIBS TRUE)
    endif()
    if(_janus_openssl_hints)
        find_package(OpenSSL COMPONENTS Crypto QUIET HINTS ${_janus_openssl_hints})
    endif()
    if(NOT TARGET OpenSSL::Crypto)
        if(_janus_openssl_hints)
            set(_janus_had_prefix_path FALSE)
            if(DEFINED CMAKE_PREFIX_PATH)
                set(_janus_had_prefix_path TRUE)
                set(_janus_prev_prefix_path "${CMAKE_PREFIX_PATH}")
            endif()
            list(PREPEND CMAKE_PREFIX_PATH ${_janus_openssl_hints})
            find_package(OpenSSL COMPONENTS Crypto QUIET)
            if(_janus_had_prefix_path)
                set(CMAKE_PREFIX_PATH "${_janus_prev_prefix_path}")
            else()
                unset(CMAKE_PREFIX_PATH)
            endif()
        else()
            find_package(OpenSSL COMPONENTS Crypto QUIET)
        endif()
    endif()
    if(APPLE)
        set(OPENSSL_USE_STATIC_LIBS "${_janus_prev_ssl_static}")
    endif()
    if(TARGET OpenSSL::Crypto)
        target_link_libraries(janus-plugin-sdk PRIVATE OpenSSL::Crypto)
        target_compile_definitions(janus-plugin-sdk PRIVATE JANUS_HAS_OPENSSL=1)
        message(STATUS "JanusPic: plugin-sdk OpenSSL Crypto -> ${OPENSSL_CRYPTO_LIBRARY} (version ${OPENSSL_VERSION})")
    else()
        message(STATUS "JanusPic: plugin-sdk OpenSSL::Crypto not found — non-Windows CMS verification disabled")
    endif()
    if(APPLE)
        target_link_libraries(janus-plugin-sdk PRIVATE "-framework Security" "-framework CoreFoundation")
    endif()
endif()
