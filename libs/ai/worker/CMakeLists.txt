# The native helper always builds in the Qt-only profile. ONNX Runtime is a
# separately verified runtime asset, loaded here only after the parent's GO
# handshake; neither the host nor its plug-ins link or load it.
add_executable(JanusAiWorker
    MattingWorkerMain.cpp
    OcrPostprocess.h
    WorkerQtGuiStartup.h
)
target_include_directories(JanusAiWorker PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/onnxruntime/include")
target_link_libraries(JanusAiWorker PRIVATE Qt6::Core Qt6::Gui janus::perf)
set_target_properties(JanusAiWorker PROPERTIES WIN32_EXECUTABLE FALSE)
if(APPLE)
    option(JANUS_MACOSX_BUNDLE "Build JanusPic as a macOS .app bundle" OFF)
    set_target_properties(JanusAiWorker PROPERTIES
        MACOSX_RPATH  ON
        BUILD_RPATH   "@executable_path;@executable_path/../Frameworks"
        INSTALL_RPATH "@executable_path;@executable_path/../Frameworks"
    )
    if(JANUS_MACOSX_BUNDLE)
        add_custom_command(TARGET JanusAiWorker POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${JANUS_RUNTIME_OUTPUT_DIR}/JanusPic.app/Contents/Helpers"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:JanusAiWorker>" "${JANUS_RUNTIME_OUTPUT_DIR}/JanusPic.app/Contents/Helpers/JanusAiWorker"
            VERBATIM
        )
    endif()
elseif(UNIX)
    set_target_properties(JanusAiWorker PROPERTIES
        BUILD_RPATH_USE_ORIGIN ON
        BUILD_RPATH            "$ORIGIN"
        INSTALL_RPATH          "$ORIGIN"
    )
endif()
janus_apply_lto(JanusAiWorker)

# Resolve QtGui after the initial Windows loader work has completed to avoid
# its parallel MUI initialization contention. Keep deployed Qt DLLs unchanged.
# Other toolchains/static Qt retain ordinary linking; explicit OFF is respected.
get_target_property(_worker_qtgui_type Qt6::Gui TYPE)
set(_worker_delay_qtgui_default OFF)
if(WIN32 AND MSVC AND _worker_qtgui_type STREQUAL "SHARED_LIBRARY")
    set(_worker_delay_qtgui_default ON)
endif()
option(JANUS_AI_WORKER_DELAY_QTGUI "Resolve worker QtGui imports at main entry"
    ${_worker_delay_qtgui_default})
if(JANUS_AI_WORKER_DELAY_QTGUI)
    if(NOT WIN32 OR NOT MSVC)
        message(FATAL_ERROR "JANUS_AI_WORKER_DELAY_QTGUI requires MSVC on Windows")
    endif()
    if(NOT _worker_qtgui_type STREQUAL "SHARED_LIBRARY")
        message(FATAL_ERROR "JANUS_AI_WORKER_DELAY_QTGUI requires shared QtGui")
    endif()
    target_link_libraries(JanusAiWorker PRIVATE delayimp)
    target_link_options(JanusAiWorker PRIVATE "/DELAYLOAD:$<TARGET_FILE_NAME:Qt6::Gui>")
    target_compile_definitions(JanusAiWorker PRIVATE
        JANUS_AI_DELAY_QTGUI_DLL="$<TARGET_FILE_NAME:Qt6::Gui>")
endif()
