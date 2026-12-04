if(JANUS_PLUGINS_HEADLESS)
    janus_add_plugin_engine(image-to-pdf-engine
        SOURCES
            src/PdfBuilder.cpp
            src/PdfBuilder.h
        LINKS
            Qt6::Core
            Qt6::Gui
            Qt6::Concurrent
            janus::janus-plugin-sdk
            janus::janus-core
            janus::janus-base
    )
    return()
endif()

janus_add_plugin(image-to-pdf
    ID        com.janus.image-to-pdf
    MANIFEST  plugin.json
    SOURCES
        src/ImageToPdfPlugin.cpp
        src/ImageToPdfDialog.cpp
        src/ImageToPdfDialog.h
        src/PdfBuilder.cpp
        src/PdfBuilder.h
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
