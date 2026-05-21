# Qt Test 单元测试（纯逻辑）。测试 exe 输出到 bin/<config>，与 windeployqt
# 部署的 Qt DLL 及 janus-*.dll 同目录，故全量构建后可直接 ctest。
add_executable(tDirectoryNavigator DirectoryNavigatorTest.cpp)
target_link_libraries(tDirectoryNavigator PRIVATE
    janus::janus-core janus::janus-base Qt6::Test)
add_test(NAME DirectoryNavigator COMMAND tDirectoryNavigator)

add_executable(tRecentFiles RecentFilesTest.cpp)
target_link_libraries(tRecentFiles PRIVATE
    janus::janus-core janus::janus-base Qt6::Test)
add_test(NAME RecentFiles COMMAND tRecentFiles)

# Qt6Test(d).dll lives in Qt's bin and is NOT deployed by the app's windeployqt
# (JanusPic.exe doesn't link Qt Test). Prepend Qt's bin to each test's PATH so
# ctest can launch the executables even when Qt isn't on the system PATH and the
# app hasn't been deployed — making the test target self-contained (e.g. CI).
set_tests_properties(DirectoryNavigator RecentFiles PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
