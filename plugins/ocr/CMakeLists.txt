if(WIN32)
    set(_janus_ocr_backend_src src/platform/win/OcrEngine_win.cpp)
elseif(APPLE)
    set(_janus_ocr_backend_src src/platform/macos/OcrEngine_mac.mm)
elseif(JANUS_PLATFORM_HARMONY)
    set(_janus_ocr_backend_src src/platform/harmony/OcrEngine_ohos.cpp)
else()
    set(_janus_ocr_backend_src src/platform/linux/OcrEngine_linux.cpp)
endif()

if(JANUS_PLUGINS_HEADLESS)
    janus_add_plugin_engine(ocr-engine
        SOURCES
            src/OcrEngine.cpp
            src/OcrEngine.h
            src/OcrEngineBackend.h
            ${_janus_ocr_backend_src}
            src/TableOcrClient.cpp
            src/TableOcrClient.h
        LINKS
            Qt6::Core
            Qt6::Gui
            Qt6::Concurrent
            Qt6::Network
            janus::janus-plugin-sdk
            janus::janus-core
            janus::janus-base
            janus::ai
    )
    if(WIN32)
        target_link_libraries(ocr-engine PRIVATE windowsapp)
    elseif(APPLE)
        target_link_libraries(ocr-engine PRIVATE
            "-framework Vision"
            "-framework CoreGraphics"
            "-framework CoreFoundation"
            "-framework Foundation")
    endif()
    return()
endif()

janus_add_plugin(ocr
    ID        com.janus.ocr
    MANIFEST  plugin.json
    SOURCES
        src/OcrPlugin.cpp
        src/OcrDialog.cpp
        src/OcrDialog.h
        src/OcrSelectDialog.cpp
        src/OcrSelectDialog.h
        src/OcrEngine.cpp
        src/OcrEngine.h
        src/OcrEngineBackend.h
        ${_janus_ocr_backend_src}
        src/TableOcrClient.cpp
        src/TableOcrClient.h
        src/TableOcrDialog.cpp
        src/TableOcrDialog.h
    LINKS
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Concurrent
        Qt6::Network
        janus::janus-plugin-sdk
        janus::janus-core
        janus::janus-ui-kit
        janus::janus-base
        janus::ai
)

if(WIN32)
    target_link_libraries(ocr PRIVATE windowsapp)
elseif(APPLE)
    target_link_libraries(ocr PRIVATE
        "-framework Vision"
        "-framework CoreGraphics"
        "-framework CoreFoundation"
        "-framework Foundation")
endif()
