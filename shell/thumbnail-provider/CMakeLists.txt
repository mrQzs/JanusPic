if(NOT WIN32)
    return()
endif()

# Explorer loads thumbnail handlers into a shell surrogate.  Keep this target
# deliberately independent from Qt and every JanusPic module: a codec/plugin
# failure must never pull the full application runtime into Explorer.
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/ThumbnailProvider.rc.in"
    "${CMAKE_CURRENT_BINARY_DIR}/ThumbnailProvider.rc"
    @ONLY)

add_library(janus-thumbnail-provider SHARED
    ThumbnailProvider.cpp
    ThumbnailProviderGuids.h
    ThumbnailProvider.def
    "${CMAKE_CURRENT_BINARY_DIR}/ThumbnailProvider.rc"
)

set_target_properties(janus-thumbnail-provider PROPERTIES
    OUTPUT_NAME "JanusPicThumbnailProvider"
    PREFIX ""
    WINDOWS_EXPORT_ALL_SYMBOLS OFF
    DEBUG_POSTFIX "d"
    AUTOMOC OFF
    AUTOUIC OFF
    AUTORCC OFF
)

target_compile_definitions(janus-thumbnail-provider PRIVATE
    UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX STRICT
)
if(MSVC)
    # A Shell COM server must not rely on the application's deployed VC
    # runtime being found by Explorer's DLL search order.
    set_property(TARGET janus-thumbnail-provider PROPERTY
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    target_compile_options(janus-thumbnail-provider PRIVATE /sdl /guard:cf)
    target_link_options(janus-thumbnail-provider PRIVATE
        /DYNAMICBASE /NXCOMPAT /HIGHENTROPYVA /guard:cf /CETCOMPAT
        /DEPENDENTLOADFLAG:0x800)
endif()
target_link_libraries(janus-thumbnail-provider PRIVATE
    windowscodecs ole32 gdi32
)

janus_apply_lto(janus-thumbnail-provider)

add_executable(tThumbnailProvider ThumbnailProviderTest.cpp)
set_target_properties(tThumbnailProvider PROPERTIES
    AUTOMOC OFF
    AUTOUIC OFF
    AUTORCC OFF
)
target_compile_definitions(tThumbnailProvider PRIVATE
    UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX STRICT
    JANUS_THUMBNAIL_PROVIDER_FILE="$<TARGET_FILE_NAME:janus-thumbnail-provider>"
)
target_link_libraries(tThumbnailProvider PRIVATE
    ole32 gdi32
)
add_dependencies(tThumbnailProvider janus-thumbnail-provider)
add_test(NAME ThumbnailProvider COMMAND tThumbnailProvider)
set_tests_properties(ThumbnailProvider PROPERTIES LABELS "Win32Only")
