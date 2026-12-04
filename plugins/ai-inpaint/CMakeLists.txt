if(JANUS_PLUGINS_HEADLESS)
    janus_add_plugin_engine(ai-inpaint-engine
        SOURCES
            src/InpaintMask.cpp
            src/InpaintMask.h
            src/InpaintEngine.cpp
            src/InpaintEngine.h
        LINKS Qt6::Core Qt6::Concurrent Qt6::Gui
            janus::janus-plugin-sdk janus::janus-core janus::janus-base janus::ai
    )
    add_dependencies(ai-inpaint-engine JanusAiWorker)
    return()
endif()

janus_add_plugin(ai-inpaint
    ID com.janus.ai-inpaint
    MANIFEST plugin.json
    SOURCES
        src/InpaintPlugin.cpp
        src/InpaintDialog.cpp
        src/InpaintDialog.h
        src/InpaintCanvas.cpp
        src/InpaintCanvas.h
        src/InpaintMask.cpp
        src/InpaintMask.h
        src/InpaintEngine.cpp
        src/InpaintEngine.h
    LINKS Qt6::Core Qt6::Concurrent Qt6::Widgets
        janus::janus-plugin-sdk janus::janus-core janus::janus-base janus::janus-ui-kit janus::ai
)
add_dependencies(ai-inpaint JanusAiWorker)
