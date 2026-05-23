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

add_executable(tFrameCache FrameCacheTest.cpp)
target_link_libraries(tFrameCache PRIVATE janus::janus-core janus::janus-base Qt6::Test)
add_test(NAME FrameCache COMMAND tFrameCache)

add_executable(tDocumentSession DocumentSessionTest.cpp)
target_link_libraries(tDocumentSession PRIVATE janus::janus-core janus::janus-base Qt6::Test)
add_test(NAME DocumentSession COMMAND tDocumentSession)

# 端到端：真实 MainWindow，回归“缩略图条重置后必须重排并显示”。
add_executable(tMainWindowThumb MainWindowThumbTest.cpp)
target_link_libraries(tMainWindowThumb PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowThumb COMMAND tMainWindowThumb)

# AerialOverlay 是 ui/src 私有类，单测直接编译其源文件，避免对外暴露。
add_executable(tAerialOverlay
    AerialOverlayTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.h
)
target_include_directories(tAerialOverlay PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tAerialOverlay PRIVATE Qt6::Widgets Qt6::Test)
add_test(NAME AerialOverlay COMMAND tAerialOverlay)

# Qt6Test(d).dll 不随 app 的 windeployqt 部署；把 Qt bin 加进各测试 PATH，使 ctest 自包含。
set_tests_properties(DirectoryNavigator RecentFiles FrameCache DocumentSession PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")

# MainWindowThumb / AerialOverlay 构造 QApplication，用 offscreen 平台让无显示器的 CI 也能跑。
set_tests_properties(MainWindowThumb AerialOverlay PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
