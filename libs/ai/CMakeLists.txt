add_library(janus-ai STATIC
    include/janus/ai/ModelStore.h
    include/janus/ai/SuperResolution.h
    include/janus/ai/Inpainting.h
    include/janus/ai/OcrModel.h
    src/AiPlatformBackend.h
    src/ModelStore.cpp
    src/InferenceClient.cpp
    src/SuperResolutionClient.cpp
    src/InpaintingClient.cpp
    src/OcrModelClient.cpp
    src/WorkerClient.h
    src/WorkerClient.cpp
    src/WorkerProcess.h
    src/WorkerProcess.cpp
    src/WorkerProtocol.h
    src/WorkerProtocol.cpp
    model-assets.qrc
    third_party/miniz/miniz.c
    third_party/miniz/miniz_tinfl.c
    third_party/miniz/miniz_zip.c
)
if(WIN32)
    target_sources(janus-ai PRIVATE src/platform/win/AiPlatformBackend_win.cpp)
elseif(APPLE)
    target_sources(janus-ai PRIVATE src/platform/macos/AiPlatformBackend_mac.mm)
elseif(JANUS_PLATFORM_HARMONY)
    target_sources(janus-ai PRIVATE src/platform/harmony/AiPlatformBackend_harmony.cpp)
elseif(UNIX)
    target_sources(janus-ai PRIVATE src/platform/linux/AiPlatformBackend_linux.cpp)
endif()
add_library(janus::ai ALIAS janus-ai)
target_include_directories(janus-ai PUBLIC include PRIVATE third_party/miniz)
target_compile_definitions(janus-ai PRIVATE
    MINIZ_NO_DEFLATE_APIS
    MINIZ_NO_ZLIB_COMPATIBLE_NAMES)
target_link_libraries(janus-ai PUBLIC Qt6::Core Qt6::Gui PRIVATE Qt6::Network janus::janus-base)
if(WIN32)
    target_link_libraries(janus-ai PRIVATE dxgi)   # B7-T3 列出显卡
elseif(APPLE)
    target_link_libraries(janus-ai PRIVATE "-framework Metal" "-framework Foundation")
elseif(UNIX)
    target_link_libraries(janus-ai PRIVATE ${CMAKE_DL_LIBS})
endif()
set_source_files_properties(third_party/miniz/miniz.c third_party/miniz/miniz_tinfl.c
    third_party/miniz/miniz_zip.c PROPERTIES LANGUAGE CXX)
if(MSVC)
    set_source_files_properties(third_party/miniz/miniz.c third_party/miniz/miniz_tinfl.c
        third_party/miniz/miniz_zip.c PROPERTIES COMPILE_OPTIONS /W0)
else()
    set_source_files_properties(third_party/miniz/miniz.c third_party/miniz/miniz_tinfl.c
        third_party/miniz/miniz_zip.c PROPERTIES COMPILE_OPTIONS -w)
endif()
set_target_properties(janus-ai PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_subdirectory(worker)
