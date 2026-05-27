# Qt Test 单元测试。测试 exe 输出到 bin/<config>，与 windeployqt 部署的 Qt DLL
# 及 janus-*.dll 同目录，故全量构建后可直接 ctest。
add_executable(tDirectoryNavigator DirectoryNavigatorTest.cpp)
target_link_libraries(tDirectoryNavigator PRIVATE
    janus::janus-core janus::janus-base Qt6::Test)
add_test(NAME DirectoryNavigator COMMAND tDirectoryNavigator)

add_executable(tRecentFiles RecentFilesTest.cpp)
target_link_libraries(tRecentFiles PRIVATE
    janus::janus-core janus::janus-base Qt6::Test)
add_test(NAME RecentFiles COMMAND tRecentFiles)

add_executable(tCrashHandler CrashHandlerTest.cpp)
target_link_libraries(tCrashHandler PRIVATE janus::janus-base Qt6::Test)
add_test(NAME CrashHandler COMMAND tCrashHandler)

add_executable(tFrameCache FrameCacheTest.cpp)
target_link_libraries(tFrameCache PRIVATE janus::janus-core janus::janus-base Qt6::Test)
add_test(NAME FrameCache COMMAND tFrameCache)

add_executable(tDocumentSession DocumentSessionTest.cpp)
target_link_libraries(tDocumentSession PRIVATE janus::janus-core janus::janus-base Qt6::Test)
add_test(NAME DocumentSession COMMAND tDocumentSession)

if(JANUS_HAS_TIFF)
    add_executable(tTiffImageSource TiffImageSourceTest.cpp)
    target_link_libraries(tTiffImageSource PRIVATE janus::janus-core janus::janus-base TIFF::tiff Qt6::Test)
    add_test(NAME TiffImageSource COMMAND tTiffImageSource)
endif()

if(JANUS_HAS_LIBRAW)
    add_executable(tRawImageSource RawImageSourceTest.cpp)
    target_link_libraries(tRawImageSource PRIVATE janus::janus-core janus::janus-base Qt6::Test)
    add_test(NAME RawImageSource COMMAND tRawImageSource)
endif()

if(JANUS_HAS_OPENCV)
    add_executable(tOpenCvImageSource OpenCvImageSourceTest.cpp)
    target_link_libraries(tOpenCvImageSource PRIVATE janus::janus-core janus::janus-base Qt6::Test)
    add_test(NAME OpenCvImageSource COMMAND tOpenCvImageSource)
endif()

# 端到端：真实 MainWindow，回归“缩略图条重置后必须重排并显示”。
add_executable(tMainWindowThumb MainWindowThumbTest.cpp)
target_link_libraries(tMainWindowThumb PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowThumb COMMAND tMainWindowThumb)

add_executable(tMainWindowSession MainWindowSessionTest.cpp)
target_link_libraries(tMainWindowSession PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowSession COMMAND tMainWindowSession)

# AerialOverlay 是 ui/src 私有类，单测直接编译其源文件，避免对外暴露。
add_executable(tAerialOverlay
    AerialOverlayTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.h
)
target_include_directories(tAerialOverlay PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tAerialOverlay PRIVATE Qt6::Widgets Qt6::Test)
add_test(NAME AerialOverlay COMMAND tAerialOverlay)

# 端到端：MainWindow + ImageView 真实路径，回归浮层显隐 / 点击中心化 / 切换 / 持久化。
add_executable(tAerialOverlayE2E AerialOverlayE2ETest.cpp)
target_link_libraries(tAerialOverlayE2E PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME AerialOverlayE2E COMMAND tAerialOverlayE2E)

# 端到端：MainWindow 真实 QFileSystemWatcher 路径，覆盖外部增删/当前删除自动跳邻居。
add_executable(tFileWatcherE2E FileWatcherE2ETest.cpp)
target_link_libraries(tFileWatcherE2E PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME FileWatcherE2E COMMAND tFileWatcherE2E)

# Qt6Test(d).dll 不随 app 的 windeployqt 部署；把 Qt bin 加进各测试 PATH，使 ctest 自包含。
set_tests_properties(DirectoryNavigator RecentFiles CrashHandler FrameCache DocumentSession PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")

if(JANUS_HAS_TIFF)
    set_tests_properties(TiffImageSource PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
endif()

if(JANUS_HAS_LIBRAW)
    set_tests_properties(RawImageSource PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
endif()

if(JANUS_HAS_OPENCV)
    set_tests_properties(OpenCvImageSource PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/opencv/bin")
endif()

# 构造 QApplication 的测试用 offscreen 平台。
set_tests_properties(MainWindowThumb MainWindowSession AerialOverlay AerialOverlayE2E FileWatcherE2E PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
