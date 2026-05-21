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
