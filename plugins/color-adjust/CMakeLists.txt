janus_add_plugin(color-adjust
    ID        com.janus.color-adjust
    MANIFEST  plugin.json
    SOURCES
        src/ColorAdjustPlugin.cpp
        src/ColorAdjustEngine.cpp
        src/ColorAdjustEngine.h
        src/CurveEditor.cpp
        src/CurveEditor.h
        src/ColorAdjustDialog.cpp
        src/ColorAdjustDialog.h
        src/ColorAdjustOperation.cpp
        src/ColorAdjustOperation.h
        src/Histogram.cpp
        src/Histogram.h
        src/HistogramWidget.cpp
        src/HistogramWidget.h
    LINKS
        Qt6::Core
        Qt6::Widgets
        janus::janus-plugin-sdk
        janus::janus-core
        janus::janus-ui-kit
        janus::janus-base
)
