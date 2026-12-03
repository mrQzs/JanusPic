if(NOT WIN32)
    message(STATUS "JanusPic: offline OCR plugin disabled (Windows.Media.Ocr required)")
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
        windowsapp
)
