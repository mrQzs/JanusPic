enable_language(C)

if(JANUS_PLUGINS_HEADLESS)
    janus_add_plugin_engine(qrcode-engine
        SOURCES
            src/QrCodeEngine.cpp
            src/QrCodeEngine.h
            third_party/quirc/quirc.c
            third_party/quirc/decode.c
            third_party/quirc/identify.c
            third_party/quirc/version_db.c
            third_party/quirc/quirc.h
            third_party/quirc/quirc_internal.h
            third_party/qrcodegen/qrcodegen.cpp
            third_party/qrcodegen/qrcodegen.hpp
        LINKS
            Qt6::Core
            Qt6::Gui
            Qt6::Concurrent
            janus::janus-plugin-sdk
            janus::janus-core
            janus::janus-base
    )
    target_include_directories(qrcode-engine PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/quirc"
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/qrcodegen")
    if(MSVC)
        set_source_files_properties(
            third_party/quirc/quirc.c
            third_party/quirc/decode.c
            third_party/quirc/identify.c
            third_party/quirc/version_db.c
            PROPERTIES COMPILE_OPTIONS "/W0")
    else()
        set_source_files_properties(
            third_party/quirc/quirc.c
            third_party/quirc/decode.c
            third_party/quirc/identify.c
            third_party/quirc/version_db.c
            PROPERTIES COMPILE_OPTIONS "-w")
    endif()
    return()
endif()

janus_add_plugin(qrcode
    ID        com.janus.qrcode
    MANIFEST  plugin.json
    SOURCES
        src/QrCodePlugin.cpp
        src/QrCodeDialog.cpp
        src/QrCodeDialog.h
        src/QrCodeEngine.cpp
        src/QrCodeEngine.h
        third_party/quirc/quirc.c
        third_party/quirc/decode.c
        third_party/quirc/identify.c
        third_party/quirc/version_db.c
        third_party/quirc/quirc.h
        third_party/quirc/quirc_internal.h
        third_party/qrcodegen/qrcodegen.cpp
        third_party/qrcodegen/qrcodegen.hpp
    LINKS
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Concurrent
        janus::janus-plugin-sdk
        janus::janus-core
        janus::janus-ui-kit
        janus::janus-base
)

target_include_directories(qrcode PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/quirc"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/qrcodegen")

# The portable/installer packagers copy the plugin directory verbatim. Keep
# required third-party notices beside the DLL rather than only in the source
# tree.
add_custom_command(TARGET qrcode POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/THIRD_PARTY.md"
        "$<TARGET_FILE_DIR:qrcode>/THIRD_PARTY.md"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/quirc/LICENSE"
        "$<TARGET_FILE_DIR:qrcode>/LICENSE-quirc.md"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/qrcodegen/LICENSE"
        "$<TARGET_FILE_DIR:qrcode>/LICENSE-qrcodegen.md"
    VERBATIM)

# Keep the vendored, warning-clean C libraries isolated from the product's /W4
# policy. Their exact upstream revisions and licenses are recorded alongside
# the sources.
if(MSVC)
    set_source_files_properties(
        third_party/quirc/quirc.c
        third_party/quirc/decode.c
        third_party/quirc/identify.c
        third_party/quirc/version_db.c
        PROPERTIES COMPILE_OPTIONS "/W0")
else()
    set_source_files_properties(
        third_party/quirc/quirc.c
        third_party/quirc/decode.c
        third_party/quirc/identify.c
        third_party/quirc/version_db.c
        PROPERTIES COMPILE_OPTIONS "-w")
endif()
