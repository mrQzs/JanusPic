# The native helper always builds in the Qt-only profile. ONNX Runtime is a
# separately verified runtime asset, loaded here only after the parent's GO
# handshake; neither the host nor its plug-ins link or load it.
add_executable(JanusAiWorker
    MattingWorkerMain.cpp
)
target_include_directories(JanusAiWorker PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/onnxruntime/include")
target_link_libraries(JanusAiWorker PRIVATE Qt6::Core Qt6::Gui janus::perf)
set_target_properties(JanusAiWorker PROPERTIES WIN32_EXECUTABLE FALSE)
janus_apply_lto(JanusAiWorker)
