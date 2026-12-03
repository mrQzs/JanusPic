janus_add_plugin(annotation
    ID        com.janus.annotation
    MANIFEST  plugin.json
    SOURCES
        src/AnnotationPlugin.cpp
        src/AnnotationDoc.cpp
        src/AnnotationDoc.h
        src/AnnotationCanvas.cpp
        src/AnnotationCanvas.h
        src/AnnotationDialog.cpp
        src/AnnotationDialog.h
    LINKS
        Qt6::Core
        Qt6::Widgets
        janus::janus-plugin-sdk
        janus::janus-core
        janus::janus-ui-kit
        janus::janus-base
)
