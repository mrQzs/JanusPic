set(_public_headers
    include/janus/core/ICoreContext.h
    include/janus/core/IImageSource.h
    include/janus/core/IDocumentSession.h
    include/janus/core/IDirectoryNavigator.h
    include/janus/core/IPyramidViewer.h
    include/janus/core/RecentFiles.h
    include/janus/core/FrameCache.h
    include/janus/core/CoreContext.h
)

set(_sources
    src/CoreContext.cpp
    src/DirectoryNavigator.cpp
    src/DirectoryNavigator.h
    src/DocumentSession.cpp
    src/DocumentSession.h
    src/ImageSourceRegistry.cpp
    src/ImageSourceRegistry.h
    src/QtImageSource.cpp
    src/QtImageSource.h
    src/RecentFiles.cpp
)

janus_add_module(janus-core
    PUBLIC_HEADERS_DIR include
    SOURCES        ${_public_headers} ${_sources}
    PUBLIC_LINKS   Qt6::Core Qt6::Gui janus::janus-base janus::janus-plugin-sdk
    EXPORT_MACRO   JANUS_CORE_API
    EXPORT_HEADER  janus/core/janus_core_export.h
)

target_compile_definitions(janus-core PRIVATE JANUS_CORE_BUILD)

# OpenCV is wired up but not yet used by the skeleton. Uncomment the link below
# once an OpenCV-backed image source is added.
# if(JANUS_HAS_OPENCV)
#     target_link_libraries(janus-core PRIVATE ${OpenCV_LIBS})
# endif()
