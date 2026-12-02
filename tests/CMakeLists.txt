# Qt Test 单元测试。测试 exe 输出到 bin/<config>，与 windeployqt 部署的 Qt DLL
# 及 janus-*.dll 同目录，故全量构建后可直接 ctest。
add_executable(tLogger LoggerTest.cpp)
target_link_libraries(tLogger PRIVATE janus::janus-base Qt6::Test)
add_test(NAME Logger COMMAND tLogger)
set_tests_properties(Logger PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")

add_executable(tDirectoryNavigator DirectoryNavigatorTest.cpp
    ${CMAKE_SOURCE_DIR}/core/src/DirectoryNavigator.cpp)
# T9.2:直测具体类(setScanExecutorForTest 注入)——源编入本目标
# (DocumentSession 先例;final 类去虚化直调符号,dll 不导出私有类)。
target_include_directories(tDirectoryNavigator PRIVATE ${CMAKE_SOURCE_DIR}/core/src)
target_link_libraries(tDirectoryNavigator PRIVATE
    janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Test)
add_test(NAME DirectoryNavigator COMMAND tDirectoryNavigator)

add_executable(tRecentFiles RecentFilesTest.cpp)
target_link_libraries(tRecentFiles PRIVATE
    janus::janus-core janus::janus-base Qt6::Test)
add_test(NAME RecentFiles COMMAND tRecentFiles)

# 审查 H4 片3:ImageSourceRegistry::open 每源异常隔离。私有类(未导出),直编源
# (DirectoryNavigator 先例);链 janus-core 提供 IImageSource 接口符号,Gui 供 QImage。
add_executable(tImageSourceRegistry ImageSourceRegistryTest.cpp
    ${CMAKE_SOURCE_DIR}/core/src/ImageSourceRegistry.cpp)
target_include_directories(tImageSourceRegistry PRIVATE ${CMAKE_SOURCE_DIR}/core/src)
target_link_libraries(tImageSourceRegistry PRIVATE
    janus::janus-core janus::janus-base Qt6::Test Qt6::Gui)
add_test(NAME ImageSourceRegistry COMMAND tImageSourceRegistry)

add_executable(tSingleInstanceGuard SingleInstanceGuardTest.cpp)
target_link_libraries(tSingleInstanceGuard PRIVATE
    janus::janus-base Qt6::Test Qt6::Network)   # Network:测试用原始 QLocalSocket 直连
add_test(NAME SingleInstanceGuard COMMAND tSingleInstanceGuard)

add_executable(tTranslationManager TranslationManagerTest.cpp)
target_link_libraries(tTranslationManager PRIVATE janus::janus-base Qt6::Test)
add_test(NAME TranslationManager COMMAND tTranslationManager)

# F14 片1:自启管理器(ini 注入 + HKCU 临时子键 NativeFormat 回环)。
add_executable(tAutostartManager AutostartManagerTest.cpp)
target_link_libraries(tAutostartManager PRIVATE janus::janus-base Qt6::Test)
add_test(NAME AutostartManager COMMAND tAutostartManager)

# F14 片1:全局热键(真 RegisterHotKey + PostMessageW 全链路;user32 由
# windows.h 侧链接,Qt6::Core 传递)。
add_executable(tGlobalHotkeyManager GlobalHotkeyManagerTest.cpp)
target_link_libraries(tGlobalHotkeyManager PRIVATE janus::janus-base Qt6::Test)
if(WIN32)
    target_link_libraries(tGlobalHotkeyManager PRIVATE user32)
endif()
add_test(NAME GlobalHotkeyManager COMMAND tGlobalHotkeyManager)

function(janus_add_test_plugin target source)
    add_library(${target} MODULE "${source}")
    set_target_properties(${target} PROPERTIES
        PREFIX ""
        DEBUG_POSTFIX "")
    target_link_libraries(${target} PRIVATE
        janus::janus-plugin-sdk janus::janus-core Qt6::Core)
endfunction()

janus_add_test_plugin(tPluginCompatible fixtures/plugins/CompatiblePlugin.cpp)
set_target_properties(tPluginCompatible PROPERTIES OUTPUT_NAME "test-compatible")
janus_add_test_plugin(tPluginBadAbi fixtures/plugins/BadAbiPlugin.cpp)
janus_add_test_plugin(tPluginMissingAbi fixtures/plugins/MissingAbiPlugin.cpp)
janus_add_test_plugin(tPluginDependencyProvider fixtures/plugins/DependencyProviderPlugin.cpp)
janus_add_test_plugin(tPluginDependencyConsumer fixtures/plugins/DependencyConsumerPlugin.cpp)
janus_add_test_plugin(tPluginLifecycle fixtures/plugins/LifecyclePlugin.cpp)
# 审查 H2 片2:owner 回滚集成夹具——对照存活的 peer + init 返回 false + init 抛异常。
janus_add_test_plugin(tPluginPeerRegister fixtures/plugins/PeerRegisterPlugin.cpp)
janus_add_test_plugin(tPluginRollbackInitFalse fixtures/plugins/RollbackInitFalsePlugin.cpp)
janus_add_test_plugin(tPluginRollbackInitThrow fixtures/plugins/RollbackInitThrowPlugin.cpp)
# 复核(L5/H2 路径 B):排在失败插件之后的插件(证延续加载)+ activate/shutdown 双抛。
janus_add_test_plugin(tPluginAfterRegister fixtures/plugins/AfterRegisterPlugin.cpp)
janus_add_test_plugin(tPluginActivateShutdownThrow fixtures/plugins/ActivateShutdownThrowPlugin.cpp)

add_executable(tPluginManager PluginManagerTest.cpp)
target_link_libraries(tPluginManager PRIVATE
    janus::janus-plugin-sdk janus::janus-core janus::janus-base Qt6::Test)

set(_plugin_fixture_root "$<TARGET_FILE_DIR:tPluginManager>/plugin-manager-fixtures")
add_custom_target(tPluginManagerFixtures ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory
        "${_plugin_fixture_root}/compatible-root/com.janus.test-compatible"
        "${_plugin_fixture_root}/bad-abi-root/com.janus.test-bad-abi"
        "${_plugin_fixture_root}/missing-abi-root/com.janus.test-missing-abi"
        "${_plugin_fixture_root}/dependency-root/com.janus.test-consumer"
        "${_plugin_fixture_root}/dependency-root/com.janus.test-provider"
        "${_plugin_fixture_root}/missing-dependency-root/com.janus.test-missing-dependency"
        "${_plugin_fixture_root}/cycle-root/com.janus.test-cycle-a"
        "${_plugin_fixture_root}/cycle-root/com.janus.test-cycle-b"
        "${_plugin_fixture_root}/lifecycle-root/com.janus.test-lifecycle"
        "${_plugin_fixture_root}/rollback-false-root/com.janus.test-peer"
        "${_plugin_fixture_root}/rollback-false-root/com.janus.test-rollback-false"
        "${_plugin_fixture_root}/rollback-throw-root/com.janus.test-peer"
        "${_plugin_fixture_root}/rollback-throw-root/com.janus.test-rollback-throw"
        "${_plugin_fixture_root}/rollback-throw-root/com.janus.test-zafter"
        "${_plugin_fixture_root}/activate-throw-root/com.janus.test-peer"
        "${_plugin_fixture_root}/activate-throw-root/com.janus.test-activate-throw"
        "${_plugin_fixture_root}/activate-throw-root/com.janus.test-zafter"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:tPluginCompatible>"
        "${_plugin_fixture_root}/compatible-root/com.janus.test-compatible/$<TARGET_FILE_NAME:tPluginCompatible>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:tPluginBadAbi>"
        "${_plugin_fixture_root}/bad-abi-root/com.janus.test-bad-abi/$<TARGET_FILE_NAME:tPluginBadAbi>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:tPluginMissingAbi>"
        "${_plugin_fixture_root}/missing-abi-root/com.janus.test-missing-abi/$<TARGET_FILE_NAME:tPluginMissingAbi>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:tPluginDependencyConsumer>"
        "${_plugin_fixture_root}/dependency-root/com.janus.test-consumer/$<TARGET_FILE_NAME:tPluginDependencyConsumer>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:tPluginDependencyProvider>"
        "${_plugin_fixture_root}/dependency-root/com.janus.test-provider/$<TARGET_FILE_NAME:tPluginDependencyProvider>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:tPluginCompatible>"
        "${_plugin_fixture_root}/missing-dependency-root/com.janus.test-missing-dependency/$<TARGET_FILE_NAME:tPluginCompatible>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:tPluginCompatible>"
        "${_plugin_fixture_root}/cycle-root/com.janus.test-cycle-a/$<TARGET_FILE_NAME:tPluginCompatible>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:tPluginCompatible>"
        "${_plugin_fixture_root}/cycle-root/com.janus.test-cycle-b/$<TARGET_FILE_NAME:tPluginCompatible>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:tPluginLifecycle>"
        "${_plugin_fixture_root}/lifecycle-root/com.janus.test-lifecycle/$<TARGET_FILE_NAME:tPluginLifecycle>"
    # 审查 H2 片2:peer DLL 拷入两个根;各根再放一个失败插件。
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:tPluginPeerRegister>"
        "${_plugin_fixture_root}/rollback-false-root/com.janus.test-peer/$<TARGET_FILE_NAME:tPluginPeerRegister>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:tPluginPeerRegister>"
        "${_plugin_fixture_root}/rollback-throw-root/com.janus.test-peer/$<TARGET_FILE_NAME:tPluginPeerRegister>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:tPluginRollbackInitFalse>"
        "${_plugin_fixture_root}/rollback-false-root/com.janus.test-rollback-false/$<TARGET_FILE_NAME:tPluginRollbackInitFalse>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:tPluginRollbackInitThrow>"
        "${_plugin_fixture_root}/rollback-throw-root/com.janus.test-rollback-throw/$<TARGET_FILE_NAME:tPluginRollbackInitThrow>"
    # 复核 L5/H2:延续插件(zafter)入两根;activate/shutdown 双抛插件入 activate-throw-root。
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:tPluginAfterRegister>"
        "${_plugin_fixture_root}/rollback-throw-root/com.janus.test-zafter/$<TARGET_FILE_NAME:tPluginAfterRegister>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:tPluginPeerRegister>"
        "${_plugin_fixture_root}/activate-throw-root/com.janus.test-peer/$<TARGET_FILE_NAME:tPluginPeerRegister>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:tPluginActivateShutdownThrow>"
        "${_plugin_fixture_root}/activate-throw-root/com.janus.test-activate-throw/$<TARGET_FILE_NAME:tPluginActivateShutdownThrow>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:tPluginAfterRegister>"
        "${_plugin_fixture_root}/activate-throw-root/com.janus.test-zafter/$<TARGET_FILE_NAME:tPluginAfterRegister>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/plugins/compatible-plugin.json.in"
        "${_plugin_fixture_root}/compatible-root/com.janus.test-compatible/plugin.json"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/plugins/bad-abi-plugin.json.in"
        "${_plugin_fixture_root}/bad-abi-root/com.janus.test-bad-abi/plugin.json"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/plugins/missing-abi-plugin.json.in"
        "${_plugin_fixture_root}/missing-abi-root/com.janus.test-missing-abi/plugin.json"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/plugins/dependency-consumer-plugin.json.in"
        "${_plugin_fixture_root}/dependency-root/com.janus.test-consumer/plugin.json"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/plugins/dependency-provider-plugin.json.in"
        "${_plugin_fixture_root}/dependency-root/com.janus.test-provider/plugin.json"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/plugins/missing-dependency-plugin.json.in"
        "${_plugin_fixture_root}/missing-dependency-root/com.janus.test-missing-dependency/plugin.json"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/plugins/cycle-a-plugin.json.in"
        "${_plugin_fixture_root}/cycle-root/com.janus.test-cycle-a/plugin.json"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/plugins/cycle-b-plugin.json.in"
        "${_plugin_fixture_root}/cycle-root/com.janus.test-cycle-b/plugin.json"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/plugins/lifecycle-plugin.json.in"
        "${_plugin_fixture_root}/lifecycle-root/com.janus.test-lifecycle/plugin.json"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/plugins/peer-register-plugin.json.in"
        "${_plugin_fixture_root}/rollback-false-root/com.janus.test-peer/plugin.json"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/plugins/peer-register-plugin.json.in"
        "${_plugin_fixture_root}/rollback-throw-root/com.janus.test-peer/plugin.json"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/plugins/rollback-init-false-plugin.json.in"
        "${_plugin_fixture_root}/rollback-false-root/com.janus.test-rollback-false/plugin.json"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/plugins/rollback-init-throw-plugin.json.in"
        "${_plugin_fixture_root}/rollback-throw-root/com.janus.test-rollback-throw/plugin.json"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/plugins/after-register-plugin.json.in"
        "${_plugin_fixture_root}/rollback-throw-root/com.janus.test-zafter/plugin.json"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/plugins/peer-register-plugin.json.in"
        "${_plugin_fixture_root}/activate-throw-root/com.janus.test-peer/plugin.json"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/plugins/activate-throw-plugin.json.in"
        "${_plugin_fixture_root}/activate-throw-root/com.janus.test-activate-throw/plugin.json"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/plugins/after-register-plugin.json.in"
        "${_plugin_fixture_root}/activate-throw-root/com.janus.test-zafter/plugin.json"
    VERBATIM)
add_dependencies(tPluginManagerFixtures
    tPluginCompatible
    tPluginBadAbi
    tPluginMissingAbi
    tPluginDependencyProvider
    tPluginDependencyConsumer
    tPluginLifecycle
    tPluginPeerRegister
    tPluginRollbackInitFalse
    tPluginRollbackInitThrow
    tPluginAfterRegister
    tPluginActivateShutdownThrow)
add_dependencies(tPluginManager tPluginManagerFixtures)
add_test(NAME PluginManager COMMAND tPluginManager)

# 审查 H2 片1:ScopedPluginContext 每插件作用域上下文——记成功注册项 + 回滚
# 只撤本插件(id 冲突不误删他插件)。直编 core 私有源;假注册表,GUILESS。
add_executable(tScopedPluginContext ScopedPluginContextTest.cpp
    ${CMAKE_SOURCE_DIR}/core/src/ScopedPluginContext.cpp
    ${CMAKE_SOURCE_DIR}/core/src/ScopedPluginContext.h)
target_include_directories(tScopedPluginContext PRIVATE ${CMAKE_SOURCE_DIR}/core/src)
target_link_libraries(tScopedPluginContext PRIVATE
    janus::janus-core janus::janus-plugin-sdk janus::janus-base Qt6::Test)
add_test(NAME ScopedPluginContext COMMAND tScopedPluginContext)

# R1/T2.1:解码决策纯函数(header-only,全边界)。
add_executable(tDecodePolicy DecodePolicyTest.cpp)
target_link_libraries(tDecodePolicy PRIVATE janus::janus-core janus::janus-base Qt6::Test)
add_test(NAME DecodePolicy COMMAND tDecodePolicy)

# R1/T4.4:缩略图代际守卫(直编 ui 内部类,AUTOMOC 处理 Q_OBJECT)。
add_executable(tThumbnailLoader ThumbnailLoaderTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailLoader.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailLoader.h)
target_include_directories(tThumbnailLoader PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_compile_definitions(tThumbnailLoader PRIVATE
    JANUS_TEST_FIXTURES="${CMAKE_SOURCE_DIR}/tests/fixtures")
target_link_libraries(tThumbnailLoader PRIVATE janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME ThumbnailLoader COMMAND tThumbnailLoader)

# F27/Snow system_thumbnail:Windows Shell 真缩略图兜底；非 Windows 走空图 stub。
add_executable(tSystemThumbnailer SystemThumbnailerTest.cpp)
target_compile_definitions(tSystemThumbnailer PRIVATE
    JANUS_TEST_FIXTURES="${CMAKE_SOURCE_DIR}/tests/fixtures")
target_link_libraries(tSystemThumbnailer PRIVATE janus::janus-core janus::janus-base Qt6::Test)
add_test(NAME SystemThumbnailer COMMAND tSystemThumbnailer)
set_tests_properties(SystemThumbnailer PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

# F28/Snow windows_open_with + windows_file_explorer:失败路径与异步 Shell
# worker 的最小回归；测试不弹系统 UI，只使用空/缺失路径守卫。
add_executable(tWindowsShellActions WindowsShellActionsTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/WindowsOpenWithController.h
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/WindowsFileExplorerController.h)
target_include_directories(tWindowsShellActions PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_SOURCE_DIR}/ui/src)
target_compile_definitions(tWindowsShellActions PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_link_libraries(tWindowsShellActions PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Concurrent Qt6::Test)
add_test(NAME WindowsShellActions COMMAND tWindowsShellActions)
set_tests_properties(WindowsShellActions PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-ui>")

# F29/Snow windows_background: lock-screen staging and failure boundaries.
# The Windows test intentionally exercises only an empty image; a valid-image
# call would change the interactive test machine's lock screen. Non-Windows
# verifies the explicit unavailable-platform future instead.
add_executable(tWindowsLockScreenController WindowsLockScreenControllerTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/WindowsLockScreenController.h)
target_include_directories(tWindowsLockScreenController PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_SOURCE_DIR}/ui/src)
target_compile_definitions(tWindowsLockScreenController PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_link_libraries(tWindowsLockScreenController PRIVATE
    janus::janus-ui Qt6::Concurrent Qt6::Test)
add_test(NAME WindowsLockScreenController COMMAND tWindowsLockScreenController)
set_tests_properties(WindowsLockScreenController PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-ui>")

# O1:ThumbnailModel 缩略图失败有限重试(loader failed 信号 + 模型 m_failCount
# 止损)。直编 ui 私有源;QPixmap 需 QGuiApplication + offscreen。
add_executable(tThumbnailModel ThumbnailModelTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailModel.h
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailLoader.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailLoader.h)
target_include_directories(tThumbnailModel PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tThumbnailModel PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)
add_test(NAME ThumbnailModel COMMAND tThumbnailModel)
set_tests_properties(ThumbnailModel PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

# R1/T3.3:全局线程池上限(纯逻辑,QCoreApplication 即可)。
add_executable(tThreadPoolTuning ThreadPoolTuningTest.cpp)
target_link_libraries(tThreadPoolTuning PRIVATE janus::janus-base Qt6::Test)
add_test(NAME ThreadPoolTuning COMMAND tThreadPoolTuning)

# R1/T3.4:EventBus 线程契约告警。
add_executable(tEventBusThread EventBusThreadTest.cpp)
target_link_libraries(tEventBusThread PRIVATE janus::janus-plugin-sdk janus::janus-base Qt6::Test)
add_test(NAME EventBusThread COMMAND tEventBusThread)

add_executable(tCrashHandler CrashHandlerTest.cpp)
target_link_libraries(tCrashHandler PRIVATE janus::janus-base Qt6::Test)
add_test(NAME CrashHandler COMMAND tCrashHandler)

# R1/T4.2:Qt 源显式分配上限(直编源,先例 tOpenCvImageSource)。
add_executable(tQtImageSource QtImageSourceTest.cpp
    ${CMAKE_SOURCE_DIR}/core/src/QtImageSource.cpp
    ${CMAKE_SOURCE_DIR}/core/src/QtImageSource.h)
target_include_directories(tQtImageSource PRIVATE ${CMAKE_SOURCE_DIR}/core/src)
target_link_libraries(tQtImageSource PRIVATE janus::janus-core janus::janus-base Qt6::Test)
add_test(NAME QtImageSource COMMAND tQtImageSource)
set_tests_properties(QtImageSource PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

add_executable(tFrameCache FrameCacheTest.cpp)
target_link_libraries(tFrameCache PRIVATE janus::janus-core janus::janus-base Qt6::Test)
add_test(NAME FrameCache COMMAND tFrameCache)

# R1/T1.1:统计计数器直测具体类(SessionStats 不进 IDocumentSession ABI 面),
# 按 tOpenCvImageSource 先例把源编入测试目标(类未导出,DLL 副本与本地副本共存)。
add_executable(tDocumentSession DocumentSessionTest.cpp
    ${CMAKE_SOURCE_DIR}/core/src/DocumentSession.cpp
    ${CMAKE_SOURCE_DIR}/core/src/DocumentSession.h)
target_include_directories(tDocumentSession PRIVATE ${CMAKE_SOURCE_DIR}/core/src)
target_link_libraries(tDocumentSession PRIVATE janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Test)
add_test(NAME DocumentSession COMMAND tDocumentSession)

add_executable(tDocumentPixelStorage DocumentPixelStorageTest.cpp
    ${CMAKE_SOURCE_DIR}/core/src/DocumentSession.cpp
    ${CMAKE_SOURCE_DIR}/core/src/DocumentSession.h)
target_include_directories(tDocumentPixelStorage PRIVATE ${CMAKE_SOURCE_DIR}/core/src)
target_link_libraries(tDocumentPixelStorage PRIVATE janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Test)
add_test(NAME DocumentPixelStorage COMMAND tDocumentPixelStorage)
set_tests_properties(DocumentPixelStorage PROPERTIES TIMEOUT 120
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

add_executable(tFrameCacheStorage FrameCacheStorageTest.cpp)
target_link_libraries(tFrameCacheStorage PRIVATE janus::janus-core Qt6::Test)
add_test(NAME FrameCacheStorage COMMAND tFrameCacheStorage)
set_tests_properties(FrameCacheStorage PROPERTIES TIMEOUT 60
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

if(JANUS_HAS_TIFF)
    # 直编 TiffImageSource.cpp(未导出,tDocumentSession 同款):直测 open 期
    # 对未配置压缩编解码器的拒绝(registry 回退链前提)。
    add_executable(tTiffImageSource TiffImageSourceTest.cpp
        ${CMAKE_SOURCE_DIR}/core/src/TiffImageSource.cpp
        ${CMAKE_SOURCE_DIR}/core/src/TiffPyramid.cpp
        ${CMAKE_SOURCE_DIR}/core/src/FloatNormalize.cpp)
    target_include_directories(tTiffImageSource PRIVATE ${CMAKE_SOURCE_DIR}/core/src)
    target_link_libraries(tTiffImageSource PRIVATE janus::janus-core janus::janus-base TIFF::tiff Qt6::Test)
    add_test(NAME TiffImageSource COMMAND tTiffImageSource)
endif()

# F12/P37:SVG 矢量图预览。SVG 常驻;svgz 相关用例经 JANUS_SVG_HAS_ZLIB 门控。
# 需 core/src 以直测导出的纯函数(svgChooseRasterSize/svgSanitize/svgBoundedGunzip)。
add_executable(tSvgImageSource SvgImageSourceTest.cpp)
target_link_libraries(tSvgImageSource PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)
target_include_directories(tSvgImageSource PRIVATE ${CMAKE_SOURCE_DIR}/core/src)
if(JANUS_HAS_ZLIB)
    target_link_libraries(tSvgImageSource PRIVATE janus::zlib)
    target_compile_definitions(tSvgImageSource PRIVATE JANUS_SVG_HAS_ZLIB=1)
endif()
add_test(NAME SvgImageSource COMMAND tSvgImageSource)

# F26: 游戏贴图预览(完整 TGA 含 RLE/灰度/索引 + DX9/DX10 DDS 含 BC1-BC5/浮点)
add_executable(tTextureFormat TextureFormatTest.cpp)
target_link_libraries(tTextureFormat PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)
target_include_directories(tTextureFormat PRIVATE ${CMAKE_SOURCE_DIR}/core/src)
add_test(NAME TextureFormat COMMAND tTextureFormat)

# F29: 重复与相似图片清理(dHash/SHA-256 分组、保留策略、每组>=1保护、安全移入回收站)
add_executable(tDuplicateFinder DuplicateFinderTest.cpp)
target_link_libraries(tDuplicateFinder PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)
add_test(NAME DuplicateFinder COMMAND tDuplicateFinder)

add_executable(tDuplicateCleanerWindow DuplicateCleanerWindowTest.cpp)
target_link_libraries(tDuplicateCleanerWindow PRIVATE janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
target_include_directories(tDuplicateCleanerWindow PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
add_test(NAME DuplicateCleanerWindow COMMAND tDuplicateCleanerWindow)
set_tests_properties(DuplicateCleanerWindow PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-base>;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-ui>;QT_FORCE_STDERR_LOGGING=set:1")

# F30: 无损隐私元数据擦除与 EXIF 编辑(JPEG/PNG/WebP 零三方依赖容器改写 + 对话框与主窗集成)
add_executable(tMetadataPrivacy MetadataPrivacyTest.cpp)
target_link_libraries(tMetadataPrivacy PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)
add_test(NAME MetadataPrivacy COMMAND tMetadataPrivacy)

add_executable(tMetadataPrivacyDialog MetadataPrivacyDialogTest.cpp)
target_link_libraries(tMetadataPrivacyDialog PRIVATE janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
target_include_directories(tMetadataPrivacyDialog PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
add_test(NAME MetadataPrivacyDialog COMMAND tMetadataPrivacyDialog)
set_tests_properties(MetadataPrivacyDialog PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-base>;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-ui>;QT_FORCE_STDERR_LOGGING=set:1")

# B3-T2/R30: 专业格式预览(PSD/PSB 合成预览 + OpenEXR 浮点通道与曝光 + MainWindow 浮条)
add_executable(tProFormatPreview ProFormatPreviewTest.cpp)
target_link_libraries(tProFormatPreview PRIVATE janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
target_include_directories(tProFormatPreview PRIVATE ${CMAKE_SOURCE_DIR}/core/src ${CMAKE_SOURCE_DIR}/ui/src)
add_test(NAME ProFormatPreview COMMAND tProFormatPreview)
set_tests_properties(ProFormatPreview PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-base>;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-ui>;QT_FORCE_STDERR_LOGGING=set:1")

# B3-T1/R25/R29: 显示色彩管理(每屏 ICC 探测/回退/单次转换)与 HDR PQ/HLG/浮点色调映射
add_executable(tDisplayColor DisplayColorTest.cpp)
target_link_libraries(tDisplayColor PRIVATE janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
target_include_directories(tDisplayColor PRIVATE ${CMAKE_SOURCE_DIR}/core/src ${CMAKE_SOURCE_DIR}/ui/src)
add_test(NAME DisplayColor COMMAND tDisplayColor)
set_tests_properties(DisplayColor PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-base>;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-ui>;QT_FORCE_STDERR_LOGGING=set:1")

if(JANUS_HAS_LIBRAW)
    add_executable(tRawImageSource RawImageSourceTest.cpp)
    target_link_libraries(tRawImageSource PRIVATE janus::janus-core janus::janus-base Qt6::Test)
    add_test(NAME RawImageSource COMMAND tRawImageSource)
endif()

# R1/T6.1:WicRuntime COM 基建(编入私有源直接调用,不经 DLL 导出;
# WIC 为系统组件,双配置无门控)。
add_executable(tWicRuntime WicRuntimeTest.cpp
    ${CMAKE_SOURCE_DIR}/core/src/WicRuntime.cpp
    ${CMAKE_SOURCE_DIR}/core/src/WicRuntime.h)
target_include_directories(tWicRuntime PRIVATE ${CMAKE_SOURCE_DIR}/core/src)
target_link_libraries(tWicRuntime PRIVATE
    janus::janus-core janus::janus-base Qt6::Test windowscodecs ole32)
add_test(NAME WicRuntime COMMAND tWicRuntime)

# R1/T6.2:FloatNormalize 纯函数件(float 科研值域归一,WIC/TIFF 共享)。
add_executable(tFloatNormalize FloatNormalizeTest.cpp
    ${CMAKE_SOURCE_DIR}/core/src/FloatNormalize.cpp
    ${CMAKE_SOURCE_DIR}/core/src/FloatNormalize.h)
target_include_directories(tFloatNormalize PRIVATE ${CMAKE_SOURCE_DIR}/core/src)
target_link_libraries(tFloatNormalize PRIVATE
    janus::janus-core janus::janus-base Qt6::Test)
add_test(NAME FloatNormalize COMMAND tFloatNormalize)

# R1/T6.2:WicImageSource 解码核心(直接实例化,绕 registry;样张运行期
# 生成:QImage 落盘 + BC1 DDS 手拼)。
add_executable(tWicImageSource WicImageSourceTest.cpp
    ${CMAKE_SOURCE_DIR}/core/src/WicImageSource.cpp
    ${CMAKE_SOURCE_DIR}/core/src/WicImageSource.h
    ${CMAKE_SOURCE_DIR}/core/src/WicRuntime.cpp
    ${CMAKE_SOURCE_DIR}/core/src/FloatNormalize.cpp)
target_include_directories(tWicImageSource PRIVATE ${CMAKE_SOURCE_DIR}/core/src)
target_link_libraries(tWicImageSource PRIVATE
    janus::janus-core janus::janus-base Qt6::Test windowscodecs ole32)
add_test(NAME WicImageSource COMMAND tWicImageSource)

# R1/T6.3:注册接线 E2E(经 CoreContext 内建 registry 走回退链;JXR 由
# WIC encoder 运行期生成——编入 WicRuntime.cpp 仅为编码 helper,被测
# 解码路径走 janus-core.dll 内注册的源)。
add_executable(tWicRegistryE2E WicRegistryE2ETest.cpp
    ${CMAKE_SOURCE_DIR}/core/src/WicRuntime.cpp)
target_include_directories(tWicRegistryE2E PRIVATE ${CMAKE_SOURCE_DIR}/core/src)
target_link_libraries(tWicRegistryE2E PRIVATE
    janus::janus-core janus::janus-base Qt6::Test windowscodecs ole32)
add_test(NAME WicRegistryE2E COMMAND tWicRegistryE2E)

# R1/T6.4:TiffImageSource 32F float 直读 E2E(经 registry;fixture 预生成
# 入库 tests/fixtures/float-tiff/,断言真值由生成器侧计算硬编码)。
if(JANUS_HAS_TIFF)
    add_executable(tTiffFloatE2E TiffFloatE2ETest.cpp)
    target_link_libraries(tTiffFloatE2E PRIVATE
        janus::janus-core janus::janus-base Qt6::Test)
    add_test(NAME TiffFloatE2E COMMAND tTiffFloatE2E)
endif()

# R1/T6.5:tOpenCvImageSource 已删——OpenCvImageSource 随 core 退出
# OpenCV 移除;其 16U 直通/32F 科研值域语义契约由 tFloatNormalize(纯
# 函数)+ tTiffFloatE2E(registry 端到端,覆盖面反超原直接实例化)承接。

if(JANUS_HAS_LIBHEIF)
    # 片H1 HEIC 解码:私有源直接实例化(先例 tOpenCvImageSource)+ registry
    # 端到端;样张固件按源码树绝对路径注入(构建树运行无拷贝)。
    add_executable(tHeifImageSource HeifImageSourceTest.cpp
        ${CMAKE_SOURCE_DIR}/core/src/HeifImageSource.cpp
        ${CMAKE_SOURCE_DIR}/core/src/HeifImageSource.h)
    target_include_directories(tHeifImageSource PRIVATE ${CMAKE_SOURCE_DIR}/core/src)
    target_compile_definitions(tHeifImageSource PRIVATE
        JANUS_TEST_FIXTURES="${CMAKE_SOURCE_DIR}/tests/fixtures/heif")
    target_link_libraries(tHeifImageSource PRIVATE
        janus::janus-core janus::janus-base janus::libheif Qt6::Test)
    add_test(NAME HeifImageSource COMMAND tHeifImageSource)
endif()

if(JANUS_HAS_LIBJXL)
    # F20 JPEG XL 解码:私有源直接实例化(先例 tHeifImageSource)+
    # registry 端到端;五库静态链接,无第三方 DLL PATH 注入。随仓库
    # libjxl 只有 Release ABI，Debug 保留同名测试但明确标记为 skip。
    add_executable(tJxlImageSource
        "$<$<CONFIG:Debug>:${CMAKE_CURRENT_SOURCE_DIR}/JxlImageSourceDebugUnavailableTest.cpp>"
        "$<$<NOT:$<CONFIG:Debug>>:${CMAKE_CURRENT_SOURCE_DIR}/JxlImageSourceTest.cpp>"
        "$<$<NOT:$<CONFIG:Debug>>:${CMAKE_SOURCE_DIR}/core/src/JxlImageSource.cpp>"
        ${CMAKE_SOURCE_DIR}/core/src/JxlImageSource.h)
    target_include_directories(tJxlImageSource PRIVATE ${CMAKE_SOURCE_DIR}/core/src)
    target_compile_definitions(tJxlImageSource PRIVATE
        JANUS_TEST_FIXTURES="${CMAKE_SOURCE_DIR}/tests/fixtures/jxl")
    target_link_libraries(tJxlImageSource PRIVATE
        janus::janus-core janus::janus-base
        "$<$<NOT:$<CONFIG:Debug>>:janus::libjxl>" Qt6::Test)
    add_test(NAME JxlImageSource COMMAND tJxlImageSource)
    set_tests_properties(JxlImageSource PROPERTIES SKIP_RETURN_CODE 77)
endif()

if(JANUS_HAS_LIBARCHIVE)
    # F21 片0:压缩包直读构建接入冒烟——证明 libarchive 读+写 API 链接可用,
    # 并验证测试内现生成 zip fixture 可行(设计 §4 片0)。仅链 libarchive,不涉
    # 产品源。运行时 DLL PATH 注入见文末 set_tests_properties。
    add_executable(tArchiveSmoke ArchiveSmokeTest.cpp)
    target_link_libraries(tArchiveSmoke PRIVATE janus::libarchive Qt6::Test)
    add_test(NAME ArchiveSmoke COMMAND tArchiveSmoke)

    # F21 片1:ArchiveExtractor 纯核心(私有类直接编入,先例 tHeifImageSource)。
    add_executable(tArchiveExtractor ArchiveExtractorTest.cpp
        ${CMAKE_SOURCE_DIR}/core/src/ArchiveExtractor.cpp
        ${CMAKE_SOURCE_DIR}/core/src/ArchiveExtractor.h)
    target_include_directories(tArchiveExtractor PRIVATE ${CMAKE_SOURCE_DIR}/core/src)
    target_link_libraries(tArchiveExtractor PRIVATE
        janus::libarchive Qt6::Core Qt6::Test)
    add_test(NAME ArchiveExtractor COMMAND tArchiveExtractor)

    # F21 片2:DirectoryNavigator archive 模式(直编 nav+extractor+session,带
    # JANUS_HAS_LIBARCHIVE 定义;链 janus-core 取 EventBus/topics,先例
    # tDirectoryNavigator)。
    add_executable(tArchiveNavigator ArchiveNavigatorTest.cpp
        ${CMAKE_SOURCE_DIR}/core/src/DirectoryNavigator.cpp
        ${CMAKE_SOURCE_DIR}/core/src/ArchiveExtractor.cpp
        ${CMAKE_SOURCE_DIR}/core/src/ArchiveSession.cpp)
    target_include_directories(tArchiveNavigator PRIVATE ${CMAKE_SOURCE_DIR}/core/src)
    target_compile_definitions(tArchiveNavigator PRIVATE JANUS_HAS_LIBARCHIVE=1)
    target_link_libraries(tArchiveNavigator PRIVATE
        janus::janus-core janus::janus-base janus::janus-plugin-sdk
        janus::libarchive Qt6::Core Qt6::Test)
    add_test(NAME ArchiveNavigator COMMAND tArchiveNavigator)

    # F21 浏览器片1:ArchiveBrowseSession 导出会话(经 janus-core DLL 消费导出类;
    # libarchive 仅供测试内 write API 造 fixture)。
    add_executable(tArchiveBrowseSession ArchiveBrowseSessionTest.cpp)
    target_link_libraries(tArchiveBrowseSession PRIVATE
        janus::janus-core janus::janus-base
        janus::libarchive Qt6::Core Qt6::Test)
    add_test(NAME ArchiveBrowseSession COMMAND tArchiveBrowseSession)

    # F21 片3:MainWindow 压缩包直读端到端(真实窗口 + 后台抽取池;.cbz 内嵌真
    # PNG 现生成)。链 janus-ui;libarchive 供 write API 造 fixture。
    add_executable(tArchiveMainWindowE2E ArchiveMainWindowE2ETest.cpp)
    target_link_libraries(tArchiveMainWindowE2E PRIVATE
        janus::janus-ui janus::janus-core janus::janus-base
        janus::libarchive Qt6::Widgets Qt6::Test)
    add_test(NAME ArchiveMainWindowE2E COMMAND tArchiveMainWindowE2E)
endif()

if(JANUS_HAS_LIBEXIF)
    add_executable(tImageMetadata ImageMetadataTest.cpp)
    target_link_libraries(tImageMetadata PRIVATE
        janus::janus-core janus::janus-base janus::libexif Qt6::Test)
    add_test(NAME ImageMetadata COMMAND tImageMetadata)

    # P07 安全另存为：擦除策略（擦除全部/保留拍摄参数）+ 原子写盘失败不碰既有目标。
    add_executable(tSafeSaver SafeSaverTest.cpp)
    target_link_libraries(tSafeSaver PRIVATE
        janus::janus-core janus::janus-base janus::libexif Qt6::Gui Qt6::Test)
    add_test(NAME SafeSaver COMMAND tSafeSaver)
endif()

# QImage text privacy and pixel/ICC fidelity, including Qt-only CI without EXIF.
add_executable(tSafeSaverPixelMetadata SafeSaverPixelMetadataTest.cpp)
target_link_libraries(tSafeSaverPixelMetadata PRIVATE janus::janus-core Qt6::Gui Qt6::Test)
add_test(NAME SafeSaverPixelMetadata COMMAND tSafeSaverPixelMetadata)
set_tests_properties(SafeSaverPixelMetadata PROPERTIES TIMEOUT 60
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")

# P02 收藏存储：插件私有类，直接编译其源文件（SQLite 路径+sha1 双 key）。
add_executable(tFavoritesStore
    FavoritesStoreTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/favorites/src/FavoritesStore.cpp
    ${CMAKE_SOURCE_DIR}/plugins/favorites/src/FavoritesStore.h
)
target_include_directories(tFavoritesStore PRIVATE ${CMAKE_SOURCE_DIR}/plugins/favorites/src)
target_link_libraries(tFavoritesStore PRIVATE Qt6::Core Qt6::Sql Qt6::Test)
add_test(NAME FavoritesStore COMMAND tFavoritesStore)

# RGB 直方图（纯计算 + 控件，编入源；offscreen）。
add_executable(tImageHistogram
    ImageHistogramTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageHistogram.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageHistogram.h
)
target_include_directories(tImageHistogram PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/include)
target_link_libraries(tImageHistogram PRIVATE janus::janus-core Qt6::Widgets Qt6::Test)
add_test(NAME ImageHistogram COMMAND tImageHistogram)
set_tests_properties(ImageHistogram PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

# 打印页面适配几何（纯逻辑，编入源；offscreen）。
add_executable(tPrintLayout
    PrintLayoutTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PrintLayout.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PrintLayout.h
)
target_include_directories(tPrintLayout PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/include)
target_link_libraries(tPrintLayout PRIVATE janus::janus-core Qt6::Gui Qt6::Test)
add_test(NAME PrintLayout COMMAND tPrintLayout)
set_tests_properties(PrintLayout PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

# P23 打印工作台：版式/页数/边距联动 + 页码导航 + PDF 导出（编入源；
# 依赖 Qt6::PrintSupport；offscreen）。
add_executable(tPrintPreviewDialog
    PrintPreviewDialogTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PrintPreviewDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PrintPreviewDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/PrintLayout.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PrintLayout.h
)
target_include_directories(tPrintPreviewDialog PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tPrintPreviewDialog PRIVATE
    Qt6::Widgets Qt6::PrintSupport Qt6::Test)
add_test(NAME PrintPreviewDialog COMMAND tPrintPreviewDialog)
set_tests_properties(PrintPreviewDialog PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# F06 片1：打印选项持久化 —— 往返 / 缺键回退 / 越界钳制 / 前缀隔离
# （纯序列化，内存 IConfigStore；编入源；offscreen）。
add_executable(tPrintOptionsStore
    PrintOptionsStoreTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PrintOptionsStore.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PrintOptionsStore.h
)
target_include_directories(tPrintOptionsStore PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/base/include)
target_link_libraries(tPrintOptionsStore PRIVATE
    janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME PrintOptionsStore COMMAND tPrintOptionsStore)
set_tests_properties(PrintOptionsStore PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-base>")

# F07 片1：图片转 PDF 渲染核心（QPdfWriter，纯 Qt Gui，编入源；offscreen）。
add_executable(tPdfBuilder
    PdfBuilderTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/image-to-pdf/src/PdfBuilder.cpp
    ${CMAKE_SOURCE_DIR}/plugins/image-to-pdf/src/PdfBuilder.h
)
target_include_directories(tPdfBuilder PRIVATE
    ${CMAKE_SOURCE_DIR}/plugins/image-to-pdf/src)
target_link_libraries(tPdfBuilder PRIVATE Qt6::Gui Qt6::Test)
add_test(NAME PdfBuilder COMMAND tPdfBuilder)
set_tests_properties(PdfBuilder PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# F07 片2：图片转 PDF 对话框（缩略图清单 + 按钮重排 + 页面设置 + 导出；
# 编入源；offscreen）。
add_executable(tImageToPdfDialog
    ImageToPdfDialogTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/image-to-pdf/src/ImageToPdfDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/image-to-pdf/src/ImageToPdfDialog.h
    ${CMAKE_SOURCE_DIR}/plugins/image-to-pdf/src/PdfBuilder.cpp
    ${CMAKE_SOURCE_DIR}/plugins/image-to-pdf/src/PdfBuilder.h
)
target_include_directories(tImageToPdfDialog PRIVATE
    ${CMAKE_SOURCE_DIR}/plugins/image-to-pdf/src)
target_link_libraries(tImageToPdfDialog PRIVATE
    janus::janus-ui janus::janus-core Qt6::Widgets Qt6::Concurrent Qt6::Test)   # B9 输出工具套件
add_test(NAME ImageToPdfDialog COMMAND tImageToPdfDialog)
set_tests_properties(ImageToPdfDialog PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# P10 快速另存为：免冲突命名解析 + png/jpg/webp/tif 四种格式实际写盘。
add_executable(tQuickSaver QuickSaverTest.cpp)
target_link_libraries(tQuickSaver PRIVATE
    janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)
add_test(NAME QuickSaver COMMAND tQuickSaver)

# P10 端到端：MainWindow 快速另存为子菜单（免对话框、冲突让位、自定义输出目录、禁用态）。
add_executable(tQuickSaveE2E QuickSaveE2ETest.cpp)
target_link_libraries(tQuickSaveE2E PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME QuickSaveE2E COMMAND tQuickSaveE2E)

# 端到端：真实 MainWindow，回归“缩略图条重置后必须重排并显示”。
add_executable(tMainWindowThumb MainWindowThumbTest.cpp)
target_link_libraries(tMainWindowThumb PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowThumb COMMAND tMainWindowThumb)

add_executable(tMainWindowSession MainWindowSessionTest.cpp)
target_link_libraries(tMainWindowSession PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowSession COMMAND tMainWindowSession)

add_executable(tWindowGeometryPolicy WindowGeometryPolicyTest.cpp)
target_link_libraries(tWindowGeometryPolicy PRIVATE janus::janus-ui Qt6::Gui Qt6::Test)
add_test(NAME WindowGeometryPolicy COMMAND tWindowGeometryPolicy)
set_tests_properties(WindowGeometryPolicy PROPERTIES TIMEOUT 30
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_FORCE_STDERR_LOGGING=set:1")

# T8.2 多页翻页 UI:E2E(真双页 TIFF,libtiff 直写 fixture)+ 合成事件驱动
# 的 loading/error 轻量分支与 applyImage 页闸(设计 T8 §5,四审过门)。
if(JANUS_HAS_TIFF)
    add_executable(tMainWindowPaging MainWindowPagingTest.cpp)
    target_link_libraries(tMainWindowPaging PRIVATE
        janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
        TIFF::tiff Qt6::Widgets Qt6::Test)
    add_test(NAME MainWindowPaging COMMAND tMainWindowPaging)
    set_tests_properties(MainWindowPaging PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
endif()

# 全局编辑撤销:纯逻辑栈直接编译 core 私有源。
# + MainWindow 集成(applyImage 挂接/文档切换清栈/快捷键)。
add_executable(tEditUndoStack EditUndoStackTest.cpp
    ${CMAKE_SOURCE_DIR}/core/src/EditUndoStack.cpp)
target_include_directories(tEditUndoStack PRIVATE ${CMAKE_SOURCE_DIR}/core/src)
target_link_libraries(tEditUndoStack PRIVATE janus::janus-core Qt6::Gui Qt6::Test)
add_test(NAME EditUndoStack COMMAND tEditUndoStack)

add_executable(tEditorSession EditorSessionTest.cpp)
target_link_libraries(tEditorSession PRIVATE janus::janus-core Qt6::Test)
add_test(NAME EditorSession COMMAND tEditorSession)

# B7-T4 编辑记录:序列化、内容指纹、按路径 / 指纹找回、像素步骤图与清理。
add_executable(tEditRecord EditRecordTest.cpp)
target_link_libraries(tEditRecord PRIVATE janus::janus-core Qt6::Gui Qt6::Test)
add_test(NAME EditRecord COMMAND tEditRecord)

# B7-T5 RAW 显影核心(合成线性 DNG 走真实 LibRaw 解码)。
add_executable(tRawDevelop RawDevelopTest.cpp TestDng.h)
target_link_libraries(tRawDevelop PRIVATE janus::janus-core Qt6::Gui Qt6::Test)
if(JANUS_HAS_LIBRAW)
    target_compile_definitions(tRawDevelop PRIVATE JANUS_TEST_HAS_LIBRAW=1)
endif()
add_test(NAME RawDevelop COMMAND tRawDevelop)

add_executable(tRawDevelopDialog RawDevelopDialogTest.cpp TestDng.h
    ${CMAKE_SOURCE_DIR}/ui/src/RawDevelopDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/RawDevelopDialog.h)
target_include_directories(tRawDevelopDialog PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tRawDevelopDialog PRIVATE janus::janus-ui janus::janus-core Qt6::Widgets Qt6::Concurrent Qt6::Test)
if(JANUS_HAS_LIBRAW)
    target_compile_definitions(tRawDevelopDialog PRIVATE JANUS_TEST_HAS_LIBRAW=1)
endif()
add_test(NAME RawDevelopDialog COMMAND tRawDevelopDialog)
set_tests_properties(RawDevelopDialog PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# B7-T4 宿主侧编辑记录的逐步缓存(直接编译 EditHistory)。
add_executable(tEditHistory EditHistoryTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/EditHistory.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/EditHistory.h)
target_compile_definitions(tEditHistory PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_include_directories(tEditHistory PRIVATE ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui/include
    ${CMAKE_BINARY_DIR}/ui/include)
target_link_libraries(tEditHistory PRIVATE janus::janus-core Qt6::Widgets Qt6::Concurrent Qt6::Test)
add_test(NAME EditHistory COMMAND tEditHistory)

# B7-T4 编辑记录接进主窗口:落盘、重开套用、撤销、原图被改写。
add_executable(tMainWindowEditRecord MainWindowEditRecordTest.cpp TestDng.h)
target_link_libraries(tMainWindowEditRecord PRIVATE janus::janus-ui
    janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Test)
if(JANUS_HAS_LIBRAW)
    target_compile_definitions(tMainWindowEditRecord PRIVATE JANUS_TEST_HAS_LIBRAW=1)
endif()
add_test(NAME MainWindowEditRecord COMMAND tMainWindowEditRecord)
set_tests_properties(MainWindowEditRecord PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

add_executable(tMainWindowEditorSession MainWindowEditorSessionTest.cpp)
target_link_libraries(tMainWindowEditorSession PRIVATE janus::janus-ui
    janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Test)
add_test(NAME MainWindowEditorSession COMMAND tMainWindowEditorSession)
add_executable(tMainWindowPixelStorage MainWindowPixelStorageTest.cpp)
target_include_directories(tMainWindowPixelStorage PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tMainWindowPixelStorage PRIVATE janus::janus-ui
    janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Test)
add_test(NAME MainWindowPixelStorage COMMAND tMainWindowPixelStorage)
set_tests_properties(MainWindowPixelStorage PROPERTIES TIMEOUT 120
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
if(WIN32)
    add_test(NAME MainWindowPixelStorageD3D11 COMMAND tMainWindowPixelStorage
        nativeAutomaticResidencyRestoresOutputsAndReusesUndoBacking
        nativeResidencyResumesAfterCropModalCompareAndShow
        nativeWindowDestructionCancelsQueuedResidency)
    set_tests_properties(MainWindowPixelStorageD3D11 PROPERTIES TIMEOUT 180 RUN_SERIAL TRUE
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:windows;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;JANUS_TEST_NATIVE_RHI=set:1;QSG_RHI_PREFER_SOFTWARE_RENDERER=set:1;QT_FORCE_STDERR_LOGGING=set:1")
endif()
foreach(_daily_test DailyMode Unsaved UsageMode)
    add_executable(tMainWindow${_daily_test} MainWindow${_daily_test}Test.cpp)
    target_link_libraries(tMainWindow${_daily_test} PRIVATE janus::janus-ui
        janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Widgets Qt6::Test)
    add_test(NAME MainWindow${_daily_test} COMMAND tMainWindow${_daily_test})
    set_tests_properties(MainWindow${_daily_test} PROPERTIES TIMEOUT 120
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")
endforeach()
target_include_directories(tMainWindowUnsaved PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tMainWindowUnsaved PRIVATE Qt6::Concurrent)
set_tests_properties(EditorSession MainWindowEditorSession PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

add_executable(tMainWindowUndo MainWindowUndoTest.cpp)
target_link_libraries(tMainWindowUndo PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowUndo COMMAND tMainWindowUndo)

# F18 片1:MainWindow 动画集成 E2E(动画 GIF/WebP 开→播、切图停播、
# 动画开图清编辑历史、动画态编辑冻结、单帧 GIF 保持静态可编辑)。
add_executable(tMainWindowAnimation MainWindowAnimationTest.cpp)
target_link_libraries(tMainWindowAnimation PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowAnimation COMMAND tMainWindowAnimation)

# F18 片3c:MainWindow APNG 异步接通 E2E(.apng/.png 嗅探安装播放器、
# 静态 PNG 不受影响、三条世代失效用例:解码中关档/开新图/编辑冻结)。
add_executable(tMainWindowApng MainWindowApngTest.cpp)
target_link_libraries(tMainWindowApng PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowApng COMMAND tMainWindowApng)

# 片F2a/F2b 文件整理三件套:重命名/复制到/移动到(真实 MainWindow + 临时目录,
# 模态框 QTimer 驱动,先例 QuickSaveE2E)。
# F35 片5 组件级:ImageView 手势事件链(viewport 为 target 的真实链;直编
# ImageView 全依赖源——量大但保真)。
add_executable(tImageViewGesture ImageViewGestureTest.cpp)
target_link_libraries(tImageViewGesture PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
target_include_directories(tImageViewGesture PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
add_test(NAME ImageViewGesture COMMAND tImageViewGesture)
set_tests_properties(ImageViewGesture PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

# F35 片5 E2E:MainWindow 手势派发(快照/守卫/门控/refresh 真值)。
add_executable(tMainWindowGesture MainWindowGestureTest.cpp)
target_link_libraries(tMainWindowGesture PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowGesture COMMAND tMainWindowGesture)
set_tests_properties(MainWindowGesture PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

# F14 片6:托盘常驻 E2E(probe 注入;offscreen 无真托盘,真图标/Popup
# 焦点/注销留真机清单)。
add_executable(tMainWindowTray MainWindowTrayTest.cpp)
target_link_libraries(tMainWindowTray PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowTray COMMAND tMainWindowTray)
set_tests_properties(MainWindowTray PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

add_executable(tMainWindowFileOps MainWindowFileOpsTest.cpp)
target_link_libraries(tMainWindowFileOps PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowFileOps COMMAND tMainWindowFileOps)

# R1/T2.4:ensure-full 全尺寸保证通道(降采样态经 session 直喂构造)。
add_executable(tMainWindowEnsureFull MainWindowEnsureFullTest.cpp)
target_link_libraries(tMainWindowEnsureFull PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowEnsureFull COMMAND tMainWindowEnsureFull)

add_executable(tMainWindowOutputSource MainWindowOutputSourceTest.cpp)
target_include_directories(tMainWindowOutputSource PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tMainWindowOutputSource PRIVATE janus::janus-ui janus::janus-core
    janus::janus-base janus::janus-plugin-sdk Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowOutputSource COMMAND tMainWindowOutputSource)
set_tests_properties(MainWindowOutputSource PROPERTIES TIMEOUT 90
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# R1/T3.1:白屏修复(150ms 延迟加载指示)——慢源注册进 registry 控时序。
add_executable(tMainWindowLoading MainWindowLoadingTest.cpp)
target_link_libraries(tMainWindowLoading PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowLoading COMMAND tMainWindowLoading)

# 片F4(P31) 设为壁纸:纯逻辑(映射/降采样/落盘)单测。源文件直接编入
# (先例 tImageHistogram:ui/src 私有类不导出);user32 供 applySystem 链接。
add_executable(tWallpaperSetter WallpaperSetterTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/WallpaperSetter.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/WallpaperSetter.h)
target_include_directories(tWallpaperSetter PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tWallpaperSetter PRIVATE Qt6::Gui Qt6::Test)
if(WIN32)
    target_link_libraries(tWallpaperSetter PRIVATE user32)
endif()
add_test(NAME WallpaperSetter COMMAND tWallpaperSetter)

# 片F3(P30) 剪贴板互通:复制图像/文件 + 粘贴打开(位图落临时 PNG)。
# plugin-sdk:测试经 ServiceLocator 取 IImageEditUiService 模拟编辑换帧。
add_executable(tMainWindowClipboard MainWindowClipboardTest.cpp)
target_link_libraries(tMainWindowClipboard PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowClipboard COMMAND tMainWindowClipboard)

# 拖拽落图回归:中央 ImageView 不得截胡拖放目标解析,MainWindow 拖放兜底开图。
add_executable(tMainWindowDrop MainWindowDropTest.cpp)
target_link_libraries(tMainWindowDrop PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowDrop COMMAND tMainWindowDrop)

# 显示区边缘导航箭头:显隐随文档、骑 viewport 左右缘居中、点击切图、
# 品牌双色 glyph、全屏保留。
add_executable(tMainWindowNavArrows MainWindowNavArrowsTest.cpp)
target_link_libraries(tMainWindowNavArrows PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowNavArrows COMMAND tMainWindowNavArrows)

# 滚轮默认行为回归:出厂默认滚轮=缩放(不切图);显式配置切图路径不退化。
add_executable(tMainWindowWheel MainWindowWheelTest.cpp)
target_link_libraries(tMainWindowWheel PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowWheel COMMAND tMainWindowWheel)

# F11 片2(P42) 网络 URL 直接打开:MainWindow 端到端——菜单入口 + Q_INVOKABLE
# 下载→打开缝 + 粘贴识别网络链接 + 抢键让位。file:// 图片离线模拟远端。
add_executable(tMainWindowUrlOpen MainWindowUrlOpenTest.cpp)
target_link_libraries(tMainWindowUrlOpen PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowUrlOpen COMMAND tMainWindowUrlOpen)
# 剪贴板用例操作 QGuiApplication::clipboard():默认平台连系统剪贴板,
# 桌面上任意进程写剪贴板都会翻断言(实测 ~10% flaky);offscreen 平台
# 剪贴板进程内虚拟,与系统隔离(R1 期间随机红定位,与功能片无关)。
set_tests_properties(MainWindowUrlOpen PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# B2 跨层放映通道:slideshow.requested 事件 → MainWindow 起放映窗。
add_executable(tSlideshowRequestE2E SlideshowRequestE2ETest.cpp)
target_link_libraries(tSlideshowRequestE2E PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_test(NAME SlideshowRequestE2E COMMAND tSlideshowRequestE2E)

# C2 相似排序:dHash/汉明/贪心聚拢纯函数(GUILESS)。
add_executable(tSimilaritySort
    SimilaritySortTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SimilaritySort.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SimilaritySort.h
)
target_include_directories(tSimilaritySort PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tSimilaritySort PRIVATE janus::janus-core Qt6::Gui Qt6::Test)
add_test(NAME SimilaritySort COMMAND tSimilaritySort)

# A4 检查更新:file:// 清单模拟端点(更高版本/同低版本/损坏与缺失)。
add_executable(tUpdateChecker
    UpdateCheckerTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/UpdateChecker.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/UpdateChecker.h
)
target_include_directories(tUpdateChecker PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tUpdateChecker PRIVATE
    Qt6::Widgets Qt6::Network Qt6::Test)
add_test(NAME UpdateChecker COMMAND tUpdateChecker)

add_executable(tUpdateInstaller
    UpdateInstallerTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/UpdateInstaller.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/UpdateInstaller.h
)
target_include_directories(tUpdateInstaller PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_compile_definitions(tUpdateInstaller PRIVATE
    JANUS_UPDATE_PUBLISHER="JanusPic")
target_link_libraries(tUpdateInstaller PRIVATE
    Qt6::Concurrent Qt6::Network Qt6::Test janus-base)
if(WIN32)
    target_link_libraries(tUpdateInstaller PRIVATE wintrust crypt32 version)
endif()
add_test(NAME UpdateInstaller COMMAND tUpdateInstaller)

add_executable(tCommandLine
    CommandLineTest.cpp
    ${CMAKE_SOURCE_DIR}/app/src/CommandLine.cpp
    ${CMAKE_SOURCE_DIR}/app/src/CommandLine.h)
target_include_directories(tCommandLine PRIVATE ${CMAKE_SOURCE_DIR}/app/src)
target_link_libraries(tCommandLine PRIVATE Qt6::Core Qt6::Test)
add_test(NAME CommandLine COMMAND tCommandLine)

# F11 片1(P42) 网络 URL 直接打开:UrlImageFetcher 下载核心。file:// 本地图片
# 模拟远端(先例 tUpdateChecker),直接编入 ui 私有源;Qt6::Network 提供 NAM,
# QT_PLUGIN_PATH 供 QImageReader 的 jpeg 等格式插件解码。
add_executable(tUrlImageFetcher
    UrlImageFetcherTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/UrlImageFetcher.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/UrlImageFetcher.h
)
target_include_directories(tUrlImageFetcher PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tUrlImageFetcher PRIVATE
    Qt6::Gui Qt6::Network Qt6::Test)
add_test(NAME UrlImageFetcher COMMAND tUrlImageFetcher)
set_tests_properties(UrlImageFetcher PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# F11 片1(P42) 打开网络图片对话框:输入态契约(objectName/即时校验/粘贴/
# 预填/Enter)。直接编入私有源;IconRepository 为导出头,静态编译需
# STATIC_DEFINE;Qt6::Svg 供图标渲染。
add_executable(tOpenUrlDialog
    OpenUrlDialogTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/UrlOpenDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/UrlOpenDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/UrlImageFetcher.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp
)
target_include_directories(tOpenUrlDialog PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/ui/include
    ${CMAKE_BINARY_DIR}/ui/include)
target_compile_definitions(tOpenUrlDialog PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_link_libraries(tOpenUrlDialog PRIVATE
    janus::janus-core Qt6::Widgets Qt6::Network Qt6::Svg Qt6::Test)
add_test(NAME OpenUrlDialog COMMAND tOpenUrlDialog)
set_tests_properties(OpenUrlDialog PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# F34 片1(P55/P56)默认查看器引导:文件关联纯核心——格式目录/关联状态纯逻辑
# (跨平台严格)+ 注销全部关联(注入注册表根)+ DefaultAppProbe COM 冒烟(Win)。
# 直编 ui 私有源(先例 tWallpaperSetter);GUILESS(仅 Qt6::Core),Win 链 COM/shell。
add_executable(tFileAssociation
    FileAssociationTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FileAssociation.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FileAssociation.h)
target_include_directories(tFileAssociation PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tFileAssociation PRIVATE Qt6::Core Qt6::Test)
if(WIN32)
    target_link_libraries(tFileAssociation PRIVATE ole32 shell32 shlwapi)
endif()
add_test(NAME FileAssociation COMMAND tFileAssociation)

# A5 删除管线:永久删除路径的导航跳邻/清空回欢迎屏/无文档禁用。
add_executable(tDeletePipelineE2E DeletePipelineE2ETest.cpp)
target_link_libraries(tDeletePipelineE2E PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME DeletePipelineE2E COMMAND tDeletePipelineE2E)

# 主界面集成:定制状态栏装入 + 缩放% 接线(链 janus-ui,经 objectName/子标签断言)。
add_executable(tMainWindowStatusBar MainWindowStatusBarTest.cpp)
target_link_libraries(tMainWindowStatusBar PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowStatusBar COMMAND tMainWindowStatusBar)

# 主界面集成:查找模式分段控件(替换下拉)+ 配置持久化/恢复。
add_executable(tMainWindowFindBar MainWindowFindBarTest.cpp)
target_link_libraries(tMainWindowFindBar PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowFindBar COMMAND tMainWindowFindBar)

# 设计稿 B2-04 菜单栏 / B2-05 查找文件名栏:菜单次序与子菜单、菜单栏不画图标(直编
# MenuBarMenu 验样式选项)、插件命令落点、主题子菜单;查找栏浮在画布顶上、上一个 / 下一个。
add_executable(tMainWindowMenuBar MainWindowMenuBarTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/MenuBarMenu.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/MenuBarMenu.h)
target_include_directories(tMainWindowMenuBar PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tMainWindowMenuBar PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowMenuBar COMMAND tMainWindowMenuBar)

# 设计稿 B2-08 全屏:控制条落位、自动收起 / 底部唤回、进入提示、查找栏让位。
add_executable(tMainWindowFullScreen MainWindowFullScreenTest.cpp)
target_link_libraries(tMainWindowFullScreen PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowFullScreen COMMAND tMainWindowFullScreen)

# 设计稿 B2-12:无边框主窗口的非客户区命中判定(纯函数,离屏)。
add_executable(tTitleBarHitTest TitleBarHitTestTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/TitleBarHitTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/TitleBarHitTest.h)
target_include_directories(tTitleBarHitTest PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tTitleBarHitTest PRIVATE Qt6::Core Qt6::Test)
add_test(NAME TitleBarHitTest COMMAND tTitleBarHitTest)
set_tests_properties(TitleBarHitTest PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# B2-12 Windows 11 贴靠布局:真实窗口(windows 平台,同 D3D11 用例)上给自己的 HWND 发
# WM_NCHITTEST / 非客户区鼠标消息,不注入系统输入。
if(WIN32)
    add_executable(tMainWindowSnapLayout MainWindowSnapLayoutTest.cpp)
    target_link_libraries(tMainWindowSnapLayout PRIVATE
        janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
    add_test(NAME MainWindowSnapLayout COMMAND tMainWindowSnapLayout)
    set_tests_properties(MainWindowSnapLayout PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:windows;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
endif()

# 主界面集成:缩略图坞控制条尺寸步进器,启动同步 + 驱动真实缩略图网格。
add_executable(tMainWindowDock MainWindowDockTest.cpp)
target_link_libraries(tMainWindowDock PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowDock COMMAND tMainWindowDock)

# 主界面集成:顶栏品牌徽标(菜单栏左角)等定制外壳。
add_executable(tMainWindowChrome MainWindowChromeTest.cpp)
target_link_libraries(tMainWindowChrome PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowChrome COMMAND tMainWindowChrome)

# P25 字号缩放回归:QSS 字号随 ui/appearance/fontScale 缩放,启动/滑块/存活
# 部件三路径(全局 QSS 曾钉死 13px 令滑块 no-op,真机截图实证后修复)。
add_executable(tMainWindowFontScale MainWindowFontScaleTest.cpp)
target_link_libraries(tMainWindowFontScale PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowFontScale COMMAND tMainWindowFontScale)

add_executable(tSortingPluginUi SortingPluginUiTest.cpp)
target_link_libraries(tSortingPluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tSortingPluginUi sorting)
add_test(NAME SortingPluginUi COMMAND tSortingPluginUi)

# T11 片0:imgkernel 自研算法核(静态库)——枚举/支撑半径/Nearest floor 口径契约。
# T12:加 src 私有 include——internal 并行决策缝(plannedChunks)直测,不进公共面。
add_executable(tImgKernel ImgKernelTest.cpp)
target_link_libraries(tImgKernel PRIVATE janus::imgkernel Qt6::Test)
target_include_directories(tImgKernel PRIVATE ${CMAKE_SOURCE_DIR}/libs/imgkernel/src)
add_test(NAME ImgKernel COMMAND tImgKernel)
set_tests_properties(ImgKernel PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# P11 GeometryEngine：插件私有纯函数，直接编译源文件;T11:任意角旋转走
# janus::imgkernel(OpenCV 已退场,全配置可用)。
add_executable(tGeometryEngine
    GeometryEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/GeometryEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/GeometryEngine.h
)
target_include_directories(tGeometryEngine PRIVATE ${CMAKE_SOURCE_DIR}/plugins/geometry/src)
target_link_libraries(tGeometryEngine PRIVATE janus::imgkernel
    janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)   # 16i:core 精度工具
add_test(NAME GeometryEngine COMMAND tGeometryEngine)
set_tests_properties(GeometryEngine PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 裁剪/旋转工作台纯逻辑模型：编译模型 + 引擎源文件;T11:任意角合成走
# janus::imgkernel,supported() 恒真分支由既有用例自然覆盖全功能路径。
add_executable(tCropRotateModel
    CropRotateModelTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/CropRotateModel.cpp
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/CropRotateModel.h
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/GeometryEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/GeometryEngine.h
)
target_include_directories(tCropRotateModel PRIVATE ${CMAKE_SOURCE_DIR}/plugins/geometry/src)
target_link_libraries(tCropRotateModel PRIVATE janus::imgkernel
    janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)   # 16i:引擎依赖 core 精度工具
add_test(NAME CropRotateModel COMMAND tCropRotateModel)
set_tests_properties(CropRotateModel PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 裁剪/旋转工作台视图：对话框 + 画布 + 模型 + 引擎源直接编译；驱动控件断言模型/结果。
add_executable(tCropRotateDialog
    CropRotateDialogTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/CropRotateDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/CropRotateDialog.h
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/CropRotateModel.cpp
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/CropRotateModel.h
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/GeometryEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/GeometryEngine.h
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/CropRotateOperation.cpp   # B7-T4 可重调操作
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/CropRotateOperation.h
)
target_include_directories(tCropRotateDialog PRIVATE ${CMAKE_SOURCE_DIR}/plugins/geometry/src)
target_link_libraries(tCropRotateDialog PRIVATE janus::imgkernel
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)   # 16i;T11 imgkernel;B6-05 编辑模板套件
add_test(NAME CropRotateDialog COMMAND tCropRotateDialog)
set_tests_properties(CropRotateDialog PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# P11 几何变换插件端到端：装载真实插件 DLL，旋转/翻转/撤销/重做经
# IImageEditUiService 像素级断言。
add_executable(tGeometryPluginUi GeometryPluginUiTest.cpp)
target_link_libraries(tGeometryPluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tGeometryPluginUi geometry)
add_test(NAME GeometryPluginUi COMMAND tGeometryPluginUi)

# P12 ResizeEngine：插件私有纯函数，直接编译源文件;T11:插值核走
# janus::imgkernel(OpenCV 已退场,全配置同一实现)。
add_executable(tResizeEngine
    ResizeEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/resize/src/ResizeEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/resize/src/ResizeEngine.h
)
target_include_directories(tResizeEngine PRIVATE ${CMAKE_SOURCE_DIR}/plugins/resize/src)
target_link_libraries(tResizeEngine PRIVATE janus::imgkernel
    janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)   # 16i:core 精度工具
add_test(NAME ResizeEngine COMMAND tResizeEngine)
set_tests_properties(ResizeEngine PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

add_executable(tResizeExportArtifact
    ResizeExportArtifactTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/resize/src/EncodedArtifact.cpp
    ${CMAKE_SOURCE_DIR}/plugins/resize/src/EncodedArtifact.h
    ${CMAKE_SOURCE_DIR}/plugins/resize/src/ResizeExportWorker.cpp
    ${CMAKE_SOURCE_DIR}/plugins/resize/src/ResizeExportWorker.h
    ${CMAKE_SOURCE_DIR}/plugins/resize/src/ResizeEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/resize/src/ResizeEngine.h
)
target_include_directories(tResizeExportArtifact PRIVATE ${CMAKE_SOURCE_DIR}/plugins/resize/src)
target_link_libraries(tResizeExportArtifact PRIVATE janus::imgkernel
    janus::janus-core janus::janus-base Qt6::Gui Qt6::Concurrent Qt6::Test)
add_test(NAME ResizeExportArtifact COMMAND tResizeExportArtifact)
set_tests_properties(ResizeExportArtifact PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# T11 片8:过渡期对照层 tAlgoParity 已随 OpenCV 退场删除,五算法点
# A/B 数据留档 docs/perf/2026-07-10-opencv-replacement-ab.md。

# P22 ConvertEngine：格式转换/RAW 冲洗引擎，直接编译源文件（不带 LibRaw，
# 覆盖 loadRawFullSize 降级路径与扩展名判定；LibRaw 全尺寸解码无 RAW
# fixture 可用，属未覆盖生产路径——改动 LibRaw 调用时需人工验证）。
add_executable(tConvertEngine
    ConvertEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/convert/src/ConvertEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/convert/src/ConvertEngine.h
)
target_include_directories(tConvertEngine PRIVATE ${CMAKE_SOURCE_DIR}/plugins/convert/src)
# 16f:引擎行级归一化读写与位深分派用 janus::core 精度工具。
target_link_libraries(tConvertEngine PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)
add_test(NAME ConvertEngine COMMAND tConvertEngine)
set_tests_properties(ConvertEngine PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# P19 FilterLooks：设计 22 款风格表/分类元数据/颗粒暗角，直接编译源文件。
add_executable(tFilterLooks
    FilterLooksTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/filters/src/FilterPresets.cpp
    ${CMAKE_SOURCE_DIR}/plugins/filters/src/FilterPresets.h
)
target_include_directories(tFilterLooks PRIVATE ${CMAKE_SOURCE_DIR}/plugins/filters/src)
target_link_libraries(tFilterLooks PRIVATE Qt6::Gui Qt6::Test)
add_test(NAME FilterLooks COMMAND tFilterLooks)
set_tests_properties(FilterLooks PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# P20 BatchEngine：批处理流水线/命名模板/冲突策略/输出编码，直接编译源文件
# （服务指针全空走降级路径；真服务链路经插件 DLL 在 UI 测试覆盖）。
add_executable(tBatchEngine
    BatchEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/batch/src/BatchEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/batch/src/BatchEngine.h
)
target_include_directories(tBatchEngine PRIVATE
    ${CMAKE_SOURCE_DIR}/plugins/batch/src
    ${CMAKE_SOURCE_DIR}/plugin-sdk/include)
target_link_libraries(tBatchEngine PRIVATE janus::janus-core Qt6::Gui Qt6::Test)
add_test(NAME BatchEngine COMMAND tBatchEngine)
set_tests_properties(BatchEngine PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

# P12 缩放插件端到端：装载真实插件 DLL，IResizeService + 对话框宽高联动缩放。
add_executable(tResizePluginUi ResizePluginUiTest.cpp)
target_link_libraries(tResizePluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tResizePluginUi resize)
add_test(NAME ResizePluginUi COMMAND tResizePluginUi)

# P20 批处理插件端到端：装载全部插件 DLL（流水线服务来自兄弟插件）→
# 队列 → 默认流水线 → 处理 → 输出落盘 + 完成计数 + 自动改名冲突。
add_executable(tBatchPluginUi BatchPluginUiTest.cpp)
target_link_libraries(tBatchPluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tBatchPluginUi batch resize filters watermark frame auto-enhance)
add_test(NAME BatchPluginUi COMMAND tBatchPluginUi)

# P22 格式转换插件端到端：装载真实插件 DLL，预设 chip 联动 → 位深随格式
# 校正 → 冲洗导出写盘 + 配方 sidecar。
add_executable(tConvertPluginUi ConvertPluginUiTest.cpp)
target_link_libraries(tConvertPluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tConvertPluginUi convert)
add_test(NAME ConvertPluginUi COMMAND tConvertPluginUi)
# 真RAW门控用例(JANUS_REAL_RAW_DIR)依赖进程级硬超时兜底:LibRaw 卡死时
# 析构的 waitForFinished 无期限,唯有 ctest TIMEOUT 能强杀(确认轮高1)。
set_tests_properties(ConvertPluginUi PROPERTIES TIMEOUT 900)

# F07 片3 图片转 PDF 插件端到端：装载真实插件 DLL → 命令弹框 → 注入 → 导出。
add_executable(tImageToPdfPluginUi ImageToPdfPluginUiTest.cpp)
target_link_libraries(tImageToPdfPluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tImageToPdfPluginUi image-to-pdf)
add_test(NAME ImageToPdfPluginUi COMMAND tImageToPdfPluginUi)
set_tests_properties(ImageToPdfPluginUi PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# P13 调色插件端到端：装载真实插件 DLL，滑杆 → 确认应用 → 复位 no-op。
add_executable(tColorAdjustPluginUi ColorAdjustPluginUiTest.cpp)
target_link_libraries(tColorAdjustPluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tColorAdjustPluginUi color-adjust)
add_test(NAME ColorAdjustPluginUi COMMAND tColorAdjustPluginUi)

# 片G2(F05/P29) 调色板插件端到端:装载真实插件 DLL,提取主色 + 复制 + 导出色卡入口。
add_executable(tPalettePluginUi PalettePluginUiTest.cpp)
target_link_libraries(tPalettePluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tPalettePluginUi palette)
add_test(NAME PalettePluginUi COMMAND tPalettePluginUi)

# P13 切片 3：HistogramWidget 显示控件（in-process 编译，含 moc）。
add_executable(tHistogramWidget
    HistogramWidgetTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/HistogramWidget.cpp
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/HistogramWidget.h
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/Histogram.cpp
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/Histogram.h
)
target_include_directories(tHistogramWidget PRIVATE ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src)
target_link_libraries(tHistogramWidget PRIVATE Qt6::Widgets Qt6::Test)
add_test(NAME HistogramWidget COMMAND tHistogramWidget)

# P14 自动增强插件端到端：装载真实插件 DLL，IAutoEnhanceService + 灰世界中和。
add_executable(tAutoEnhancePluginUi AutoEnhancePluginUiTest.cpp)
target_link_libraries(tAutoEnhancePluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tAutoEnhancePluginUi auto-enhance)
add_test(NAME AutoEnhancePluginUi COMMAND tAutoEnhancePluginUi)

# P15 马赛克插件端到端：装载真实插件 DLL，框选黑块 + 撤销。
add_executable(tMosaicPluginUi MosaicPluginUiTest.cpp)
target_link_libraries(tMosaicPluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tMosaicPluginUi mosaic)
add_test(NAME MosaicPluginUi COMMAND tMosaicPluginUi)

# P16 水印插件端到端：装载真实插件 DLL，IWatermarkService + 文字水印对话框。
add_executable(tWatermarkPluginUi WatermarkPluginUiTest.cpp)
target_link_libraries(tWatermarkPluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tWatermarkPluginUi watermark)
add_test(NAME WatermarkPluginUi COMMAND tWatermarkPluginUi)

# P18 边框插件端到端：装载真实插件 DLL，IFrameService + 对话框四边加框。
add_executable(tFramePluginUi FramePluginUiTest.cpp)
target_link_libraries(tFramePluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tFramePluginUi frame)
add_test(NAME FramePluginUi COMMAND tFramePluginUi)

# B7-T6 镜头校正:引擎(直接编译,读仓库里固定的 lensfun 库)与插件端到端。
add_executable(tLensCorrection LensCorrectionTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/lens-correction/src/LensDatabase.cpp
    ${CMAKE_SOURCE_DIR}/plugins/lens-correction/src/LensCorrection.cpp)
target_include_directories(tLensCorrection PRIVATE ${CMAKE_SOURCE_DIR}/plugins/lens-correction/src)
target_compile_definitions(tLensCorrection PRIVATE
    JANUS_LENSFUN_DIR="${CMAKE_SOURCE_DIR}/plugins/lens-correction/data/lensfun")
target_link_libraries(tLensCorrection PRIVATE Qt6::Gui Qt6::Concurrent Qt6::Test)
add_test(NAME LensCorrection COMMAND tLensCorrection)

add_executable(tLensDialog LensDialogTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/lens-correction/src/LensDatabase.cpp
    ${CMAKE_SOURCE_DIR}/plugins/lens-correction/src/LensCorrection.cpp
    ${CMAKE_SOURCE_DIR}/plugins/lens-correction/src/LensOperation.cpp
    ${CMAKE_SOURCE_DIR}/plugins/lens-correction/src/LensDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/lens-correction/src/LensDialog.h)
target_include_directories(tLensDialog PRIVATE ${CMAKE_SOURCE_DIR}/plugins/lens-correction/src)
file(GLOB _test_lensfun_xml "${CMAKE_SOURCE_DIR}/plugins/lens-correction/data/lensfun/*.xml")
qt_add_resources(tLensDialog "test_lensfun_db" PREFIX "/lensfun"
    BASE "${CMAKE_SOURCE_DIR}/plugins/lens-correction/data/lensfun" FILES ${_test_lensfun_xml})
target_link_libraries(tLensDialog PRIVATE janus::janus-ui Qt6::Widgets Qt6::Concurrent Qt6::Test)
add_test(NAME LensDialog COMMAND tLensDialog)

add_executable(tLensPluginUi LensPluginUiTest.cpp)
target_include_directories(tLensPluginUi PRIVATE ${CMAKE_SOURCE_DIR}/plugins/lens-correction/src)
target_link_libraries(tLensPluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tLensPluginUi lens-correction)
add_test(NAME LensPluginUi COMMAND tLensPluginUi)

# P19 滤镜插件端到端：装载真实插件 DLL，IFilterService + 滤镜库对话框灰度化。
add_executable(tFiltersPluginUi FiltersPluginUiTest.cpp)
target_link_libraries(tFiltersPluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tFiltersPluginUi filters)
add_test(NAME FiltersPluginUi COMMAND tFiltersPluginUi)

# P20 红眼插件端到端：装载真实插件 DLL，框选去红 + 撤销。
add_executable(tRedEyePluginUi RedEyePluginUiTest.cpp)
target_link_libraries(tRedEyePluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tRedEyePluginUi redeye)
add_test(NAME RedEyePluginUi COMMAND tRedEyePluginUi)

# P21 MagnifierWidget：浮窗渲染（in-process 编译，含 moc）。
add_executable(tMagnifierWidget
    MagnifierWidgetTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/magnifier/src/MagnifierWidget.cpp
    ${CMAKE_SOURCE_DIR}/plugins/magnifier/src/MagnifierWidget.h
    ${CMAKE_SOURCE_DIR}/plugins/magnifier/src/MagnifierEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/magnifier/src/MagnifierEngine.h
)
target_include_directories(tMagnifierWidget PRIVATE ${CMAKE_SOURCE_DIR}/plugins/magnifier/src)
target_link_libraries(tMagnifierWidget PRIVATE Qt6::Widgets Qt6::Test)
add_test(NAME MagnifierWidget COMMAND tMagnifierWidget)

# P21 放大镜插件端到端：装载真实插件 DLL，开关 + 按住左键弹浮窗。
add_executable(tMagnifierPluginUi MagnifierPluginUiTest.cpp)
target_link_libraries(tMagnifierPluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tMagnifierPluginUi magnifier)
add_test(NAME MagnifierPluginUi COMMAND tMagnifierPluginUi)

# P21 MagnifierEngine：放大镜渲染（逆向采样 + 圆/方），插件私有，直接编译源文件。
add_executable(tMagnifierEngine
    MagnifierEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/magnifier/src/MagnifierEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/magnifier/src/MagnifierEngine.h
)
target_include_directories(tMagnifierEngine PRIVATE ${CMAKE_SOURCE_DIR}/plugins/magnifier/src)
target_link_libraries(tMagnifierEngine PRIVATE Qt6::Gui Qt6::Test)
add_test(NAME MagnifierEngine COMMAND tMagnifierEngine)
set_tests_properties(MagnifierEngine PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# P20 RedEyeEngine：红眼修正（HSV 红检测 + 圆形区域），插件私有，直接编译源文件。
add_executable(tRedEyeEngine
    RedEyeEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/redeye/src/RedEyeEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/redeye/src/RedEyeEngine.h
)
target_include_directories(tRedEyeEngine PRIVATE ${CMAKE_SOURCE_DIR}/plugins/redeye/src)
target_link_libraries(tRedEyeEngine PRIVATE Qt6::Gui Qt6::Test)
add_test(NAME RedEyeEngine COMMAND tRedEyeEngine)
set_tests_properties(RedEyeEngine PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# P19 Lut3D：滤镜库 3D LUT（.cube 解析 + 三线性插值），插件私有，直接编译源文件。
add_executable(tLut3D
    Lut3DTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/filters/src/Lut3D.cpp
    ${CMAKE_SOURCE_DIR}/plugins/filters/src/Lut3D.h
)
target_include_directories(tLut3D PRIVATE ${CMAKE_SOURCE_DIR}/plugins/filters/src)
# 16g:引擎行级归一化读写用 janus::core 精度工具。
target_link_libraries(tLut3D PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)
add_test(NAME Lut3D COMMAND tLut3D)
set_tests_properties(Lut3D PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# P18 FrameEngine：插件私有纯函数，直接编译源文件（四边边框/渐变/caption）。
add_executable(tFrameEngine
    FrameEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/frame/src/FrameEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/frame/src/FrameEngine.h
)
target_include_directories(tFrameEngine PRIVATE ${CMAKE_SOURCE_DIR}/plugins/frame/src)
target_link_libraries(tFrameEngine PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)   # 16h:引擎依赖 core 精度工具
add_test(NAME FrameEngine COMMAND tFrameEngine)
set_tests_properties(FrameEngine PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# P17 标注插件端到端：装载真实插件 DLL，框选矩形标注 + 撤销。
add_executable(tAnnotationPluginUi AnnotationPluginUiTest.cpp)
target_link_libraries(tAnnotationPluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tAnnotationPluginUi annotation)
add_test(NAME AnnotationPluginUi COMMAND tAnnotationPluginUi)

# P17 标注文档：插件私有矢量模型 + 扁平化渲染，直接编译源文件。
add_executable(tAnnotationDoc
    AnnotationDocTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/annotation/src/AnnotationDoc.cpp
    ${CMAKE_SOURCE_DIR}/plugins/annotation/src/AnnotationDoc.h
)
target_include_directories(tAnnotationDoc PRIVATE ${CMAKE_SOURCE_DIR}/plugins/annotation/src)
target_link_libraries(tAnnotationDoc PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)   # 16h
add_test(NAME AnnotationDoc COMMAND tAnnotationDoc)
set_tests_properties(AnnotationDoc PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 标注工作台视图：对话框 + 画布 + 文档源直接编译；驱动控件断言画布/文档/结果。
add_executable(tAnnotationDialog
    AnnotationDialogTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/annotation/src/AnnotationDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/annotation/src/AnnotationDialog.h
    ${CMAKE_SOURCE_DIR}/plugins/annotation/src/AnnotationCanvas.cpp
    ${CMAKE_SOURCE_DIR}/plugins/annotation/src/AnnotationCanvas.h
    ${CMAKE_SOURCE_DIR}/plugins/annotation/src/AnnotationDoc.cpp
    ${CMAKE_SOURCE_DIR}/plugins/annotation/src/AnnotationDoc.h
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h
)
target_include_directories(tAnnotationDialog PRIVATE ${CMAKE_SOURCE_DIR}/plugins/annotation/src
    ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include)
target_compile_definitions(tAnnotationDialog PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_link_libraries(tAnnotationDialog PRIVATE janus::janus-core janus::janus-base Qt6::Widgets Qt6::Svg Qt6::Test)   # 16h
add_test(NAME AnnotationDialog COMMAND tAnnotationDialog)
set_tests_properties(AnnotationDialog PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 标注画布交互：编译画布 + 文档源；驱动鼠标断言文档内容（offscreen）。
add_executable(tAnnotationCanvas
    AnnotationCanvasTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/annotation/src/AnnotationCanvas.cpp
    ${CMAKE_SOURCE_DIR}/plugins/annotation/src/AnnotationCanvas.h
    ${CMAKE_SOURCE_DIR}/plugins/annotation/src/AnnotationDoc.cpp
    ${CMAKE_SOURCE_DIR}/plugins/annotation/src/AnnotationDoc.h
)
target_include_directories(tAnnotationCanvas PRIVATE ${CMAKE_SOURCE_DIR}/plugins/annotation/src)
target_link_libraries(tAnnotationCanvas PRIVATE janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)   # 16h
add_test(NAME AnnotationCanvas COMMAND tAnnotationCanvas)
set_tests_properties(AnnotationCanvas PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# P16 WatermarkEngine：插件私有纯函数，直接编译源文件（九宫格/不透明度/平铺/文字）。
add_executable(tWatermarkEngine
    WatermarkEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/watermark/src/WatermarkEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/watermark/src/WatermarkEngine.h
)
target_include_directories(tWatermarkEngine PRIVATE ${CMAKE_SOURCE_DIR}/plugins/watermark/src)
target_link_libraries(tWatermarkEngine PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)   # 16h
add_test(NAME WatermarkEngine COMMAND tWatermarkEngine)
set_tests_properties(WatermarkEngine PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# P15 MosaicEngine：插件私有纯函数，直接编译源文件（像素块/高斯/黑块）。
add_executable(tMosaicEngine
    MosaicEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicEngine.h
)
target_include_directories(tMosaicEngine PRIVATE ${CMAKE_SOURCE_DIR}/plugins/mosaic/src)
# 16g:引擎位深分派与行级混合用 janus::core 精度工具。
target_link_libraries(tMosaicEngine PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)
add_test(NAME MosaicEngine COMMAND tMosaicEngine)
set_tests_properties(MosaicEngine PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 马赛克工作台纯逻辑模型：编译模型 + 引擎源文件（纯 Qt，不依赖 OpenCV）。
add_executable(tMosaicModel
    MosaicModelTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicModel.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicModel.h
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicEngine.h
)
target_include_directories(tMosaicModel PRIVATE ${CMAKE_SOURCE_DIR}/plugins/mosaic/src)
target_link_libraries(tMosaicModel PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)   # 16g:引擎依赖 core 精度工具
add_test(NAME MosaicModel COMMAND tMosaicModel)
set_tests_properties(MosaicModel PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 马赛克工作台视图：对话框 + 画布 + 模型 + 引擎源直接编译；驱动控件/鼠标断言模型/结果。
add_executable(tMosaicDialog
    MosaicDialogTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicDialog.h
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicModel.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicModel.h
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicEngine.h
)
target_include_directories(tMosaicDialog PRIVATE ${CMAKE_SOURCE_DIR}/plugins/mosaic/src
    ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include)
# B4-04 起面板用图标库(与标注工作台同法静态编入)。
target_sources(tMosaicDialog PRIVATE ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h)
target_compile_definitions(tMosaicDialog PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_link_libraries(tMosaicDialog PRIVATE janus::janus-core janus::janus-base Qt6::Widgets Qt6::Svg Qt6::Test)   # 16g:引擎依赖 core 精度工具
add_test(NAME MosaicDialog COMMAND tMosaicDialog)
set_tests_properties(MosaicDialog PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 片10a ColorAdjustDialog 三态对比+撤销重做:插件私有对话框直接编译。
add_executable(tColorAdjustDialog
    ColorAdjustDialogTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/ColorAdjustDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/ColorAdjustDialog.h
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/ColorAdjustEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/ColorAdjustEngine.h
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/CurveEditor.cpp
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/CurveEditor.h
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/Histogram.cpp
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/Histogram.h
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/HistogramWidget.cpp
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/HistogramWidget.h
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/ColorAdjustOperation.cpp   # B7-T4 可重调操作
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/ColorAdjustOperation.h
)
target_include_directories(tColorAdjustDialog PRIVATE ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src)
# 16e:引擎/对话框用 janus::core 精度工具(isDeepColor 分派/预览降 8)。
target_link_libraries(tColorAdjustDialog PRIVATE janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)   # B6-03 编辑模板套件
add_test(NAME ColorAdjustDialog COMMAND tColorAdjustDialog)
set_tests_properties(ColorAdjustDialog PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 片7 NavigationHistory 导航历史双栈(纯头文件类)。
add_executable(tNavigationHistory NavigationHistoryTest.cpp)
target_include_directories(tNavigationHistory PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tNavigationHistory PRIVATE Qt6::Core Qt6::Test)
add_test(NAME NavigationHistory COMMAND tNavigationHistory)
set_tests_properties(NavigationHistory PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 片6 WatermarkDialog 拖拽微调(offset 换算/锚点复位):插件私有对话框直接编译。
add_executable(tWatermarkDialog
    WatermarkDialogTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/watermark/src/WatermarkDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/watermark/src/WatermarkDialog.h
    ${CMAKE_SOURCE_DIR}/plugins/watermark/src/WatermarkEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/watermark/src/WatermarkEngine.h
)
target_include_directories(tWatermarkDialog PRIVATE ${CMAKE_SOURCE_DIR}/plugins/watermark/src)
target_link_libraries(tWatermarkDialog PRIVATE janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)   # 16h;B6-07 编辑模板套件
add_test(NAME WatermarkDialog COMMAND tWatermarkDialog)
set_tests_properties(WatermarkDialog PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 片5 FilterDialog 底栏(重置全部/应用并另存为):插件私有对话框直接编译。
add_executable(tFilterDialog
    FilterDialogTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/filters/src/FilterDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/filters/src/FilterDialog.h
    ${CMAKE_SOURCE_DIR}/plugins/filters/src/FilterPresets.cpp
    ${CMAKE_SOURCE_DIR}/plugins/filters/src/FilterPresets.h
)
target_include_directories(tFilterDialog PRIVATE ${CMAKE_SOURCE_DIR}/plugins/filters/src)
target_link_libraries(tFilterDialog PRIVATE janus::janus-ui janus::janus-core Qt6::Widgets Qt6::Test)   # B6-04 编辑模板套件
add_test(NAME FilterDialog COMMAND tFilterDialog)
set_tests_properties(FilterDialog PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# P14 AutoEnhanceEngine：插件私有纯函数，直接编译源文件;T11:CLAHE/SSR
# 走 janus::imgkernel(OpenCV 已退场,三策略全配置可用)。
add_executable(tAutoEnhanceEngine
    AutoEnhanceEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/auto-enhance/src/AutoEnhanceEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/auto-enhance/src/AutoEnhanceEngine.h
)
target_include_directories(tAutoEnhanceEngine PRIVATE ${CMAKE_SOURCE_DIR}/plugins/auto-enhance/src)
target_link_libraries(tAutoEnhanceEngine PRIVATE janus::imgkernel Qt6::Gui Qt6::Test)
add_test(NAME AutoEnhanceEngine COMMAND tAutoEnhanceEngine)
set_tests_properties(AutoEnhanceEngine PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 片H1(F09/P26) SliceEngine:长图分割切点(等分/高度上限)+ 全宽裁切,插件私有,直接编译源。
add_executable(tSliceEngine
    SliceEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/long-image-split/src/SliceEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/long-image-split/src/SliceEngine.h
)
target_include_directories(tSliceEngine PRIVATE ${CMAKE_SOURCE_DIR}/plugins/long-image-split/src)
target_link_libraries(tSliceEngine PRIVATE Qt6::Gui Qt6::Test)
add_test(NAME SliceEngine COMMAND tSliceEngine)
set_tests_properties(SliceEngine PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 片I1(F10/P27) CollageEngine:横/竖/网格 QPainter 合成(间距+底色),插件私有,直接编译源。
add_executable(tCollageEngine
    CollageEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/collage/src/CollageEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/collage/src/CollageEngine.h
)
target_include_directories(tCollageEngine PRIVATE ${CMAKE_SOURCE_DIR}/plugins/collage/src)
target_link_libraries(tCollageEngine PRIVATE Qt6::Gui Qt6::Test)
add_test(NAME CollageEngine COMMAND tCollageEngine)
set_tests_properties(CollageEngine PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 片I2(F10/P27) 图片拼接对话框:布局/间距→合成尺寸 + QuickSaver 导出。直接编译对话框+引擎源。
add_executable(tCollageDialog
    CollageDialogTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/collage/src/CollageDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/collage/src/CollageDialog.h
    ${CMAKE_SOURCE_DIR}/plugins/collage/src/CollageEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/collage/src/CollageEngine.h
)
target_include_directories(tCollageDialog PRIVATE ${CMAKE_SOURCE_DIR}/plugins/collage/src)
target_link_libraries(tCollageDialog PRIVATE janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Concurrent Qt6::Test)   # B9 输出工具套件
add_test(NAME CollageDialog COMMAND tCollageDialog)
set_tests_properties(CollageDialog PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 片I3(F10/P27) 图片拼接插件端到端:装载真实 DLL → 命令弹对话框 → 跨 DLL 验张数 + 真导出。
add_executable(tCollagePluginUi CollagePluginUiTest.cpp)
target_link_libraries(tCollagePluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tCollagePluginUi collage)
add_test(NAME CollagePluginUi COMMAND tCollagePluginUi)
set_tests_properties(CollagePluginUi PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 片H2(F09/P26) 长图分割对话框:策略/参数→切片数 + QuickSaver 批量导出。直接编译对话框+引擎源。
add_executable(tLongImageSplitDialog
    LongImageSplitDialogTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/long-image-split/src/LongImageSplitDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/long-image-split/src/LongImageSplitDialog.h
    ${CMAKE_SOURCE_DIR}/plugins/long-image-split/src/SliceEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/long-image-split/src/SliceEngine.h
)
target_include_directories(tLongImageSplitDialog PRIVATE ${CMAKE_SOURCE_DIR}/plugins/long-image-split/src)
target_link_libraries(tLongImageSplitDialog PRIVATE janus::janus-ui janus::janus-core Qt6::Widgets Qt6::Test)   # B9 输出工具套件
add_test(NAME LongImageSplitDialog COMMAND tLongImageSplitDialog)
set_tests_properties(LongImageSplitDialog PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 片H3(F09/P26) 长图分割插件端到端:装载真实插件 DLL → 命令弹对话框 → 控件/提示/导出入口通达。
add_executable(tLongImageSplitPluginUi LongImageSplitPluginUiTest.cpp)
target_link_libraries(tLongImageSplitPluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tLongImageSplitPluginUi long-image-split)
add_test(NAME LongImageSplitPluginUi COMMAND tLongImageSplitPluginUi)
set_tests_properties(LongImageSplitPluginUi PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 片G2(F05/P29) PaletteEngine:主色提取 + 色卡渲染,插件私有,直接编译源;
# T11:K-Means++ 走 janus::imgkernel(OpenCV 已退场,全配置同一实现)。
add_executable(tPaletteEngine
    PaletteEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/palette/src/PaletteEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/palette/src/PaletteEngine.h
)
target_include_directories(tPaletteEngine PRIVATE ${CMAKE_SOURCE_DIR}/plugins/palette/src)
target_link_libraries(tPaletteEngine PRIVATE janus::imgkernel Qt6::Gui Qt6::Test)
add_test(NAME PaletteEngine COMMAND tPaletteEngine)
set_tests_properties(PaletteEngine PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# T10.2 的 tOpenCvDelayLoad 已随 T11 片8 OpenCV 退场删除(delay-load
# 机制本身不复存在,验证模式经验留 [[msvc-delayload-verification-pattern]])。

# P13 切片 3：Histogram 分通道直方图（纯函数）。
add_executable(tHistogram
    HistogramTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/Histogram.cpp
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/Histogram.h
)
target_include_directories(tHistogram PRIVATE ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src)
target_link_libraries(tHistogram PRIVATE Qt6::Gui Qt6::Test)
add_test(NAME Histogram COMMAND tHistogram)
set_tests_properties(Histogram PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# P13 ColorAdjustEngine：插件私有纯函数，直接编译源文件（LUT 调色管线）。
add_executable(tColorAdjustEngine
    ColorAdjustEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/ColorAdjustEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/ColorAdjustEngine.h
)
target_include_directories(tColorAdjustEngine PRIVATE ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src)
# 16e:引擎 16-bit 分派用 janus::core 精度工具(isDeepColor/toWorkingFormat)。
target_link_libraries(tColorAdjustEngine PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)
add_test(NAME ColorAdjustEngine COMMAND tColorAdjustEngine)
set_tests_properties(ColorAdjustEngine PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# P08 KeybindingsStore：插件私有类，直接编译其源文件（覆盖/冲突/JSON/预设）。
add_executable(tKeybindingsStore
    KeybindingsStoreTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/keybindings/src/KeybindingsStore.cpp
    ${CMAKE_SOURCE_DIR}/plugins/keybindings/src/KeybindingsStore.h
    ${CMAKE_SOURCE_DIR}/plugins/keybindings/src/ShortcutBinding.cpp
    ${CMAKE_SOURCE_DIR}/plugins/keybindings/src/ShortcutBinding.h
)
target_include_directories(tKeybindingsStore PRIVATE ${CMAKE_SOURCE_DIR}/plugins/keybindings/src)
target_link_libraries(tKeybindingsStore PRIVATE
    janus::janus-plugin-sdk janus::janus-base Qt6::Core Qt6::Test)
add_test(NAME KeybindingsStore COMMAND tKeybindingsStore)
set_tests_properties(KeybindingsStore PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")

# B11-T2 升级后的快捷键冲突对话框。
add_executable(tShortcutUpdateDialog
    ShortcutUpdateDialogTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/keybindings/src/ShortcutUpdateDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/keybindings/src/ShortcutUpdateDialog.h
    ${CMAKE_SOURCE_DIR}/plugins/keybindings/src/KeybindingsStore.cpp
    ${CMAKE_SOURCE_DIR}/plugins/keybindings/src/ShortcutBinding.cpp)
target_include_directories(tShortcutUpdateDialog PRIVATE ${CMAKE_SOURCE_DIR}/plugins/keybindings/src)
target_link_libraries(tShortcutUpdateDialog PRIVATE
    janus::janus-plugin-sdk janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME ShortcutUpdateDialog COMMAND tShortcutUpdateDialog)
set_tests_properties(ShortcutUpdateDialog PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 命令注册表:注销通知契约(UI 层据此清理菜单项,插件卸载不残留)。
add_executable(tCommandRegistry CommandRegistryTest.cpp)
target_link_libraries(tCommandRegistry PRIVATE
    janus::janus-plugin-sdk Qt6::Core Qt6::Test)
add_test(NAME CommandRegistry COMMAND tCommandRegistry)
set_tests_properties(CommandRegistry PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")

# P08 切片 1：命令快捷键的配置覆盖与 keybindings.changed 总线重绑。
add_executable(tKeybindingsCore KeybindingsCoreTest.cpp)
target_link_libraries(tKeybindingsCore PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_test(NAME KeybindingsCore COMMAND tKeybindingsCore)

# P08 快捷键管理器端到端：装载真实插件 DLL，覆盖改键应用与冲突拒绝。
add_executable(tKeybindingsPluginUi KeybindingsPluginUiTest.cpp)
target_link_libraries(tKeybindingsPluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tKeybindingsPluginUi keybindings favorites)
add_test(NAME KeybindingsPluginUi COMMAND tKeybindingsPluginUi)

# P02 收藏插件端到端：装载真实插件 DLL，覆盖 F 键 toggle 与收藏夹对话框。
add_executable(tFavoritesPluginUi
    FavoritesPluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/favorites/src/FavoritesStore.cpp
    ${CMAKE_SOURCE_DIR}/plugins/favorites/src/FavoritesStore.h
)
target_include_directories(tFavoritesPluginUi PRIVATE ${CMAKE_SOURCE_DIR}/plugins/favorites/src)
target_link_libraries(tFavoritesPluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Sql Qt6::Test)
add_dependencies(tFavoritesPluginUi favorites)
add_test(NAME FavoritesPluginUi COMMAND tFavoritesPluginUi)

# AerialOverlay 是 ui/src 私有类，单测直接编译其源文件，避免对外暴露。
add_executable(tAerialOverlay
    AerialOverlayTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.h
)
target_include_directories(tAerialOverlay PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/core/include)
target_link_libraries(tAerialOverlay PRIVATE janus::janus-core Qt6::Widgets Qt6::Test)
add_test(NAME AerialOverlay COMMAND tAerialOverlay)

# ImageView 同为 ui/src 私有类，单测直接编译其源文件（连带 AerialOverlay 依赖）。
add_executable(tImageViewOrientation
    ImageViewOrientationTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PyramidRenderer.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PyramidRenderer.h
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.h
    ${CMAKE_SOURCE_DIR}/ui/src/FrameSequencePlayer.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FrameSequencePlayer.h
    ${CMAKE_SOURCE_DIR}/ui/src/AnimPlaybackController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AnimPlaybackController.h
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.h
    ${CMAKE_SOURCE_DIR}/ui/src/MagnifierPanel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SegmentedControl.cpp   # F04 片3:倍率分段
    ${CMAKE_SOURCE_DIR}/ui/src/MagnifierPanel.h
)
target_include_directories(tImageViewOrientation PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/core/include
    ${CMAKE_SOURCE_DIR}/plugin-sdk/include)
target_link_libraries(tImageViewOrientation PRIVATE janus::janus-core Qt6::Widgets Qt6::Test)
add_test(NAME ImageViewOrientation COMMAND tImageViewOrientation)

# A1 16-bit 管线(16d)· 高位深帧「源保留、显示降 8」(设计 D5)。
add_executable(tImageViewDeepColor
    ImageViewDeepColorTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PyramidRenderer.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PyramidRenderer.h
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.h
    ${CMAKE_SOURCE_DIR}/ui/src/FrameSequencePlayer.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FrameSequencePlayer.h
    ${CMAKE_SOURCE_DIR}/ui/src/AnimPlaybackController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AnimPlaybackController.h
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.h
    ${CMAKE_SOURCE_DIR}/ui/src/MagnifierPanel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SegmentedControl.cpp   # F04 片3:倍率分段
    ${CMAKE_SOURCE_DIR}/ui/src/MagnifierPanel.h
)
target_include_directories(tImageViewDeepColor PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/core/include
    ${CMAKE_SOURCE_DIR}/plugin-sdk/include)
target_link_libraries(tImageViewDeepColor PRIVATE janus::janus-core Qt6::Widgets Qt6::Test)
add_test(NAME ImageViewDeepColor COMMAND tImageViewDeepColor)

# 画布舞台底色随主题（Stage 令牌）；假 IThemeService 注入，GUILESS-ish。
add_executable(tImageViewTheme
    ImageViewThemeTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PyramidRenderer.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PyramidRenderer.h
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.h
    ${CMAKE_SOURCE_DIR}/ui/src/FrameSequencePlayer.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FrameSequencePlayer.h
    ${CMAKE_SOURCE_DIR}/ui/src/AnimPlaybackController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AnimPlaybackController.h
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.h
    ${CMAKE_SOURCE_DIR}/ui/src/MagnifierPanel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SegmentedControl.cpp   # F04 片3:倍率分段
    ${CMAKE_SOURCE_DIR}/ui/src/MagnifierPanel.h
)
target_include_directories(tImageViewTheme PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/core/include
    ${CMAKE_SOURCE_DIR}/plugin-sdk/include)
target_link_libraries(tImageViewTheme PRIVATE janus::janus-core Qt6::Widgets Qt6::Test)
add_test(NAME ImageViewTheme COMMAND tImageViewTheme)

# P05 颜色拾取器：取色模式切换、像素读取、旋转/翻转后坐标逆变换。
add_executable(tImageViewColorPicker
    ImageViewColorPickerTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PyramidRenderer.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PyramidRenderer.h
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.h
    ${CMAKE_SOURCE_DIR}/ui/src/FrameSequencePlayer.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FrameSequencePlayer.h
    ${CMAKE_SOURCE_DIR}/ui/src/AnimPlaybackController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AnimPlaybackController.h
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.h
    ${CMAKE_SOURCE_DIR}/ui/src/MagnifierPanel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SegmentedControl.cpp   # F04 片3:倍率分段
    ${CMAKE_SOURCE_DIR}/ui/src/MagnifierPanel.h
)
target_include_directories(tImageViewColorPicker PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/core/include
    ${CMAKE_SOURCE_DIR}/plugin-sdk/include)
target_link_libraries(tImageViewColorPicker PRIVATE janus::janus-core Qt6::Widgets Qt6::Test)
add_test(NAME ImageViewColorPicker COMMAND tImageViewColorPicker)

# 动画 GIF/WebP：setMovie() 接管 QMovie，帧更新经朝向变换后刷新 pixmap。
add_executable(tImageViewAnimation
    ImageViewAnimationTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PyramidRenderer.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PyramidRenderer.h
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.h
    ${CMAKE_SOURCE_DIR}/ui/src/FrameSequencePlayer.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FrameSequencePlayer.h
    ${CMAKE_SOURCE_DIR}/ui/src/AnimPlaybackController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AnimPlaybackController.h
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.h
    ${CMAKE_SOURCE_DIR}/ui/src/MagnifierPanel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SegmentedControl.cpp   # F04 片3:倍率分段
    ${CMAKE_SOURCE_DIR}/ui/src/MagnifierPanel.h
)
target_include_directories(tImageViewAnimation PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/core/include
    ${CMAKE_SOURCE_DIR}/plugin-sdk/include)
target_link_libraries(tImageViewAnimation PRIVATE janus::janus-core Qt6::Widgets Qt6::Test)
add_test(NAME ImageViewAnimation COMMAND tImageViewAnimation)

# F18 片1:动画探测(probeAnimation)——qgif 去 imageCount 全文件扫描后的
# 判定矩阵(多帧/单帧 GIF、动/静 WebP、apng 现阶段静态、错后缀、缺文件)。
add_executable(tAnimationProbe
    AnimationProbeTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AnimationProbe.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AnimationProbe.h
)
target_include_directories(tAnimationProbe PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tAnimationProbe PRIVATE
    janus::janus-core Qt6::Gui Qt6::Test)   # isApng(片3c acTL 嗅探)
add_test(NAME AnimationProbe COMMAND tAnimationProbe)

# F18 片2:APNG 块级组帧解码(两种默认图结构状态机、dispose/blend 矩阵
# 像素 oracle、控制块 CRC、驻留预算、恶意输入矩阵、acTL 块边界嗅探)。
add_executable(tApngDecoder ApngDecoderTest.cpp)
target_link_libraries(tApngDecoder PRIVATE
    janus::janus-core Qt6::Gui Qt6::Test)
add_test(NAME ApngDecoder COMMAND tApngDecoder)

# F18 片3a:帧序列播放器时间语义(最小间隔钳制/单 timeout 单帧/有限循环
# 停末帧/stop 幂等/单帧即静态)。
add_executable(tFrameSequencePlayer
    FrameSequencePlayerTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FrameSequencePlayer.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FrameSequencePlayer.h
)
target_include_directories(tFrameSequencePlayer PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tFrameSequencePlayer PRIVATE
    janus::janus-core Qt6::Gui Qt6::Test)
add_test(NAME FrameSequencePlayer COMMAND tFrameSequencePlayer)

# F18 片3b:ImageView::setFrameSequence——APNG 帧序列接管与
# setImage/setMovie/clearImage 四向互斥、朝向复位、逐帧推进入显示源。
add_executable(tImageViewApng
    ImageViewApngTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PyramidRenderer.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PyramidRenderer.h
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.h
    ${CMAKE_SOURCE_DIR}/ui/src/FrameSequencePlayer.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FrameSequencePlayer.h
    ${CMAKE_SOURCE_DIR}/ui/src/AnimPlaybackController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AnimPlaybackController.h
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.h
    ${CMAKE_SOURCE_DIR}/ui/src/MagnifierPanel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SegmentedControl.cpp   # F04 片3:倍率分段
    ${CMAKE_SOURCE_DIR}/ui/src/MagnifierPanel.h
)
target_include_directories(tImageViewApng PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/core/include
    ${CMAKE_SOURCE_DIR}/plugin-sdk/include)
target_link_libraries(tImageViewApng PRIVATE janus::janus-core Qt6::Widgets Qt6::Test)
add_test(NAME ImageViewApng COMMAND tImageViewApng)

# P11 切片 3：ImageView 交互式裁剪圈选（拖拽矩形/比例锁定/Esc 取消/旋转逆映射）。
add_executable(tImageViewCrop
    ImageViewCropTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PyramidRenderer.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PyramidRenderer.h
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.h
    ${CMAKE_SOURCE_DIR}/ui/src/FrameSequencePlayer.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FrameSequencePlayer.h
    ${CMAKE_SOURCE_DIR}/ui/src/AnimPlaybackController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AnimPlaybackController.h
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.h
    ${CMAKE_SOURCE_DIR}/ui/src/MagnifierPanel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SegmentedControl.cpp   # F04 片3:倍率分段
    ${CMAKE_SOURCE_DIR}/ui/src/MagnifierPanel.h
)
target_include_directories(tImageViewCrop PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/core/include
    ${CMAKE_SOURCE_DIR}/plugin-sdk/include)
target_link_libraries(tImageViewCrop PRIVATE janus::janus-core Qt6::Widgets Qt6::Test)
add_test(NAME ImageViewCrop COMMAND tImageViewCrop)

# P13 视图锁定：切图保持缩放/平移（锁定缩放、保持平移、首图默认策略、动画同步）。
add_executable(tImageViewLock
    ImageViewLockTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PyramidRenderer.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PyramidRenderer.h
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.h
    ${CMAKE_SOURCE_DIR}/ui/src/FrameSequencePlayer.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FrameSequencePlayer.h
    ${CMAKE_SOURCE_DIR}/ui/src/AnimPlaybackController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AnimPlaybackController.h
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.h
    ${CMAKE_SOURCE_DIR}/ui/src/MagnifierPanel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SegmentedControl.cpp   # F04 片3:倍率分段
    ${CMAKE_SOURCE_DIR}/ui/src/MagnifierPanel.h
)
target_include_directories(tImageViewLock PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/core/include
    ${CMAKE_SOURCE_DIR}/plugin-sdk/include)
target_link_libraries(tImageViewLock PRIVATE janus::janus-core Qt6::Widgets Qt6::Test)
add_test(NAME ImageViewLock COMMAND tImageViewLock)

# 片F5(P24) Before/After 对比滑块：ImageView 对比态(叠原图 + 分界拖动)。ImageView 复用
# CompareController.h 里 inline 的 splitXForCanvas/splitPercentForX(头内定义,无需连编其 .cpp)。
add_executable(tImageViewCompare
    ImageViewCompareTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PyramidRenderer.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PyramidRenderer.h
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.h
    ${CMAKE_SOURCE_DIR}/ui/src/FrameSequencePlayer.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FrameSequencePlayer.h
    ${CMAKE_SOURCE_DIR}/ui/src/AnimPlaybackController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AnimPlaybackController.h
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.h
    ${CMAKE_SOURCE_DIR}/ui/src/MagnifierPanel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SegmentedControl.cpp   # F04 片3:倍率分段
    ${CMAKE_SOURCE_DIR}/ui/src/MagnifierPanel.h
)
target_include_directories(tImageViewCompare PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/core/include
    ${CMAKE_SOURCE_DIR}/plugin-sdk/include)
target_link_libraries(tImageViewCompare PRIVATE janus::janus-core Qt6::Widgets Qt6::Test)
add_test(NAME ImageViewCompare COMMAND tImageViewCompare)

# 片G1(F04/P22) 画中画放大面板:采样绘制 + 准星(纯控件,直接编译源;offscreen)。
add_executable(tMagnifierPanel
    MagnifierPanelTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/MagnifierPanel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SegmentedControl.cpp   # F04 片3:倍率分段
    ${CMAKE_SOURCE_DIR}/ui/src/MagnifierPanel.h
)
target_include_directories(tMagnifierPanel PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/include)
target_link_libraries(tMagnifierPanel PRIVATE janus::janus-core Qt6::Widgets Qt6::Test)
add_test(NAME MagnifierPanel COMMAND tMagnifierPanel)
set_tests_properties(MagnifierPanel PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

# 片G1(F04) ImageView 画中画放大集成:启用/悬停追踪/面板显隐(编入源;offscreen)。
add_executable(tImageViewMagnifier
    ImageViewMagnifierTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PyramidRenderer.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PyramidRenderer.h
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.h
    ${CMAKE_SOURCE_DIR}/ui/src/FrameSequencePlayer.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FrameSequencePlayer.h
    ${CMAKE_SOURCE_DIR}/ui/src/AnimPlaybackController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AnimPlaybackController.h
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.h
    ${CMAKE_SOURCE_DIR}/ui/src/MagnifierPanel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SegmentedControl.cpp   # F04 片3:倍率分段
    ${CMAKE_SOURCE_DIR}/ui/src/MagnifierPanel.h
)
target_include_directories(tImageViewMagnifier PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/core/include
    ${CMAKE_SOURCE_DIR}/plugin-sdk/include)
target_link_libraries(tImageViewMagnifier PRIVATE janus::janus-core Qt6::Widgets Qt6::Test)
add_test(NAME ImageViewMagnifier COMMAND tImageViewMagnifier)

# F35 片5:ImageView 直编族批量补丁——ImageView 现引 janus_ui_export.h
# (生成头在 BINARY_DIR)且类标导出(直编须 STATIC_DEFINE 中和),并新依赖
# GestureRecognizer/GestureOverlay(后者用 IconRepository → Svg)。同路径源
# CMake 自动去重,已含者无害。
foreach(_ivt tImageViewOrientation tImageViewDeepColor tImageViewTheme
        tImageViewColorPicker tImageViewAnimation tImageViewApng
        tImageViewCrop tImageViewLock tImageViewCompare tImageViewMagnifier)
    target_sources(${_ivt} PRIVATE
        ${CMAKE_SOURCE_DIR}/ui/src/GestureRecognizer.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/GestureOverlay.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp)
    target_include_directories(${_ivt} PRIVATE
        ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include)
    target_compile_definitions(${_ivt} PRIVATE JANUS_UI_API_STATIC_DEFINE)
    target_link_libraries(${_ivt} PRIVATE Qt6::Svg)
endforeach()

# 端到端：MainWindow + ImageView 真实路径，回归浮层显隐 / 点击中心化 / 切换 / 持久化。
add_executable(tAerialOverlayE2E AerialOverlayE2ETest.cpp)
target_link_libraries(tAerialOverlayE2E PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME AerialOverlayE2E COMMAND tAerialOverlayE2E)

# 片G1(F04) 端到端:MainWindow 视图菜单「画中画放大」→ 面板显隐(经 objectName 观察)。
add_executable(tMagnifierPanelE2E MagnifierPanelE2ETest.cpp)
target_link_libraries(tMagnifierPanelE2E PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME MagnifierPanelE2E COMMAND tMagnifierPanelE2E)

# 端到端：MainWindow 真实 QFileSystemWatcher 路径，覆盖外部增删/当前删除自动跳邻居。
add_executable(tFileWatcherE2E FileWatcherE2ETest.cpp)
target_link_libraries(tFileWatcherE2E PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME FileWatcherE2E COMMAND tFileWatcherE2E)

# UI 主题地基 · oklch → sRGB 纯转换。
add_executable(tOklchColor OklchColorTest.cpp)
target_link_libraries(tOklchColor PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)
add_test(NAME OklchColor COMMAND tOklchColor)
set_tests_properties(OklchColor PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")

# A1 16-bit 管线(16a)· 内核精度工具:位深判定/工作格式/行级归一化读写。
add_executable(tPrecision PrecisionTest.cpp)
target_link_libraries(tPrecision PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)
add_test(NAME Precision COMMAND tPrecision)
set_tests_properties(Precision PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")

# 性能/内存基准不注册计时 CTest；scripts/run-perf.py 先准备夹具，
# 再以独立进程运行各场景并输出原始样本、环境、汇总和时间线。
add_executable(tPerfBenchmark
    PerfBenchmarkTest.cpp
    BenchUtil.h
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/ColorAdjustEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/ColorAdjustEngine.h
    ${CMAKE_SOURCE_DIR}/plugins/convert/src/ConvertEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/convert/src/ConvertEngine.h
    ${CMAKE_SOURCE_DIR}/plugins/filters/src/Lut3D.cpp
    ${CMAKE_SOURCE_DIR}/plugins/filters/src/Lut3D.h
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicEngine.h
)
target_include_directories(tPerfBenchmark PRIVATE
    ${CMAKE_SOURCE_DIR}/core/src
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src
    ${CMAKE_SOURCE_DIR}/plugins/convert/src
    ${CMAKE_SOURCE_DIR}/plugins/filters/src
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src)
target_link_libraries(tPerfBenchmark PRIVATE
    janus::janus-core janus::janus-base janus::imgkernel Qt6::Gui Qt6::Test)
if(WIN32)
    target_link_libraries(tPerfBenchmark PRIVATE Psapi)   # GetProcessMemoryInfo
endif()

# Diagnostics correctness is a normal gate. Timings remain manual/fixed-host
# baselines, not wall-clock assertions on shared CI machines.
add_executable(tPerfTrace PerfTraceTest.cpp)
target_sources(tPerfTrace PRIVATE ${CMAKE_SOURCE_DIR}/base/src/PerfTraceExport.cpp)
target_include_directories(tPerfTrace PRIVATE ${CMAKE_SOURCE_DIR}/base/src)
target_link_libraries(tPerfTrace PRIVATE janus::janus-base Qt6::Core Qt6::Test)
add_test(NAME PerfTrace COMMAND tPerfTrace)
set_tests_properties(PerfTrace PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")

add_executable(tGuiPerfNaturalNavigation GuiPerfNaturalNavigationTest.cpp)
target_link_libraries(tGuiPerfNaturalNavigation PRIVATE Qt6::Widgets Qt6::Test)
add_test(NAME GuiPerfNaturalNavigation COMMAND tGuiPerfNaturalNavigation)
set_tests_properties(GuiPerfNaturalNavigation PROPERTIES TIMEOUT 60
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;QT_FORCE_STDERR_LOGGING=set:1")

add_executable(tGuiPerfBenchmark GuiPerfBenchmark.cpp)
if(WIN32)
    target_link_libraries(tGuiPerfBenchmark PRIVATE Psapi)
endif()
target_include_directories(tGuiPerfBenchmark PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/src)
target_link_libraries(tGuiPerfBenchmark PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)

# Read-only Qt internals are isolated from production and ordinary baselines.
# Private headers are version-specific; never silently build against another ABI.
option(JANUS_BUILD_QT_PAINT_DIAGNOSTICS "Build Qt 6.10.1 comparison paint diagnostic harness" OFF)
if(JANUS_BUILD_QT_PAINT_DIAGNOSTICS)
    if(NOT Qt6Widgets_VERSION VERSION_EQUAL "6.10.1")
        message(FATAL_ERROR "Qt paint diagnostics require exactly Qt 6.10.1")
    endif()
    find_package(Qt6 6.10.1 EXACT REQUIRED COMPONENTS WidgetsPrivate)
    add_executable(tGuiPerfQtDiagnostic GuiPerfBenchmark.cpp GuiWindowStackProbe.h)
    target_compile_definitions(tGuiPerfQtDiagnostic PRIVATE JANUS_PERF_QT_PRIVATE_DIAGNOSTICS=1)
    target_include_directories(tGuiPerfQtDiagnostic PRIVATE
        ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/src)
    target_link_libraries(tGuiPerfQtDiagnostic PRIVATE
        janus::janus-ui janus::janus-core janus::janus-base Qt6::WidgetsPrivate Qt6::Test)
    if(WIN32)
        target_link_libraries(tGuiPerfQtDiagnostic PRIVATE Psapi)
    endif()
endif()

add_executable(tAiPerfBenchmark AiPerfBenchmark.cpp)
target_link_libraries(tAiPerfBenchmark PRIVATE janus::ai janus::janus-base Qt6::Gui)
add_dependencies(tAiPerfBenchmark JanusAiWorker)

add_executable(tAiPerfImageIo AiPerfImageIoTest.cpp)
add_executable(tAiInpaintSessionProfile AiInpaintSessionProfileTest.cpp)
target_include_directories(tAiInpaintSessionProfile PRIVATE
    ${CMAKE_SOURCE_DIR}/libs/ai/third_party/onnxruntime/include)
target_link_libraries(tAiInpaintSessionProfile PRIVATE Qt6::Core Qt6::Test)
add_test(NAME AiInpaintSessionProfile COMMAND tAiInpaintSessionProfile)
set_tests_properties(AiInpaintSessionProfile PROPERTIES TIMEOUT 60
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
add_executable(tWorkerStartupProbe WorkerStartupProbeTest.cpp)
target_link_libraries(tWorkerStartupProbe PRIVATE janus::janus-base Qt6::Core Qt6::Test)
add_test(NAME WorkerStartupProbe COMMAND tWorkerStartupProbe)
set_tests_properties(WorkerStartupProbe PROPERTIES TIMEOUT 60
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_FORCE_STDERR_LOGGING=set:1")
add_executable(tAiUpscalePostprocess AiUpscalePostprocessTest.cpp)
target_link_libraries(tAiUpscalePostprocess PRIVATE Qt6::Core Qt6::Gui Qt6::Test)
add_test(NAME AiUpscalePostprocess COMMAND tAiUpscalePostprocess)
set_tests_properties(AiUpscalePostprocess PROPERTIES TIMEOUT 60
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
target_include_directories(tAiPerfImageIo PRIVATE ${CMAKE_SOURCE_DIR}/libs/ai/src)
target_link_libraries(tAiPerfImageIo PRIVATE janus::janus-base Qt6::Core Qt6::Gui Qt6::Test)
add_test(NAME AiPerfImageIo COMMAND tAiPerfImageIo)
set_tests_properties(AiPerfImageIo PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# A1 16-bit 管线(16i)· 端到端验收:16-bit TIFF → 极端 S 曲线 → PNG16,
# 直方图覆盖率对照断言无 8-bit 色带;QuickSaver 高位深落盘往返。
add_executable(tDeepPipelineE2E
    DeepPipelineE2ETest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/ColorAdjustEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/ColorAdjustEngine.h
)
target_include_directories(tDeepPipelineE2E PRIVATE ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src)
target_link_libraries(tDeepPipelineE2E PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)
add_test(NAME DeepPipelineE2E COMMAND tDeepPipelineE2E)
set_tests_properties(DeepPipelineE2E PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# A1 16-bit 管线(16c)· 高位深源固化:PNG16 保位深 + 源优先级(不落 OpenCV 兜底降 8)。
add_executable(tDeepColorSource DeepColorSourceTest.cpp)
target_link_libraries(tDeepColorSource PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)
add_test(NAME DeepColorSource COMMAND tDeepColorSource)
set_tests_properties(DeepColorSource PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")

# UI 主题地基 · 跨模块枚举与接口词汇（header-only）。
add_executable(tThemeTypes ThemeTypesTest.cpp)
target_link_libraries(tThemeTypes PRIVATE janus::janus-plugin-sdk Qt6::Gui Qt6::Test)
add_test(NAME ThemeTypes COMMAND tThemeTypes)
set_tests_properties(ThemeTypes PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")

add_executable(tDailyToolbarLayout
    DailyToolbarLayoutTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/DailyToolbarLayout.h)
target_include_directories(tDailyToolbarLayout PRIVATE ${CMAKE_SOURCE_DIR}/ui/include)
target_link_libraries(tDailyToolbarLayout PRIVATE Qt6::Core Qt6::Test)
add_test(NAME DailyToolbarLayout COMMAND tDailyToolbarLayout -o -,txt)
set_tests_properties(DailyToolbarLayout PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")

# B11-T1 版本与打开路径诊断:注入注册表根,旧路径残留的警告卡与修复。
add_executable(tDiagnosticsDialog
    DiagnosticsDialogTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/DiagnosticsDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/DiagnosticsDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/FileAssociation.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FileAssociation.h
    ${CMAKE_SOURCE_DIR}/ui/resources/janus_brand.qrc
    ${CMAKE_SOURCE_DIR}/ui/src/BrandDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrandDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/DialogTitleBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/DialogTitleBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.h
    ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h)
target_compile_definitions(tDiagnosticsDialog PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_include_directories(tDiagnosticsDialog PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_BINARY_DIR}/ui/include)
target_link_libraries(tDiagnosticsDialog PRIVATE
    janus::janus-core janus::janus-base Qt6::Widgets Qt6::Svg Qt6::Test)
if(WIN32)
    target_link_libraries(tDiagnosticsDialog PRIVATE ole32 shell32 shlwapi)
endif()
add_test(NAME DiagnosticsDialog COMMAND tDiagnosticsDialog -o -,txt)
set_tests_properties(DiagnosticsDialog PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

# B2-06:编辑器挂在品牌对话框骨架上(标题栏、图标、主题令牌随源码直编)。
add_executable(tDailyToolbarLayoutDialog
    DailyToolbarLayoutDialogTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/DailyToolbarLayoutDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/DailyToolbarLayoutDialog.h
    ${CMAKE_SOURCE_DIR}/ui/resources/janus_brand.qrc
    ${CMAKE_SOURCE_DIR}/ui/src/BrandDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrandDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/DialogTitleBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/DialogTitleBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.h
    ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h)
target_compile_definitions(tDailyToolbarLayoutDialog PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_include_directories(tDailyToolbarLayoutDialog PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_BINARY_DIR}/ui/include)
target_link_libraries(tDailyToolbarLayoutDialog PRIVATE
    janus::janus-core janus::janus-base Qt6::Widgets Qt6::Svg Qt6::Test)
add_test(NAME DailyToolbarLayoutDialog COMMAND tDailyToolbarLayoutDialog -o -,txt)
set_tests_properties(DailyToolbarLayoutDialog PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

if(WIN32)
    add_executable(tDailyToolbarNativeDrag
        DailyToolbarNativeDragTest.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/DailyToolbarLayoutDialog.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/DailyToolbarLayoutDialog.h
        ${CMAKE_SOURCE_DIR}/ui/resources/janus_brand.qrc
        ${CMAKE_SOURCE_DIR}/ui/src/BrandDialog.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/BrandDialog.h
        ${CMAKE_SOURCE_DIR}/ui/src/DialogTitleBar.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/DialogTitleBar.h
        ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.h
        ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.h
        ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp
        ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h)
    target_compile_definitions(tDailyToolbarNativeDrag PRIVATE JANUS_UI_API_STATIC_DEFINE)
    target_include_directories(tDailyToolbarNativeDrag PRIVATE
        ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_SOURCE_DIR}/ui/src
        ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_BINARY_DIR}/ui/include)
    target_link_libraries(tDailyToolbarNativeDrag PRIVATE
        janus::janus-core janus::janus-base Qt6::Widgets Qt6::Svg Qt6::Test user32)
    add_test(NAME DailyToolbarNativeDrag COMMAND tDailyToolbarNativeDrag -o -,txt)
    set_tests_properties(DailyToolbarNativeDrag PROPERTIES RUN_SERIAL TRUE TIMEOUT 30
        SKIP_RETURN_CODE 77
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:windows;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
endif()

add_executable(tClipboardFileCache
    ClipboardFileCacheTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ClipboardFileCache.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/ClipboardFileCache.h)
target_include_directories(tClipboardFileCache PRIVATE ${CMAKE_SOURCE_DIR}/ui/include)
target_link_libraries(tClipboardFileCache PRIVATE Qt6::Core Qt6::Test)
add_test(NAME ClipboardFileCache COMMAND tClipboardFileCache)
set_tests_properties(ClipboardFileCache PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")

# Windows Share contract adapter: safe failure paths are platform-independent;
# the real shell UI is deliberately not opened by tests.
add_executable(tWindowsShareController
    WindowsShareControllerTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/WindowsShareController.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/WindowsShareController.h)
target_include_directories(tWindowsShareController PRIVATE ${CMAKE_SOURCE_DIR}/ui/include)
target_link_libraries(tWindowsShareController PRIVATE Qt6::Core Qt6::Test)
if(WIN32)
    target_link_libraries(tWindowsShareController PRIVATE windowsapp)
endif()
add_test(NAME WindowsShareController COMMAND tWindowsShareController)
set_tests_properties(WindowsShareController PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")

# UI 主题地基 · 设计 token 表（oklch 字面量 → sRGB）。
add_executable(tThemeTokens ThemeTokensTest.cpp)
target_link_libraries(tThemeTokens PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)
add_test(NAME ThemeTokens COMMAND tThemeTokens)
set_tests_properties(ThemeTokens PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")

# Qt6Test(d).dll 不随 app 的 windeployqt 部署；把 Qt bin 加进各测试 PATH，使 ctest 自包含。
set_tests_properties(DirectoryNavigator RecentFiles PluginManager CrashHandler FrameCache DocumentSession ImageSourceRegistry PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")

# QSQLITE 驱动从 QT_PLUGIN_PATH/sqldrivers 加载。
set_tests_properties(FavoritesStore PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

if(JANUS_HAS_TIFF)
    set_tests_properties(TiffImageSource PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
endif()

# SVG 渲染走 QPainter/offscreen;janus-core 目录含 janus-core.dll 与(启用时)zlib.dll。
set_tests_properties(SvgImageSource PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

if(JANUS_HAS_LIBRAW)
    set_tests_properties(RawImageSource PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
endif()

set_tests_properties(WicRuntime FloatNormalize WicImageSource WicRegistryE2E PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

if(JANUS_HAS_TIFF)
    set_tests_properties(TiffFloatE2E PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
endif()

if(JANUS_HAS_LIBHEIF AND TEST HeifImageSource)
    set_tests_properties(HeifImageSource PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/libheif/bin")
endif()

if(JANUS_HAS_LIBJXL AND TEST JxlImageSource)
    # 静态编入,无 libjxl bin 段(区别于 libheif 的运行时 DLL PATH)。
    set_tests_properties(JxlImageSource PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
endif()

if(JANUS_HAS_LIBARCHIVE AND TEST ArchiveSmoke)
    # F21 片0:tArchiveSmoke 直链 libarchive、不经 janus-core,故 PATH 注入
    # Qt bin + LibArchive/bin(archive.dll 及其依赖闭包)。
    set_tests_properties(ArchiveSmoke PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/LibArchive/bin")
endif()

if(JANUS_HAS_LIBARCHIVE AND TEST ArchiveExtractor)
    set_tests_properties(ArchiveExtractor PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/LibArchive/bin")
endif()

if(JANUS_HAS_LIBARCHIVE AND TEST ArchiveNavigator)
    # 链 janus-core → 需 janus-core.dll 目录;libarchive DLL 亦经其 POST_BUILD 落此,
    # 另注入 LibArchive/bin 稳妥。
    set_tests_properties(ArchiveNavigator PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/LibArchive/bin")
endif()

if(JANUS_HAS_LIBARCHIVE AND TEST ArchiveBrowseSession)
    set_tests_properties(ArchiveBrowseSession PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/LibArchive/bin")
endif()

if(JANUS_HAS_LIBARCHIVE AND TEST ArchiveMainWindowE2E)
    # offscreen(先例 MainWindow 系列)+ Qt bin + libarchive bin。
    set_tests_properties(ArchiveMainWindowE2E PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/LibArchive/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
endif()

if(JANUS_HAS_LIBEXIF)
    set_tests_properties(ImageMetadata PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
    set_tests_properties(SafeSaver PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
endif()

# 构造 QApplication 的测试用 offscreen 平台。
set_tests_properties(MainWindowThumb MainWindowSession MainWindowUndo MainWindowAnimation MainWindowApng AnimationProbe ApngDecoder FrameSequencePlayer MainWindowLoading MainWindowEnsureFull EditUndoStack MainWindowStatusBar MainWindowFindBar MainWindowMenuBar MainWindowFullScreen MainWindowDock MainWindowChrome MainWindowClipboard SortingPluginUi FavoritesPluginUi KeybindingsCore KeybindingsPluginUi GeometryPluginUi ResizePluginUi ConvertPluginUi BatchPluginUi ColorAdjustPluginUi AutoEnhancePluginUi MosaicPluginUi WatermarkPluginUi AnnotationPluginUi FramePluginUi FiltersPluginUi RedEyePluginUi MagnifierPluginUi PalettePluginUi HistogramWidget MagnifierWidget AerialOverlay AerialOverlayE2E FileWatcherE2E ImageViewOrientation ImageViewAnimation ImageViewApng ImageViewColorPicker ImageViewCrop ImageViewTheme ImageViewCompare ImageViewMagnifier MagnifierPanelE2E QuickSaver QuickSaveE2E MainWindowFontScale PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# UI 主题地基 · QSS 生成 + QPalette 构建（构造 QApplication，故 offscreen）。
add_executable(tThemeStyleSheet ThemeStyleSheetTest.cpp)
target_link_libraries(tThemeStyleSheet PRIVATE
    janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME ThemeStyleSheet COMMAND tThemeStyleSheet)
set_tests_properties(ThemeStyleSheet PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# UI 主题地基 · ThemeService 集成（链接 janus-ui，offscreen QApplication）。
add_executable(tThemeService ThemeServiceTest.cpp)
target_link_libraries(tThemeService PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_test(NAME ThemeService COMMAND tThemeService)
set_tests_properties(ThemeService PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 片2「一体两面」· 编辑对话框可见期品红 accent(adoptEditorDialog 集成)。
add_executable(tEditorAccent EditorAccentTest.cpp)
target_link_libraries(tEditorAccent PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_test(NAME EditorAccent COMMAND tEditorAccent)
set_tests_properties(EditorAccent PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# UI 主题地基 · 外观菜单端到端（真实 MainWindow 切深色）。
add_executable(tThemeToggleE2E ThemeToggleE2ETest.cpp)
target_link_libraries(tThemeToggleE2E PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_test(NAME ThemeToggleE2E COMMAND tThemeToggleE2E)
set_tests_properties(ThemeToggleE2E PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# UI 主题地基 · 内嵌设计字体资源加载（addApplicationFontFromData 在 offscreen 可用）。
add_executable(tThemeFonts ThemeFontsTest.cpp)
target_link_libraries(tThemeFonts PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_test(NAME ThemeFonts COMMAND tThemeFonts)
set_tests_properties(ThemeFonts PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 文件浏览 · ThumbnailGridView 虚拟化网格几何（编入源 + ThumbnailLoader/BrowseModel 直接编译）。
add_executable(tThumbnailGridView
    ThumbnailGridViewTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailGridView.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailGridView.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrowseModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrowseModel.h
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailLoader.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailLoader.h
    ${CMAKE_SOURCE_DIR}/ui/src/VideoThumbQueue.cpp   # F27 片3:视频队列
    ${CMAKE_SOURCE_DIR}/ui/src/VideoThumbQueue.h
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h
)
target_compile_definitions(tThumbnailGridView PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_include_directories(tThumbnailGridView PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui/include
    ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_BINARY_DIR}/ui/include)
target_link_libraries(tThumbnailGridView PRIVATE
    janus::janus-core janus::janus-base Qt6::Widgets Qt6::Concurrent Qt6::Svg Qt6::Test)
add_test(NAME ThumbnailGridView COMMAND tThumbnailGridView)
set_tests_properties(ThumbnailGridView PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

# 文件浏览 · BrowseDetailsView 详情视图（编入源 + 复用 BrowseModel）。
add_executable(tBrowseDetailsView
    BrowseDetailsViewTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrowseDetailsView.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrowseDetailsView.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrowseModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrowseModel.h
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailLoader.cpp   # 片4:缩略列
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailLoader.h
    ${CMAKE_SOURCE_DIR}/ui/src/VideoThumbQueue.cpp   # F27 片5:视频缩略路由
    ${CMAKE_SOURCE_DIR}/ui/src/VideoThumbQueue.h
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h
)
target_compile_definitions(tBrowseDetailsView PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_include_directories(tBrowseDetailsView PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui/include
    ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_BINARY_DIR}/ui/include)
target_link_libraries(tBrowseDetailsView PRIVATE
    janus::janus-core janus::janus-base Qt6::Widgets Qt6::Concurrent Qt6::Svg Qt6::Test)
add_test(NAME BrowseDetailsView COMMAND tBrowseDetailsView)
set_tests_properties(BrowseDetailsView PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

# 文件浏览 · FileBrowserWindow E2E（编入窗口 + 全部浏览部件源；中和导出宏,不链 janus-ui）。
add_executable(tFileBrowserWindowE2E
    FileBrowserWindowE2ETest.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/FileBrowserWindow.h
    ${CMAKE_SOURCE_DIR}/ui/src/FileBrowserWindow.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrowseStatePage.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrowseStatePage.h
    ${CMAKE_SOURCE_DIR}/ui/src/ProgressDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ProgressDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailGridView.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailGridView.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrowseDetailsView.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrowseDetailsView.h
    ${CMAKE_SOURCE_DIR}/ui/src/BreadcrumbBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BreadcrumbBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/FolderTreePanel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FolderTreePanel.h
    ${CMAKE_SOURCE_DIR}/ui/src/LibraryLocationsPanel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/LibraryLocationsPanel.h
    ${CMAKE_SOURCE_DIR}/ui/src/LibraryKeywordsPanel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/LibraryKeywordsPanel.h
    ${CMAKE_SOURCE_DIR}/ui/src/LibraryFilterBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/LibraryFilterBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/FileInfoPanel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FileInfoPanel.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrowseModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrowseModel.h
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailLoader.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailLoader.h
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h
    ${CMAKE_SOURCE_DIR}/ui/src/CullStore.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CullStore.h
    ${CMAKE_SOURCE_DIR}/ui/src/ArchiveTreeNode.h
    ${CMAKE_SOURCE_DIR}/ui/src/ArchiveModeBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ArchiveModeBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/ArchiveTreePanel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ArchiveTreePanel.h
    ${CMAKE_SOURCE_DIR}/ui/src/VideoThumbQueue.cpp   # F27 片3:视频队列
    ${CMAKE_SOURCE_DIR}/ui/src/VideoThumbQueue.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrandDialog.cpp       # B2-11 品牌对话框骨架
    ${CMAKE_SOURCE_DIR}/ui/src/BrandDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/ConfirmDialog.cpp     # B2-11 删除确认
    ${CMAKE_SOURCE_DIR}/ui/src/DuplicateCleanerWindow.cpp   # F29 重复与相似图片清理
    ${CMAKE_SOURCE_DIR}/ui/src/DuplicateCleanerWindow.h
    ${CMAKE_SOURCE_DIR}/ui/src/MetadataPrivacyDialog.cpp    # F30 隐私元数据擦除与 EXIF 编辑
    ${CMAKE_SOURCE_DIR}/ui/src/MetadataPrivacyDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/FileOpDialogs.cpp     # B2-11 重命名 / 同名冲突
    ${CMAKE_SOURCE_DIR}/ui/src/FileOpDialogs.h
    ${CMAKE_SOURCE_DIR}/ui/src/ConfirmDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/DialogTitleBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/DialogTitleBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.h
    ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.h
    ${CMAKE_SOURCE_DIR}/ui/resources/janus_brand.qrc
)
target_compile_definitions(tFileBrowserWindowE2E PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_include_directories(tFileBrowserWindowE2E PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui/include
    ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_BINARY_DIR}/ui/include)
target_link_libraries(tFileBrowserWindowE2E PRIVATE
    janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Concurrent Qt6::Svg Qt6::Test)
if(JANUS_HAS_LIBARCHIVE)
    # F21 片4:归档链 E2E 需 libarchive 造 fixture;无库构建 QSKIP。
    target_link_libraries(tFileBrowserWindowE2E PRIVATE janus::libarchive)
    target_compile_definitions(tFileBrowserWindowE2E PRIVATE JANUS_TEST_HAS_LIBARCHIVE=1)
endif()
add_test(NAME FileBrowserWindowE2E COMMAND tFileBrowserWindowE2E)
set_tests_properties(FileBrowserWindowE2E PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/LibArchive/bin")

# B5-T1: 图库位置与 SQLite 增量索引(含离线检测/重定位/暂停恢复/损坏重建 + UI 端到端)
add_executable(tLibraryIndex
    LibraryIndexTest.cpp
)
target_include_directories(tLibraryIndex PRIVATE
    ${CMAKE_SOURCE_DIR}/core/include
    ${CMAKE_SOURCE_DIR}/ui/include
    ${CMAKE_BINARY_DIR}/ui/include)
target_link_libraries(tLibraryIndex PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Concurrent Qt6::Sql Qt6::Test)
add_test(NAME LibraryIndex COMMAND tLibraryIndex)
set_tests_properties(LibraryIndex PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-ui>;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-base>")

# 文件浏览 · BrowseModel 数据引擎（内部 ui 类，编入测试 exe；需图像源 DLL 在 PATH）。
add_executable(tBrowseModel
    BrowseModelTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrowseModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrowseModel.h
)
target_include_directories(tBrowseModel PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/core/include)
target_link_libraries(tBrowseModel PRIVATE
    janus::janus-core janus::janus-base Qt6::Gui Qt6::Concurrent Qt6::Test)
if(JANUS_HAS_LIBARCHIVE)
    # F21 片3:归档模式用例——libarchive 供测试内 zip fixture 现生成;无库
    # 构建下归档用例 QSKIP(REQUIRE_LIBARCHIVE 宏门)。
    target_link_libraries(tBrowseModel PRIVATE janus::libarchive)
    target_compile_definitions(tBrowseModel PRIVATE JANUS_TEST_HAS_LIBARCHIVE=1)
endif()
add_test(NAME BrowseModel COMMAND tBrowseModel)
set_tests_properties(BrowseModel PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/LibArchive/bin")

# 文件浏览 · BreadcrumbBar 面包屑（内部 ui 类，编入测试 exe;F21 浏览器片2 起
# 依赖 IconRepository(导出头静态编入,先例 tAnnotationDialog)）。
add_executable(tBreadcrumbBar
    BreadcrumbBarTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BreadcrumbBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BreadcrumbBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h
)
target_include_directories(tBreadcrumbBar PRIVATE ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include)
target_compile_definitions(tBreadcrumbBar PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_link_libraries(tBreadcrumbBar PRIVATE Qt6::Widgets Qt6::Svg Qt6::Test)
add_test(NAME BreadcrumbBar COMMAND tBreadcrumbBar)
set_tests_properties(BreadcrumbBar PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# F21 浏览器片2 · ArchiveModeBar 归档模式条(内部 ui 类,编入测试 exe)。
add_executable(tArchiveModeBar
    ArchiveModeBarTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ArchiveModeBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ArchiveModeBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h
)
target_include_directories(tArchiveModeBar PRIVATE ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include)
target_compile_definitions(tArchiveModeBar PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_link_libraries(tArchiveModeBar PRIVATE Qt6::Widgets Qt6::Svg Qt6::Test)
add_test(NAME ArchiveModeBar COMMAND tArchiveModeBar)
set_tests_properties(ArchiveModeBar PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# F21 浏览器片2 · ArchiveTreePanel 虚拟目录树(内部 ui 类,编入测试 exe)。
add_executable(tArchiveTreePanel
    ArchiveTreePanelTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ArchiveTreePanel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ArchiveTreePanel.h
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h
)
target_include_directories(tArchiveTreePanel PRIVATE ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include)
target_compile_definitions(tArchiveTreePanel PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_link_libraries(tArchiveTreePanel PRIVATE Qt6::Widgets Qt6::Svg Qt6::Test)
add_test(NAME ArchiveTreePanel COMMAND tArchiveTreePanel)
set_tests_properties(ArchiveTreePanel PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 文件浏览 · FolderTreePanel 文件夹面板（内部 ui 类，编入测试 exe）。
add_executable(tFolderTreePanel
    FolderTreePanelTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FolderTreePanel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FolderTreePanel.h
)
target_include_directories(tFolderTreePanel PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tFolderTreePanel PRIVATE Qt6::Widgets Qt6::Test)
add_test(NAME FolderTreePanel COMMAND tFolderTreePanel)
set_tests_properties(FolderTreePanel PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 文件浏览 · FileInfoPanel 信息面板（内部 ui 类 + BrowseModel；需图像源 DLL 在 PATH 取 EXIF）。
add_executable(tFileInfoPanel
    FileInfoPanelTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FileInfoPanel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FileInfoPanel.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrowseModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrowseModel.h
    ${CMAKE_SOURCE_DIR}/ui/src/CullStore.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CullStore.h
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h
)
target_compile_definitions(tFileInfoPanel PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_include_directories(tFileInfoPanel PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui/include
    ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_BINARY_DIR}/ui/include)
target_link_libraries(tFileInfoPanel PRIVATE
    janus::janus-core janus::janus-base Qt6::Widgets Qt6::Concurrent Qt6::Svg Qt6::Test)
add_test(NAME FileInfoPanel COMMAND tFileInfoPanel)
set_tests_properties(FileInfoPanel PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

# B5-T3: 元数据编辑与 XMP 旁车原子写回(未知节点保留、外部冲突检测、归档只读护栏)
add_executable(tXmpSidecar
    XmpSidecarTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FileInfoPanel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FileInfoPanel.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrowseModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrowseModel.h
    ${CMAKE_SOURCE_DIR}/ui/src/CullStore.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CullStore.h
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h
)
target_compile_definitions(tXmpSidecar PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_include_directories(tXmpSidecar PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui/include
    ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_BINARY_DIR}/ui/include)
target_link_libraries(tXmpSidecar PRIVATE
    janus::janus-core janus::janus-base Qt6::Widgets Qt6::Concurrent Qt6::Svg Qt6::Test)
add_test(NAME XmpSidecar COMMAND tXmpSidecar)
set_tests_properties(XmpSidecar PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-base>")

# 设置对话框（编入源 + CoreContext + FakeThemeService；offscreen）。
add_executable(tSettingsDialog
    SettingsDialogTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SettingsDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SettingsDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/SettingsForm.cpp    # 设计对齐片2：行式分组
    ${CMAKE_SOURCE_DIR}/ui/src/SettingsForm.h
    ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.cpp        # 主题卡预览:迷你金属栏
    ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/FileAssociation.cpp # F34 片2：格式目录/汇总
    ${CMAKE_SOURCE_DIR}/ui/src/FileAssociation.h
    ${CMAKE_SOURCE_DIR}/ui/src/SegmentedControl.cpp # 设计对齐片3b：分段控件
    ${CMAKE_SOURCE_DIR}/ui/src/SegmentedControl.h
    ${CMAKE_SOURCE_DIR}/ui/src/GpuProbe.cpp         # 片8：GPU 能力探测
    ${CMAKE_SOURCE_DIR}/ui/src/UpdateChecker.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/UpdateChecker.h
    ${CMAKE_SOURCE_DIR}/ui/src/UpdateInstaller.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/UpdateInstaller.h
    ${CMAKE_SOURCE_DIR}/ui/src/PrintOptionsStore.cpp   # F06 片2：loadPrintOptions
    ${CMAKE_SOURCE_DIR}/ui/src/PrintOptionsStore.h
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp      # 设计对齐片1：导航图标
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h
    ${CMAKE_SOURCE_DIR}/ui/src/GestureMap.cpp          # F35 片4：手势页依赖
    ${CMAKE_SOURCE_DIR}/ui/src/GestureActions.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/GestureRecognizer.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/GestureRecordDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/GestureRecordDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrandDialog.cpp          # B10-10:恢复默认范围确认
    ${CMAKE_SOURCE_DIR}/ui/src/BrandDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/ConfirmDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ConfirmDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/DialogTitleBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/DialogTitleBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.cpp           # B10-02:发现新版本卡的品牌徽标
    ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.h
    ${CMAKE_SOURCE_DIR}/ui/resources/janus_brand.qrc
)
target_compile_definitions(tSettingsDialog PRIVATE
    JANUS_UI_API_STATIC_DEFINE
    JANUS_UPDATE_PUBLISHER="JanusPic")
target_include_directories(tSettingsDialog PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui/include
    ${CMAKE_BINARY_DIR}/ui/include ${CMAKE_SOURCE_DIR}/core/include)
target_link_libraries(tSettingsDialog PRIVATE
    janus::janus-core janus::janus-base Qt6::Widgets Qt6::Concurrent
    Qt6::Network Qt6::Svg Qt6::Test Qt6::GuiPrivate)
if(WIN32)   # 文件关联注册 + 安装器 Authenticode 校验(编入源)
    target_link_libraries(tSettingsDialog PRIVATE shell32 ole32 shlwapi wintrust crypt32 version)
endif()
add_test(NAME SettingsDialog COMMAND tSettingsDialog)
set_tests_properties(SettingsDialog PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

# 片8 GPU 加速画布:perf/gpuCanvas → MainWindow 注入 QOpenGLWidget 视口
#(只构造不 show,offscreen 可跑;链 janus-ui 走真实接线)。
add_executable(tGpuCanvas GpuCanvasTest.cpp)
target_include_directories(tGpuCanvas PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tGpuCanvas PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::OpenGLWidgets Qt6::Test)
add_test(NAME GpuCanvas COMMAND tGpuCanvas)
set_tests_properties(GpuCanvas PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

add_executable(tMainWindowRhiCanvas MainWindowRhiCanvasTest.cpp)
target_include_directories(tMainWindowRhiCanvas PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tMainWindowRhiCanvas PRIVATE janus::janus-ui janus::janus-core
    janus::janus-base janus::janus-plugin-sdk Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowRhiCanvas COMMAND tMainWindowRhiCanvas)
set_tests_properties(MainWindowRhiCanvas PROPERTIES TIMEOUT 60
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;QT_FORCE_STDERR_LOGGING=set:1")
if(WIN32)
    add_test(NAME MainWindowRhiCanvasD3D11 COMMAND tMainWindowRhiCanvas
        nativeStaticPixelsAndInteractions nativeTransparentCheckerMatchesRaster
        nativeUnsupportedSourcesAndFailureReturnToRaster
        nativePyramidTilesTransformsAndFallback nativeHugeProviderAndLowResolutionPromotion
        nativeTiledCopyUsesAuthoritativeEdit)
    set_tests_properties(MainWindowRhiCanvasD3D11 PROPERTIES TIMEOUT 120 RUN_SERIAL TRUE
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:windows;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;JANUS_TEST_NATIVE_RHI=set:1;QSG_RHI_PREFER_SOFTWARE_RENDERER=set:1;QT_FORCE_STDERR_LOGGING=set:1")
endif()

# 命令面板（纯逻辑 + 视图，编入源；offscreen）。
# S-CMD 片1:接 IconRepository → 直编图标库源(中和导出宏)+ Svg。
add_executable(tCommandPalette
    CommandPaletteTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CommandPaletteModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CommandPaletteModel.h
    ${CMAKE_SOURCE_DIR}/ui/src/CommandPalette.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CommandPalette.h
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h
)
target_compile_definitions(tCommandPalette PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_include_directories(tCommandPalette PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui/include
    ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_BINARY_DIR}/ui/include)
target_link_libraries(tCommandPalette PRIVATE
    janus::janus-core janus::janus-base Qt6::Widgets Qt6::Svg Qt6::Test)
add_test(NAME CommandPalette COMMAND tCommandPalette)
set_tests_properties(CommandPalette PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

# 状态视图（欢迎/加载/错误，编入源 + CoreContext + FakeThemeService；offscreen）。
# S-STATES 片2:徽标接 IconRepository → 直编图标库源(中和导出宏)+ Svg。
add_executable(tStateView
    StateViewTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/resources/janus_brand.qrc
    ${CMAKE_SOURCE_DIR}/ui/src/StateView.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/StateView.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrandLogo.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrandLogo.h
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailLoader.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailLoader.h
)
target_compile_definitions(tStateView PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_include_directories(tStateView PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui/include
    ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_BINARY_DIR}/ui/include)
target_link_libraries(tStateView PRIVATE
    janus::janus-core janus::janus-base Qt6::Widgets Qt6::Svg Qt6::Test)
add_test(NAME StateView COMMAND tStateView)
set_tests_properties(StateView PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

# 自绘窗口控制:编译控件 + 图标库源,断言信号/状态/图标/自适应(offscreen)。
add_executable(tWindowControls
    WindowControlsTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/WindowControls.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/WindowControls.h
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h
    ${CMAKE_SOURCE_DIR}/ui/resources/janus_brand.qrc
)
target_include_directories(tWindowControls PRIVATE ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include)
target_compile_definitions(tWindowControls PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_link_libraries(tWindowControls PRIVATE Qt6::Widgets Qt6::Svg Qt6::Test)
add_test(NAME WindowControls COMMAND tWindowControls)
set_tests_properties(WindowControls PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 坞折叠手柄:编译控件 + 图标库源,断言点击信号/收起翻转/自适应/换肤(offscreen)。
add_executable(tDockToggleHandle
    DockToggleHandleTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/DockToggleHandle.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/DockToggleHandle.h
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h
)
target_include_directories(tDockToggleHandle PRIVATE ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include)
target_compile_definitions(tDockToggleHandle PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_link_libraries(tDockToggleHandle PRIVATE Qt6::Widgets Qt6::Svg Qt6::Test)
add_test(NAME DockToggleHandle COMMAND tDockToggleHandle)
set_tests_properties(DockToggleHandle PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 矢量图标库:直接编译源文件,断言渲染/着色/在册(offscreen)。
add_executable(tIconRepository
    IconRepositoryTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h
)
target_compile_definitions(tIconRepository PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_include_directories(tIconRepository PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui/include
    ${CMAKE_BINARY_DIR}/ui/include)
target_link_libraries(tIconRepository PRIVATE Qt6::Widgets Qt6::Svg Qt6::Test)
add_test(NAME IconRepository COMMAND tIconRepository)
set_tests_properties(IconRepository PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 窗口悬浮工具栏:直接编译源文件,断言按钮/信号/拖拽钳制/复位/比例记忆/自适应(offscreen)。
add_executable(tFloatToolbar
    FloatToolbarTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FloatToolbar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FloatToolbar.h
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h
)
target_include_directories(tFloatToolbar PRIVATE ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include)
target_compile_definitions(tFloatToolbar PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_link_libraries(tFloatToolbar PRIVATE Qt6::Widgets Qt6::Svg Qt6::Test)
add_test(NAME FloatToolbar COMMAND tFloatToolbar)
set_tests_properties(FloatToolbar PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 全屏悬浮控制条:直接编译源文件,断言按钮/图标/页码/信号/自适应(offscreen)。
add_executable(tFullScreenBar
    FullScreenBarTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FullScreenBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FullScreenBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h
)
target_include_directories(tFullScreenBar PRIVATE ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include)
target_compile_definitions(tFullScreenBar PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_link_libraries(tFullScreenBar PRIVATE Qt6::Widgets Qt6::Svg Qt6::Test)
add_test(NAME FullScreenBar COMMAND tFullScreenBar)
set_tests_properties(FullScreenBar PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# F14 片2:托盘快捷面板(直编源;Logger 在 janus-base)。offscreen 测结构/
# 信号/latch 因果/多屏夹取;Popup 焦点竞态留真机清单。
add_executable(tTrayFlyoutPanel
    TrayFlyoutPanelTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/resources/janus_brand.qrc
    ${CMAKE_SOURCE_DIR}/ui/src/TrayFlyoutPanel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/TrayFlyoutPanel.h
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h
    # B11-03:面板随主题(令牌)、金属头与品牌徽标。
    ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.h
)
target_include_directories(tTrayFlyoutPanel PRIVATE ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include
    ${CMAKE_SOURCE_DIR}/core/include)
target_compile_definitions(tTrayFlyoutPanel PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_link_libraries(tTrayFlyoutPanel PRIVATE
    janus::janus-core janus::janus-base Qt6::Widgets Qt6::Svg Qt6::Test)
if(WIN32)
    target_link_libraries(tTrayFlyoutPanel PRIVATE user32)   # SetForegroundWindow
endif()
add_test(NAME TrayFlyoutPanel COMMAND tTrayFlyoutPanel)
set_tests_properties(TrayFlyoutPanel PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

# F27 片3:进程级视频缩略图队列(去重/失败分类/冷却/代际;真 shell 链)。
add_executable(tVideoThumbQueue VideoThumbQueueTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/VideoThumbQueue.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/VideoThumbQueue.h)
target_compile_definitions(tVideoThumbQueue PRIVATE
    JANUS_TEST_FIXTURES="${CMAKE_SOURCE_DIR}/tests/fixtures/video")
target_include_directories(tVideoThumbQueue PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tVideoThumbQueue PRIVATE
    janus::janus-core Qt6::Gui Qt6::Test)
add_test(NAME VideoThumbQueue COMMAND tVideoThumbQueue)

# F27 片1:Shell 视频缩略图核心(tiny.mp4 夹具真提帧;jpg 环境门 QSKIP)。
add_executable(tVideoThumbnailer VideoThumbnailerTest.cpp)
target_compile_definitions(tVideoThumbnailer PRIVATE
    JANUS_TEST_FIXTURES="${CMAKE_SOURCE_DIR}/tests/fixtures/video")
target_link_libraries(tVideoThumbnailer PRIVATE
    janus::janus-core Qt6::Gui Qt6::Test)
if(WIN32)
    target_link_libraries(tVideoThumbnailer PRIVATE shell32 ole32 gdi32 propsys)
endif()
add_test(NAME VideoThumbnailer COMMAND tVideoThumbnailer)

# F35 片1:手势方向序列识别纯核心 + 内置动作目录(合成点列全离线)。
add_executable(tGestureRecognizer GestureRecognizerTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/GestureRecognizer.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/GestureActions.cpp)
target_include_directories(tGestureRecognizer PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tGestureRecognizer PRIVATE Qt6::Core Qt6::Test)
add_test(NAME GestureRecognizer COMMAND tGestureRecognizer)

# F35 片2:手势映射持久层(FakeConfig 注入,initialized 哨兵语义)。
add_executable(tGestureMap GestureMapTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/GestureMap.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/GestureRecognizer.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/GestureActions.cpp)
target_include_directories(tGestureMap PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tGestureMap PRIVATE janus::janus-base Qt6::Core Qt6::Test)
add_test(NAME GestureMap COMMAND tGestureMap)

# F35 片3:手势反馈覆盖层(offscreen:状态/文案/几何/定时)。
add_executable(tGestureOverlay GestureOverlayTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/GestureOverlay.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/GestureOverlay.h
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h)
target_include_directories(tGestureOverlay PRIVATE ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include)
target_compile_definitions(tGestureOverlay PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_link_libraries(tGestureOverlay PRIVATE Qt6::Widgets Qt6::Svg Qt6::Test)
add_test(NAME GestureOverlay COMMAND tGestureOverlay)
set_tests_properties(GestureOverlay PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# F35 片4:录制对话框(画板拖画/占用覆盖/灵敏度注入;offscreen)。
add_executable(tGestureRecordDialog GestureRecordDialogTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/GestureRecordDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/GestureRecordDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/GestureMap.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/GestureActions.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/GestureRecognizer.cpp)
target_include_directories(tGestureRecordDialog PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tGestureRecordDialog PRIVATE
    janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME GestureRecordDialog COMMAND tGestureRecordDialog)
set_tests_properties(GestureRecordDialog PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# F14 片5:驻留决策真值表(纯头文件类,4 输入 16 组合全枚举)。
add_executable(tTrayLifecycleCoordinator TrayLifecycleCoordinatorTest.cpp)
target_include_directories(tTrayLifecycleCoordinator PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tTrayLifecycleCoordinator PRIVATE Qt6::Test)
add_test(NAME TrayLifecycleCoordinator COMMAND tTrayLifecycleCoordinator)

# F14 片3:托盘胶水(probe 注入/onActivated 直调;offscreen 下
# QSystemTrayIcon 构造与 setVisible 均安全 no-op)。
add_executable(tTrayController
    TrayControllerTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/resources/janus_brand.qrc
    ${CMAKE_SOURCE_DIR}/ui/src/TrayController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/TrayController.h
    ${CMAKE_SOURCE_DIR}/ui/src/TrayFlyoutPanel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/TrayFlyoutPanel.h
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h
    ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.h
)
target_include_directories(tTrayController PRIVATE ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include
    ${CMAKE_SOURCE_DIR}/core/include)
target_compile_definitions(tTrayController PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_link_libraries(tTrayController PRIVATE
    janus::janus-core janus::janus-base Qt6::Widgets Qt6::Svg Qt6::Test)
if(WIN32)
    target_link_libraries(tTrayController PRIVATE user32)
endif()
add_test(NAME TrayController COMMAND tTrayController)
set_tests_properties(TrayController PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

# 品牌徽标:直接编译源文件,断言字标、logo 自适应与品牌图渲染(offscreen)。
add_executable(tBrandBadge
    BrandBadgeTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.h
    ${CMAKE_SOURCE_DIR}/ui/resources/janus_brand.qrc
)
target_include_directories(tBrandBadge PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tBrandBadge PRIVATE Qt6::Widgets Qt6::Test)
add_test(NAME BrandBadge COMMAND tBrandBadge)
set_tests_properties(BrandBadge PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 缩略图大小步进器:直接编译源文件,驱动 API 断言钳制/步进/信号/边界/自适应(offscreen)。
add_executable(tThumbSizeSelector
    ThumbSizeSelectorTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbSizeSelector.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbSizeSelector.h
)
target_include_directories(tThumbSizeSelector PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tThumbSizeSelector PRIVATE Qt6::Widgets Qt6::Test)
add_test(NAME ThumbSizeSelector COMMAND tThumbSizeSelector)
set_tests_properties(ThumbSizeSelector PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 批0 UI-Kit:JanusSlider 药丸滑块——QSlider 契约继承/点击跳值/拖拽/双极
# 填充方向(离屏取样)/两族滑钮/禁用态(offscreen;直编源,静态导出宏)。
add_executable(tJanusSlider
    JanusSliderTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/JanusSlider.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/JanusSlider.h
)
target_compile_definitions(tJanusSlider PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_include_directories(tJanusSlider PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include)
target_link_libraries(tJanusSlider PRIVATE Qt6::Widgets Qt6::Test)
add_test(NAME JanusSlider COMMAND tJanusSlider)
set_tests_properties(JanusSlider PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 分段控件:直接编译源文件,驱动 API 断言选中/信号/互斥/自适应(offscreen)。
add_executable(tSegmentedControl
    SegmentedControlTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SegmentedControl.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SegmentedControl.h
)
target_include_directories(tSegmentedControl PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tSegmentedControl PRIVATE Qt6::Widgets Qt6::Test)
add_test(NAME SegmentedControl COMMAND tSegmentedControl)
set_tests_properties(SegmentedControl PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 片F6b 前后对比悬浮控制条:直接编译源 + SegmentedControl,驱动 API/信号断言控件齐全/
# 默认/样式切换显隐/防回环/贴底居中(offscreen)。
add_executable(tCompareBar
    CompareBarTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CompareBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CompareBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/SegmentedControl.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SegmentedControl.h
)
target_include_directories(tCompareBar PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tCompareBar PRIVATE Qt6::Widgets Qt6::Test)
add_test(NAME CompareBar COMMAND tCompareBar)
set_tests_properties(CompareBar PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# B1-04 关于页:直编对话框与品牌部件(金属标题栏 / 金属版 Logo / 徽标),驱动
# 结构、信号、许可入口与两主题实渲染断言(offscreen)。
add_executable(tAboutDialog
    AboutDialogTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/resources/janus_brand.qrc
    ${CMAKE_SOURCE_DIR}/ui/src/AboutDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AboutDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrandLogo.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrandLogo.h
    ${CMAKE_SOURCE_DIR}/ui/src/DialogTitleBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/DialogTitleBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h
)
target_compile_definitions(tAboutDialog PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_include_directories(tAboutDialog PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui/include
    ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_BINARY_DIR}/ui/include)
target_link_libraries(tAboutDialog PRIVATE janus::janus-core Qt6::Widgets Qt6::Svg Qt6::Test)
add_test(NAME AboutDialog COMMAND tAboutDialog)
set_tests_properties(AboutDialog PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# B2-11 删除确认:直编确认框与金属标题栏,驱动两种措辞、默认按钮、「不再询问」落盘。
add_executable(tConfirmDialog
    ConfirmDialogTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/resources/janus_brand.qrc
    ${CMAKE_SOURCE_DIR}/ui/src/BrandDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrandDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/ConfirmDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ConfirmDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/DialogTitleBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/DialogTitleBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.h
    ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h
)
target_compile_definitions(tConfirmDialog PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_include_directories(tConfirmDialog PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui/include
    ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_BINARY_DIR}/ui/include)
target_link_libraries(tConfirmDialog PRIVATE
    janus::janus-core janus::janus-base Qt6::Widgets Qt6::Svg Qt6::Test)
add_test(NAME ConfirmDialog COMMAND tConfirmDialog)
set_tests_properties(ConfirmDialog PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# B2-11 文件操作:直编重命名 / 复制移动 / 同名冲突对话框与共用校验,驱动即时校验、
# 最近目标记忆、分段切换、冲突「全部」两键与后台缩略(offscreen)。
add_executable(tFileOpDialogs
    FileOpDialogsTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/resources/janus_brand.qrc
    ${CMAKE_SOURCE_DIR}/ui/src/BrandDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrandDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/FileOpDialogs.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FileOpDialogs.h
    ${CMAKE_SOURCE_DIR}/ui/src/DialogTitleBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/DialogTitleBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.h
    ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h
)
target_compile_definitions(tFileOpDialogs PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_include_directories(tFileOpDialogs PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui/include
    ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_BINARY_DIR}/ui/include)
target_link_libraries(tFileOpDialogs PRIVATE
    janus::janus-core janus::janus-base Qt6::Widgets Qt6::Concurrent Qt6::Svg Qt6::Test)
add_test(NAME FileOpDialogs COMMAND tFileOpDialogs)
set_tests_properties(FileOpDialogs PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

# B1-03 应用图标 / 文件类型图标:从源码树读 ICO,逐帧核对来源(金属 / 扁平 / 简化标志)。
add_executable(tBrandIcons BrandIconsTest.cpp)
target_compile_definitions(tBrandIcons PRIVATE JANUS_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries(tBrandIcons PRIVATE Qt6::Gui Qt6::Test)
add_test(NAME BrandIcons COMMAND tBrandIcons)
set_tests_properties(BrandIcons PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 定制状态栏控件:直接编译源文件,驱动 API 断言读出格式与色板自适应(offscreen)。
add_executable(tJanusStatusBar
    JanusStatusBarTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/JanusStatusBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/JanusStatusBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.cpp   # 品牌色金属栏底色 + 失焦叠层
    ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp   # 临时消息 ✓ / 警告 ⚠
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h
)
target_include_directories(tJanusStatusBar PRIVATE ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include)
target_compile_definitions(tJanusStatusBar PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_link_libraries(tJanusStatusBar PRIVATE janus::janus-core Qt6::Widgets Qt6::Svg Qt6::Test)
add_test(NAME JanusStatusBar COMMAND tJanusStatusBar)
set_tests_properties(JanusStatusBar PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 幻灯片控制器（纯逻辑，编入源；offscreen）。
add_executable(tSlideshowController
    SlideshowControllerTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowController.h
)
target_include_directories(tSlideshowController PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/include)
target_link_libraries(tSlideshowController PRIVATE
    janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME SlideshowController COMMAND tSlideshowController)
set_tests_properties(SlideshowController PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

# 幻灯片窗口（呈现冒烟，编入源 + 控制器 + CoreContext builtin sources；offscreen）。
add_executable(tSlideshowWindow
    SlideshowWindowTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowWindow.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowWindow.h
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowImageLoader.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowImageLoader.h
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowMusicController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowMusicController.h
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowMusicQtBackend.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowController.h
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h
    ${CMAKE_SOURCE_DIR}/ui/src/JanusSlider.cpp        # 片2:UI-Kit 滑杆
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/JanusSlider.h
    ${CMAKE_SOURCE_DIR}/ui/src/SegmentedControl.cpp   # 片2:段选
    ${CMAKE_SOURCE_DIR}/ui/src/SegmentedControl.h
    ${CMAKE_SOURCE_DIR}/ui/src/SettingsForm.cpp       # 片2:JanusSwitch
    ${CMAKE_SOURCE_DIR}/ui/src/SettingsForm.h
    ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.cpp           # SettingsForm 主题卡依赖
    ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.h
)
target_compile_definitions(tSlideshowWindow PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_include_directories(tSlideshowWindow PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui/include
    ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_BINARY_DIR}/ui/include)
target_link_libraries(tSlideshowWindow PRIVATE
    janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Concurrent Qt6::Svg Qt6::Test Qt6::Multimedia)
add_test(NAME SlideshowWindow COMMAND tSlideshowWindow)
set_tests_properties(SlideshowWindow PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

# 信息与管理 · 纯函数模型（属性分组/历史分桶/插件分 tier；无 widget，GUILESS）。
add_executable(tInfoManagerModel
    InfoManagerModelTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/InfoManagerModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/InfoManagerModel.h
)
target_include_directories(tInfoManagerModel PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/include)
target_link_libraries(tInfoManagerModel PRIVATE
    janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Test)
add_test(NAME InfoManagerModel COMMAND tInfoManagerModel)
set_tests_properties(InfoManagerModel PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

# 信息与管理 · 统一对话框（轨 + 堆叠三页；编入源 + 模型 + 直方图；offscreen）。
add_executable(tInfoManagerDialog
    InfoManagerDialogTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/InfoManagerDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/InfoManagerDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/InfoManagerModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/InfoManagerModel.h
    # S17:插件页走插件中心同一投影与状态胶囊。
    ${CMAKE_SOURCE_DIR}/ui/src/PluginHubModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PluginHubModel.h
    ${CMAKE_SOURCE_DIR}/ui/src/PluginStatusPill.h
    ${CMAKE_SOURCE_DIR}/ui/src/ImageHistogram.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageHistogram.h
    # B5-10「按原图精确计算」开关。
    ${CMAKE_SOURCE_DIR}/ui/src/SettingsForm.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SettingsForm.h
    # B5-10/11 起用图标库与品牌确认框(清空历史)。
    ${CMAKE_SOURCE_DIR}/ui/src/ConfirmDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ConfirmDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrandDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrandDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/DialogTitleBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/DialogTitleBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.h
    ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h
    ${CMAKE_SOURCE_DIR}/ui/resources/janus_brand.qrc
)
target_compile_definitions(tInfoManagerDialog PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_include_directories(tInfoManagerDialog PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include
    ${CMAKE_SOURCE_DIR}/core/include)
target_link_libraries(tInfoManagerDialog PRIVATE
    janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Widgets Qt6::Svg Qt6::Concurrent Qt6::Test)
add_test(NAME InfoManagerDialog COMMAND tInfoManagerDialog)
set_tests_properties(InfoManagerDialog PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

# 对比选片 · 控制器 + 窗格几何（纯逻辑，GUILESS）。
add_executable(tCompareController
    CompareControllerTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CompareController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CompareController.h
)
target_include_directories(tCompareController PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tCompareController PRIVATE Qt6::Gui Qt6::Test)
add_test(NAME CompareController COMMAND tCompareController)
set_tests_properties(CompareController PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")

# 对比选片 · 窗口冒烟（编入源 + 控制器 + ThumbnailModel/Loader + CoreContext builtin sources；offscreen）。
add_executable(tCompareWindow
    CompareWindowTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CompareWindow.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CompareWindow.h
    ${CMAKE_SOURCE_DIR}/ui/src/CompareController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CompareController.h
    ${CMAKE_SOURCE_DIR}/ui/src/SimilaritySort.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SimilaritySort.h
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailModel.h
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailLoader.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailLoader.h
    ${CMAKE_SOURCE_DIR}/ui/src/CullStore.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CullStore.h
    ${CMAKE_SOURCE_DIR}/ui/src/CullActions.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CullActions.h
    ${CMAKE_SOURCE_DIR}/ui/src/CompareStripDelegate.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CompareStripDelegate.h
    # B5-08 起选片确认 / 结果 / 汇总走品牌对话框,状态栏用金属条。
    ${CMAKE_SOURCE_DIR}/ui/src/ConfirmDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ConfirmDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrandDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrandDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/DialogTitleBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/DialogTitleBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.h
    ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h
    ${CMAKE_SOURCE_DIR}/ui/resources/janus_brand.qrc
)
target_compile_definitions(tCompareWindow PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_include_directories(tCompareWindow PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include
    ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_SOURCE_DIR}/base/include)
target_link_libraries(tCompareWindow PRIVATE
    janus::janus-core janus::janus-base Qt6::Widgets Qt6::Concurrent Qt6::Svg Qt6::Test)
add_test(NAME CompareWindow COMMAND tCompareWindow)
set_tests_properties(CompareWindow PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")

# 对比选片 · 裁决存储（持久化逻辑；真实 ConfigStore，GUILESS）。
add_executable(tCullStore
    CullStoreTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CullStore.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CullStore.h
)
target_include_directories(tCullStore PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/base/include)
target_link_libraries(tCullStore PRIVATE janus::janus-base Qt6::Test)
add_test(NAME CullStore COMMAND tCullStore)
set_tests_properties(CullStore PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")

# 对比选片 · 批量操作（纯 planner 注入 exists + 薄 executor 真实 FS via QTemporaryDir；GUILESS）。
add_executable(tCullActions
    CullActionsTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CullActions.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CullActions.h
    ${CMAKE_SOURCE_DIR}/ui/src/CullStore.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CullStore.h
)
target_include_directories(tCullActions PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/base/include)
target_link_libraries(tCullActions PRIVATE janus::janus-base Qt6::Test)
add_test(NAME CullActions COMMAND tCullActions)
set_tests_properties(CullActions PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")

# 插件中心 · 纯函数模型（kind/状态/投影/视图过滤/搜索/tier 分组/统计；GUILESS）。
add_executable(tPluginHubModel
    PluginHubModelTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PluginHubModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PluginHubModel.h
)
target_include_directories(tPluginHubModel PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/include)
target_link_libraries(tPluginHubModel PRIVATE
    janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Test)
add_test(NAME PluginHubModel COMMAND tPluginHubModel)
set_tests_properties(PluginHubModel PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")

# 双页模式 · 控制器（配对/翻页/方向纯逻辑，GUILESS）。
add_executable(tDualPageController
    DualPageControllerTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/DualPageController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/DualPageController.h
)
target_include_directories(tDualPageController PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tDualPageController PRIVATE Qt6::Gui Qt6::Test)
add_test(NAME DualPageController COMMAND tDualPageController)
set_tests_properties(DualPageController PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")

# 双页模式 · 窗口（编入源 + 控制器 + CoreContext builtin sources；offscreen）。
add_executable(tDualPageWindow
    DualPageWindowTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/DualPageWindow.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/DualPageWindow.h
    ${CMAKE_SOURCE_DIR}/ui/src/DualPageController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/DualPageController.h
)
target_include_directories(tDualPageWindow PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_SOURCE_DIR}/base/include)
target_link_libraries(tDualPageWindow PRIVATE
    janus::janus-core janus::janus-base Qt6::Widgets Qt6::Concurrent Qt6::Test)
add_test(NAME DualPageWindow COMMAND tDualPageWindow)
set_tests_properties(DualPageWindow PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

# 插件中心 · 窗口（编入源 + 模型；FakePluginManager 注入；offscreen）。
add_executable(tPluginHubWindow
    PluginHubWindowTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PluginHubWindow.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PluginHubWindow.h
    ${CMAKE_SOURCE_DIR}/ui/src/PluginMarketWidget.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PluginMarketWidget.h
    ${CMAKE_SOURCE_DIR}/ui/src/PluginHubModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PluginHubModel.h
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp      # B11-01:插件图标
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h
)
target_compile_definitions(tPluginHubWindow PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_include_directories(tPluginHubWindow PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include
    ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_SOURCE_DIR}/base/include)
target_link_libraries(tPluginHubWindow PRIVATE
    janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Widgets Qt6::Svg Qt6::Test Qt6::Concurrent)
add_test(NAME PluginHubWindow COMMAND tPluginHubWindow)
set_tests_properties(PluginHubWindow PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

# F32/P63 截图：纯几何/混合 DPI 合成 + 隐藏/恢复/取消/并发入口（offscreen）。
add_executable(tScreenshotCapture
    ScreenshotCaptureTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ScreenshotCapture.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ScreenshotCapture.h
)
target_include_directories(tScreenshotCapture PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tScreenshotCapture PRIVATE janus::janus-ui janus::janus-core
    Qt6::Widgets Qt6::Test)
if(WIN32)
    target_link_libraries(tScreenshotCapture PRIVATE dwmapi user32)
endif()
add_test(NAME ScreenshotCapture COMMAND tScreenshotCapture)
set_tests_properties(ScreenshotCapture PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# F31 离线 OCR：Windows.Media.Ocr 引擎边界及真实插件 UI。识别在测试和
# 产品中均运行于工作线程，不占用 GUI 事件循环。
if(WIN32)
    add_executable(tOcrEngine
        OcrEngineTest.cpp
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/OcrEngine.cpp
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/OcrEngine.h
    )
    target_include_directories(tOcrEngine PRIVATE
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src)
    target_link_libraries(tOcrEngine PRIVATE
        Qt6::Core Qt6::Gui Qt6::Concurrent Qt6::Test windowsapp)
    add_test(NAME OcrEngine COMMAND tOcrEngine)
    set_tests_properties(OcrEngine PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

    add_executable(tOcrDialog
        OcrDialogTest.cpp
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/OcrDialog.cpp
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/OcrDialog.h
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/OcrSelectDialog.cpp
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/OcrSelectDialog.h
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/OcrEngine.cpp
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/OcrEngine.h
    )
    target_include_directories(tOcrDialog PRIVATE ${CMAKE_SOURCE_DIR}/plugins/ocr/src)
    # B4-05 起对话框用核心令牌与图标库(状态条语气色、图标); B4-T2 接入 janus::ai 本地 ONNX OCR。
    target_link_libraries(tOcrDialog PRIVATE janus::janus-ui janus::janus-core
        janus::janus-plugin-sdk janus::janus-base janus::ai
        Qt6::Widgets Qt6::Concurrent Qt6::Test windowsapp)
    add_test(NAME OcrDialog COMMAND tOcrDialog)
    set_tests_properties(OcrDialog PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-base>;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-ui>")

    # B4-T2 独立 OCR 模型后端：清单许可与校验、防篡改下载拒收、协议 4 解析与 UI 流程。
    add_executable(tOcrOnnxBackend
        OcrOnnxBackendTest.cpp
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/OcrDialog.cpp
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/OcrDialog.h
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/OcrSelectDialog.cpp
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/OcrSelectDialog.h
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/OcrEngine.cpp
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/OcrEngine.h
    )
    target_include_directories(tOcrOnnxBackend PRIVATE ${CMAKE_SOURCE_DIR}/plugins/ocr/src)
    target_link_libraries(tOcrOnnxBackend PRIVATE janus::janus-ui janus::janus-core
        janus::janus-plugin-sdk janus::janus-base janus::ai
        Qt6::Widgets Qt6::Concurrent Qt6::Network Qt6::Test windowsapp)
    add_dependencies(tOcrOnnxBackend JanusAiWorker)
    add_test(NAME OcrOnnxBackend COMMAND tOcrOnnxBackend)
    set_tests_properties(OcrOnnxBackend PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-base>;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-ui>")

    add_executable(tOcrPluginUi OcrPluginUiTest.cpp)
    target_link_libraries(tOcrPluginUi PRIVATE
        janus::janus-ui janus::janus-core janus::janus-base
        janus::janus-plugin-sdk Qt6::Widgets Qt6::Test)
    add_dependencies(tOcrPluginUi ocr)
    add_test(NAME OcrPluginUi COMMAND tOcrPluginUi)
    set_tests_properties(OcrPluginUi PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

    # B4-T3 联网表格识别：HTTPS 边界校验、逐次上传确认、超时/取消与 CSV/TSV/Markdown 导出。
    add_executable(tTableOcr
        TableOcrTest.cpp
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/TableOcrClient.cpp
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/TableOcrClient.h
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/TableOcrDialog.cpp
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/TableOcrDialog.h
    )
    target_include_directories(tTableOcr PRIVATE ${CMAKE_SOURCE_DIR}/plugins/ocr/src)
    target_link_libraries(tTableOcr PRIVATE janus::janus-base Qt6::Widgets Qt6::Network Qt6::Test)
    add_test(NAME TableOcr COMMAND tTableOcr)
    set_tests_properties(TableOcr PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-base>")
endif()

# F33 二维码：离线多码识别/生成引擎及真实插件 UI。第三方 C 解码器仅
# 编入该目标，保持宿主和其他插件的依赖边界不变。
add_executable(tQrCodeEngine
    QrCodeEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/src/QrCodeEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/src/QrCodeEngine.h
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc/quirc.c
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc/decode.c
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc/identify.c
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc/version_db.c
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/qrcodegen/qrcodegen.cpp
)
target_include_directories(tQrCodeEngine PRIVATE
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/src
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/qrcodegen)
target_link_libraries(tQrCodeEngine PRIVATE Qt6::Core Qt6::Gui Qt6::Test)
if(MSVC)
    set_source_files_properties(
        ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc/quirc.c
        ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc/decode.c
        ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc/identify.c
        ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc/version_db.c
        PROPERTIES COMPILE_OPTIONS "/W0")
endif()
add_test(NAME QrCodeEngine COMMAND tQrCodeEngine)
set_tests_properties(QrCodeEngine PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

add_executable(tQrCodePluginUi QrCodePluginUiTest.cpp)
target_link_libraries(tQrCodePluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base
    janus::janus-plugin-sdk Qt6::Widgets Qt6::Test)
add_dependencies(tQrCodePluginUi qrcode)
add_test(NAME QrCodePluginUi COMMAND tQrCodePluginUi)
set_tests_properties(QrCodePluginUi PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

# P82 轻量本地抠图：边界连通色键/软 alpha/取消护栏，以及真实插件
# 的异步预览、全尺寸应用与宿主撤销闭环。
add_executable(tMattingEngine
    MattingEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/matting/src/MattingEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/matting/src/MattingEngine.h
)
target_include_directories(tMattingEngine PRIVATE
    ${CMAKE_SOURCE_DIR}/plugins/matting/src
    ${CMAKE_SOURCE_DIR}/plugin-sdk/include)
target_link_libraries(tMattingEngine PRIVATE Qt6::Gui Qt6::Test)
add_test(NAME MattingEngine COMMAND tMattingEngine)
set_tests_properties(MattingEngine PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

add_executable(tMattingPluginUi MattingPluginUiTest.cpp)
target_link_libraries(tMattingPluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base
    janus::janus-plugin-sdk Qt6::Widgets Qt6::Test)
add_dependencies(tMattingPluginUi ai-matting)
add_test(NAME MattingPluginUi COMMAND tMattingPluginUi)
set_tests_properties(MattingPluginUi PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

add_executable(tAiWorker AiWorkerTest.cpp)
target_link_libraries(tAiWorker PRIVATE Qt6::Core Qt6::Gui Qt6::Test)
add_dependencies(tAiWorker JanusAiWorker)
add_test(NAME AiWorker COMMAND tAiWorker)
set_tests_properties(AiWorker PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_FORCE_STDERR_LOGGING=set:1")

add_executable(tAiModelStore AiModelStoreTest.cpp)
target_link_libraries(tAiModelStore PRIVATE janus::ai Qt6::Test Qt6::Concurrent)
add_dependencies(tAiModelStore JanusAiWorker)
add_test(NAME AiModelStore COMMAND tAiModelStore)
set_tests_properties(AiModelStore PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_FORCE_STDERR_LOGGING=set:1")

# B7-T1 AI 模型管理页(直接编译对话框,不联网)。
add_executable(tAiModelsDialog AiModelsDialogTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/ai-models/src/AiModelsDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/ai-models/src/AiModelsDialog.h
    ${CMAKE_SOURCE_DIR}/plugins/ai-models/src/AiDeviceDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/ai-models/src/AiDeviceDialog.h
    ${CMAKE_SOURCE_DIR}/plugins/ai-models/src/AiDialogParts.cpp)
target_include_directories(tAiModelsDialog PRIVATE ${CMAKE_SOURCE_DIR}/plugins/ai-models/src)
target_link_libraries(tAiModelsDialog PRIVATE janus::ai janus::janus-plugin-sdk Qt6::Widgets Qt6::Concurrent Qt6::Test)
add_test(NAME AiModelsDialog COMMAND tAiModelsDialog)
set_tests_properties(AiModelsDialog PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_FORCE_STDERR_LOGGING=set:1")

add_executable(tMattingModelEngine MattingModelEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/matting/src/MattingEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/matting/src/MattingModelEngine.cpp)
target_include_directories(tMattingModelEngine PRIVATE ${CMAKE_SOURCE_DIR}/plugins/matting/src)
target_link_libraries(tMattingModelEngine PRIVATE janus::ai janus::janus-core Qt6::Test)
add_dependencies(tMattingModelEngine JanusAiWorker)
add_test(NAME MattingModelEngine COMMAND tMattingModelEngine)
set_tests_properties(MattingModelEngine PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_FORCE_STDERR_LOGGING=set:1")

add_executable(tMattingModelUi MattingModelUiTest.cpp)
target_link_libraries(tMattingModelUi PRIVATE
    janus::ai janus::janus-ui janus::janus-core janus::janus-base
    janus::janus-plugin-sdk Qt6::Widgets Qt6::Test)
add_dependencies(tMattingModelUi ai-matting JanusAiWorker)
add_test(NAME MattingModelUi COMMAND tMattingModelUi)
set_tests_properties(MattingModelUi PROPERTIES TIMEOUT 120
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")

add_executable(tSuperResolution SuperResolutionTest.cpp)
target_link_libraries(tSuperResolution PRIVATE janus::ai Qt6::Test)
add_dependencies(tSuperResolution JanusAiWorker)
add_test(NAME SuperResolution COMMAND tSuperResolution)
set_tests_properties(SuperResolution PROPERTIES TIMEOUT 180
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_FORCE_STDERR_LOGGING=set:1")

add_executable(tUpscaleEngine UpscaleEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/ai-upscale/src/UpscaleEngine.cpp)
target_include_directories(tUpscaleEngine PRIVATE ${CMAKE_SOURCE_DIR}/plugins/ai-upscale/src)
target_link_libraries(tUpscaleEngine PRIVATE janus::ai janus::janus-core Qt6::Test)
add_dependencies(tUpscaleEngine JanusAiWorker)
add_test(NAME UpscaleEngine COMMAND tUpscaleEngine)
set_tests_properties(UpscaleEngine PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_FORCE_STDERR_LOGGING=set:1")

# B7-T2 超分处理前检查对话框。
add_executable(tUpscalePrecheckDialog UpscalePrecheckDialogTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/ai-upscale/src/UpscaleEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/ai-upscale/src/UpscalePrecheckDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/ai-upscale/src/UpscalePrecheckDialog.h)
target_include_directories(tUpscalePrecheckDialog PRIVATE ${CMAKE_SOURCE_DIR}/plugins/ai-upscale/src)
target_link_libraries(tUpscalePrecheckDialog PRIVATE janus::ai janus::janus-core Qt6::Widgets Qt6::Test)
add_test(NAME UpscalePrecheckDialog COMMAND tUpscalePrecheckDialog)
set_tests_properties(UpscalePrecheckDialog PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_FORCE_STDERR_LOGGING=set:1")

add_executable(tUpscalePluginUi UpscalePluginUiTest.cpp)
target_link_libraries(tUpscalePluginUi PRIVATE
    janus::ai janus::janus-ui janus::janus-core janus::janus-base
    janus::janus-plugin-sdk Qt6::Widgets Qt6::Test)
add_dependencies(tUpscalePluginUi ai-upscale JanusAiWorker)
add_test(NAME UpscalePluginUi COMMAND tUpscalePluginUi)
set_tests_properties(UpscalePluginUi PROPERTIES TIMEOUT 180
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")

add_executable(tInpainting InpaintingTest.cpp)
target_link_libraries(tInpainting PRIVATE janus::ai janus::janus-base Qt6::Test)
add_dependencies(tInpainting JanusAiWorker)
add_test(NAME Inpainting COMMAND tInpainting)
set_tests_properties(Inpainting PROPERTIES TIMEOUT 180
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_FORCE_STDERR_LOGGING=set:1")

add_executable(tInpaintEngine InpaintEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/ai-inpaint/src/InpaintEngine.cpp)
target_include_directories(tInpaintEngine PRIVATE ${CMAKE_SOURCE_DIR}/plugins/ai-inpaint/src)
target_link_libraries(tInpaintEngine PRIVATE janus::ai janus::janus-core Qt6::Test)
add_dependencies(tInpaintEngine JanusAiWorker)
add_test(NAME InpaintEngine COMMAND tInpaintEngine)
set_tests_properties(InpaintEngine PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_FORCE_STDERR_LOGGING=set:1")

add_executable(tInpaintMask InpaintMaskTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/ai-inpaint/src/InpaintMask.cpp
    ${CMAKE_SOURCE_DIR}/plugins/ai-inpaint/src/InpaintCanvas.cpp)
target_include_directories(tInpaintMask PRIVATE ${CMAKE_SOURCE_DIR}/plugins/ai-inpaint/src)
target_link_libraries(tInpaintMask PRIVATE Qt6::Widgets Qt6::Test)
add_test(NAME InpaintMask COMMAND tInpaintMask)
set_tests_properties(InpaintMask PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

add_executable(tInpaintPluginUi InpaintPluginUiTest.cpp)
target_link_libraries(tInpaintPluginUi PRIVATE janus::ai janus::janus-ui janus::janus-core
    janus::janus-base janus::janus-plugin-sdk Qt6::Widgets Qt6::Test)
add_dependencies(tInpaintPluginUi ai-inpaint JanusAiWorker)
add_test(NAME InpaintPluginUi COMMAND tInpaintPluginUi)
set_tests_properties(InpaintPluginUi PROPERTIES TIMEOUT 240
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")

# Shared AI worker client: protocol, locking, bounded output and prelaunch cancellation.
add_executable(tAiWorkerClient AiWorkerClientTest.cpp)
target_include_directories(tAiWorkerClient PRIVATE ${CMAKE_SOURCE_DIR}/libs/ai/src ${CMAKE_SOURCE_DIR}/base/src)
target_link_libraries(tAiWorkerClient PRIVATE janus::ai janus::janus-base Qt6::Test)
add_test(NAME AiWorkerClient COMMAND tAiWorkerClient)
set_tests_properties(AiWorkerClient PROPERTIES TIMEOUT 120
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_FORCE_STDERR_LOGGING=set:1")

# Official marketplace: real CMS policy and async management UI.
add_executable(tMarketSignature MarketSignatureTest.cpp)
target_include_directories(tMarketSignature PRIVATE ${CMAKE_SOURCE_DIR}/plugin-sdk/src)
target_link_libraries(tMarketSignature PRIVATE janus::janus-plugin-sdk Qt6::Test)
add_test(NAME MarketSignature COMMAND tMarketSignature)
set_tests_properties(MarketSignature PROPERTIES TIMEOUT 120
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_FORCE_STDERR_LOGGING=set:1")

add_executable(tPluginMarketWidget PluginMarketWidgetTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PluginMarketWidget.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PluginMarketWidget.h)
target_include_directories(tPluginMarketWidget PRIVATE ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/include)
# B11-02:状态胶囊取主题令牌色(janus-core)。
target_link_libraries(tPluginMarketWidget PRIVATE janus::janus-core janus::janus-plugin-sdk Qt6::Widgets Qt6::Test Qt6::Concurrent)
add_test(NAME PluginMarketWidget COMMAND tPluginMarketWidget)
set_tests_properties(PluginMarketWidget PROPERTIES TIMEOUT 120
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;QT_FORCE_STDERR_LOGGING=set:1;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

add_executable(tPluginMarketplace PluginMarketplaceTest.cpp)
target_link_libraries(tPluginMarketplace PRIVATE janus::janus-plugin-sdk Qt6::Test)
add_test(NAME PluginMarketplace COMMAND tPluginMarketplace)
set_tests_properties(PluginMarketplace PROPERTIES TIMEOUT 120
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_FORCE_STDERR_LOGGING=set:1")

# Slideshow loading: asynchronous coordination independent of the window.
add_executable(tSlideshowImageLoader SlideshowImageLoaderTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowImageLoader.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowImageLoader.h)
target_include_directories(tSlideshowImageLoader PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tSlideshowImageLoader PRIVATE janus::janus-core janus::janus-base Qt6::Test Qt6::Concurrent)
add_test(NAME SlideshowImageLoader COMMAND tSlideshowImageLoader)
set_tests_properties(SlideshowImageLoader PROPERTIES TIMEOUT 120
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_FORCE_STDERR_LOGGING=set:1")

# Slideshow music: deterministic transport state plus opt-in real PCM decoding.
foreach(_async_image_target tCompareWindow tSlideshowWindow tSlideshowImageLoader tDualPageWindow)
    target_sources(${_async_image_target} PRIVATE
        ${CMAKE_SOURCE_DIR}/ui/src/ImageLoadCoordinator.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/ImageLoadCoordinator.h)
endforeach()

if(JANUS_BUILD_QT_PAINT_DIAGNOSTICS)
    get_target_property(_qt_probe_sources tCompareWindow SOURCES)
    list(FILTER _qt_probe_sources EXCLUDE REGEX "(^|/)CompareWindowTest\\.cpp$")
    add_executable(tQtPaintProbeTest QtPaintProbeTest.cpp GuiWindowStackProbe.h ${_qt_probe_sources})
    # 源列表抄自 tCompareWindow(含品牌对话框 / 金属条 / 图标库):编译选项与链接同步。
    target_compile_definitions(tQtPaintProbeTest PRIVATE JANUS_PERF_QT_PRIVATE_DIAGNOSTICS=1
        JANUS_UI_API_STATIC_DEFINE)
    target_include_directories(tQtPaintProbeTest PRIVATE ${CMAKE_SOURCE_DIR}/ui/src
        ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include)
    target_link_libraries(tQtPaintProbeTest PRIVATE janus::janus-core janus::janus-base
        Qt6::WidgetsPrivate Qt6::Concurrent Qt6::Svg Qt6::Test)
    if(WIN32)
        target_link_libraries(tQtPaintProbeTest PRIVATE Psapi)
    endif()
    add_test(NAME QtPaintProbe COMMAND tQtPaintProbeTest)
    set_tests_properties(QtPaintProbe PROPERTIES TIMEOUT 60
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
endif()

add_executable(tSlideshowMusic SlideshowMusicTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowMusicController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowMusicController.h)
target_include_directories(tSlideshowMusic PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tSlideshowMusic PRIVATE Qt6::Core Qt6::Test)
add_test(NAME SlideshowMusic COMMAND tSlideshowMusic)

add_executable(tSlideshowMusicRuntime SlideshowMusicRuntimeTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowMusicController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowMusicController.h
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowMusicQtBackend.cpp)
target_include_directories(tSlideshowMusicRuntime PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tSlideshowMusicRuntime PRIVATE Qt6::Multimedia Qt6::Test)
add_test(NAME SlideshowMusicRuntime COMMAND tSlideshowMusicRuntime)
set_tests_properties(SlideshowMusic SlideshowMusicRuntime PROPERTIES TIMEOUT 120
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;QT_QPA_PLATFORM=set:offscreen;QT_FORCE_STDERR_LOGGING=set:1")

# Idle conversion coordinates document, editor and actual canvas presentation.
add_executable(tPixelResidencyController PixelResidencyControllerTest.cpp
    ${CMAKE_SOURCE_DIR}/core/src/DocumentSession.cpp
    ${CMAKE_SOURCE_DIR}/core/src/DocumentSession.h)
target_include_directories(tPixelResidencyController PRIVATE ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/src)
target_link_libraries(tPixelResidencyController PRIVATE janus::janus-ui janus::janus-core janus::janus-base
    janus::janus-plugin-sdk Qt6::Widgets Qt6::Test)
add_test(NAME PixelResidencyController COMMAND tPixelResidencyController)
set_tests_properties(PixelResidencyController PROPERTIES TIMEOUT 180
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")

# Exact immutable pixel backing; independent of document/view integration.
add_executable(tExactImageBacking ExactImageBackingTest.cpp)
target_link_libraries(tExactImageBacking PRIVATE janus::janus-core Qt6::Test)
add_test(NAME ExactImageBacking COMMAND tExactImageBacking)
add_executable(tExactImageBackingStore ExactImageBackingStoreTest.cpp)
target_link_libraries(tExactImageBackingStore PRIVATE janus::janus-core Qt6::Test)
add_test(NAME ExactImageBackingStore COMMAND tExactImageBackingStore)
set_tests_properties(ExactImageBackingStore PROPERTIES TIMEOUT 180
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")
add_executable(tExactImageBackingProof ExactImageBackingProofTest.cpp)
target_link_libraries(tExactImageBackingProof PRIVATE janus::janus-core Qt6::Test)
add_test(NAME ExactImageBackingProof COMMAND tExactImageBackingProof)
set_tests_properties(ExactImageBackingProof PROPERTIES TIMEOUT 180
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")
set_tests_properties(ExactImageBacking PROPERTIES TIMEOUT 120
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")

# Pyramid providers, document lifecycle, and visible-region rendering.
add_executable(tExactImagePyramid ExactImagePyramidTest.cpp)
target_link_libraries(tExactImagePyramid PRIVATE janus::janus-core Qt6::Test)
add_test(NAME ExactImagePyramid COMMAND tExactImagePyramid)
set_tests_properties(ExactImagePyramid PROPERTIES TIMEOUT 180
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")

add_executable(tImagePyramid ImagePyramidTest.cpp)
target_link_libraries(tImagePyramid PRIVATE janus::janus-core Qt6::Test)
add_test(NAME ImagePyramid COMMAND tImagePyramid)

add_executable(tDocumentSessionPyramid DocumentSessionPyramidTest.cpp
    ${CMAKE_SOURCE_DIR}/core/src/DocumentSession.cpp
    ${CMAKE_SOURCE_DIR}/core/src/DocumentSession.h)
target_include_directories(tDocumentSessionPyramid PRIVATE ${CMAKE_SOURCE_DIR}/core/src)
target_link_libraries(tDocumentSessionPyramid PRIVATE janus::janus-core janus::janus-plugin-sdk Qt6::Test)
add_test(NAME DocumentSessionPyramid COMMAND tDocumentSessionPyramid)

add_executable(tPyramidRenderer PyramidRendererTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PyramidRenderer.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PyramidRenderer.h)
target_include_directories(tPyramidRenderer PRIVATE ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include)
target_compile_definitions(tPyramidRenderer PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_link_libraries(tPyramidRenderer PRIVATE janus::janus-core Qt6::Widgets Qt6::Test)
add_test(NAME PyramidRenderer COMMAND tPyramidRenderer)

get_target_property(_pyramidViewSources tImageViewMagnifier SOURCES)
list(REMOVE_ITEM _pyramidViewSources ImageViewMagnifierTest.cpp)
add_executable(tImageViewPyramid ImageViewPyramidTest.cpp ${_pyramidViewSources})
target_include_directories(tImageViewPyramid PRIVATE ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include)
target_compile_definitions(tImageViewPyramid PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_link_libraries(tImageViewPyramid PRIVATE janus::janus-core janus::janus-plugin-sdk Qt6::Widgets Qt6::Test Qt6::Svg)
add_test(NAME ImageViewPyramid COMMAND tImageViewPyramid)

add_executable(tImageViewBacking ImageViewBackingTest.cpp)
target_include_directories(tImageViewBacking PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tImageViewBacking PRIVATE janus::janus-ui janus::janus-core Qt6::Widgets Qt6::Test)
add_test(NAME ImageViewBacking COMMAND tImageViewBacking)
set_tests_properties(ImageViewBacking PROPERTIES TIMEOUT 120
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")
if(WIN32)
    add_test(NAME ImageViewBackingD3D11 COMMAND tImageViewBacking
        nativeStaticRhiReplacementUsesSubmittedFrameAndReleasesCpuTile
        nativeBackendFailureFallsBackBeforeAcknowledgement)
    set_tests_properties(ImageViewBackingD3D11 PROPERTIES TIMEOUT 120 RUN_SERIAL TRUE
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:windows;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;JANUS_TEST_NATIVE_RHI=set:1;QSG_RHI_PREFER_SOFTWARE_RENDERER=set:1;QT_FORCE_STDERR_LOGGING=set:1")
endif()

add_executable(tMainWindowPyramid MainWindowPyramidTest.cpp)
target_include_directories(tMainWindowPyramid PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tMainWindowPyramid PRIVATE janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowPyramid COMMAND tMainWindowPyramid)

set_tests_properties(ImagePyramid DocumentSessionPyramid PyramidRenderer ImageViewPyramid MainWindowPyramid PROPERTIES TIMEOUT 180
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")

if(JANUS_HAS_TIFF)
    add_executable(tTiffPerfBenchmark TiffPerfBenchmark.cpp)
    target_link_libraries(tTiffPerfBenchmark PRIVATE janus::janus-core janus::janus-base TIFF::tiff Qt6::Gui)
    add_executable(tTiffPyramid TiffPyramidTest.cpp
        ${CMAKE_SOURCE_DIR}/core/src/TiffPyramid.cpp
        ${CMAKE_SOURCE_DIR}/core/src/TiffImageSource.cpp
        ${CMAKE_SOURCE_DIR}/core/src/FloatNormalize.cpp)
    target_include_directories(tTiffPyramid PRIVATE ${CMAKE_SOURCE_DIR}/core/src)
    target_link_libraries(tTiffPyramid PRIVATE janus::janus-core janus::janus-base TIFF::tiff Qt6::Test)
    add_test(NAME TiffPyramid COMMAND tTiffPyramid)
    set_tests_properties(TiffPyramid PROPERTIES TIMEOUT 240
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")
endif()

# QRhi texture rendering/readback. Native D3D11 pixel tests are enabled by
# JANUS_TEST_NATIVE_RHI=1 with the windows platform; baseline covers lifecycle.
add_executable(tRhiResidencyWidget RhiResidencyWidgetTest.cpp)
target_include_directories(tRhiResidencyWidget PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tRhiResidencyWidget PRIVATE janus::janus-ui Qt6::Widgets Qt6::Test)
add_test(NAME RhiResidencyWidget COMMAND tRhiResidencyWidget)
set_tests_properties(RhiResidencyWidget PROPERTIES TIMEOUT 60
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")

if(WIN32)
    add_test(NAME RhiResidencyWidgetD3D11 COMMAND tRhiResidencyWidget
        nullResourceLifecycleLocksBackend
        d3d11RendersImageAndResizes d3d11TransparentEdgeHasNoHalo
        d3d11AsyncReadbackPreservesSource d3d11CancelReplaceAndDestroy
        d3d11HiddenRequestTimesOut d3d11SourceTransformAndFrames
        d3d11CanvasBackgroundAndOverlay d3d11PyramidBudgetPanAndReplacement
        d3d11PyramidHalosRotationAndDpr)
    set_tests_properties(RhiResidencyWidgetD3D11 PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:windows;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;JANUS_TEST_NATIVE_RHI=set:1;QSG_RHI_PREFER_SOFTWARE_RENDERER=set:1;QT_FORCE_STDERR_LOGGING=set:1")
endif()

# Direct-compiled ImageView tests exercise the same renderer dependencies as
# janus-ui, without importing a second ImageView class from the shared library.
get_property(_canvas_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
foreach(_canvas_target IN LISTS _canvas_targets)
    get_target_property(_canvas_sources ${_canvas_target} SOURCES)
    if("${CMAKE_SOURCE_DIR}/ui/src/ImageView.cpp" IN_LIST _canvas_sources)
        target_sources(${_canvas_target} PRIVATE
            ${CMAKE_SOURCE_DIR}/ui/src/RhiResidencyWidget.cpp
            ${CMAKE_SOURCE_DIR}/ui/src/RhiResidencyWidget.h
            ${CMAKE_SOURCE_DIR}/ui/src/GpuProbe.cpp)
        target_link_libraries(${_canvas_target} PRIVATE Qt6::GuiPrivate)
        qt_add_shaders(${_canvas_target} ${_canvas_target}_residency_shaders
            PREFIX "/janus/shaders" BASE "${CMAKE_SOURCE_DIR}/ui/resources/shaders"
            GLSL "300 es,330"
            FILES "${CMAKE_SOURCE_DIR}/ui/resources/shaders/residency.vert"
                  "${CMAKE_SOURCE_DIR}/ui/resources/shaders/residency.frag")
    endif()
endforeach()

# Daily workflow: actual crop/annotation/mosaic plugin dialogs, shared toolbar
# and context-menu actions, host undo/redo, safe-copy UI and lossless reopen.
add_executable(tMainWindowDailyEditChain MainWindowDailyEditChainTest.cpp)
target_link_libraries(tMainWindowDailyEditChain PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tMainWindowDailyEditChain geometry annotation mosaic)
add_test(NAME MainWindowDailyEditChain COMMAND tMainWindowDailyEditChain)
set_tests_properties(MainWindowDailyEditChain PROPERTIES TIMEOUT 60
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")

# F45: multi-tab viewing (pure tab model + EditorSession handoff & MainWindow E2E).
add_executable(tViewerTabModel
    ViewerTabModelTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ViewerTabModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ViewerTabModel.h
    ${CMAKE_SOURCE_DIR}/ui/src/EditHistory.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/EditHistory.h
)
target_compile_definitions(tViewerTabModel PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_include_directories(tViewerTabModel PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui/include
    ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_BINARY_DIR}/ui/include)
target_link_libraries(tViewerTabModel PRIVATE
    janus::janus-core janus::janus-base Qt6::Widgets Qt6::Concurrent Qt6::Test)
add_test(NAME ViewerTabModel COMMAND tViewerTabModel)
set_tests_properties(ViewerTabModel PROPERTIES TIMEOUT 60
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")

add_executable(tMainWindowTabs MainWindowTabsTest.cpp)
target_include_directories(tMainWindowTabs PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tMainWindowTabs PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowTabs COMMAND tMainWindowTabs)
set_tests_properties(MainWindowTabs PROPERTIES TIMEOUT 90
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")

# Test windows are often launched directly while reviewing a feature.  Give
# them the same product icon so a runner is not mistaken for an old build or
# an unrelated generic Qt application.  This only affects Windows test
# executables; the release application's resource remains in app/.
if(WIN32)
    find_program(JANUS_POWERSHELL_EXECUTABLE NAMES pwsh powershell REQUIRED)
    add_test(NAME WindowsExecutableResources
        COMMAND "${JANUS_POWERSHELL_EXECUTABLE}" -NoProfile -ExecutionPolicy Bypass
                -File "${CMAKE_SOURCE_DIR}/scripts/tests/test-windows-executable-resources.ps1"
                -Executable "$<TARGET_FILE:JanusPic>"
                -ExpectedVersion "${PROJECT_VERSION}")
    set_tests_properties(WindowsExecutableResources PROPERTIES TIMEOUT 60)
    get_property(_janus_test_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    foreach(_janus_test_target IN LISTS _janus_test_targets)
        get_target_property(_janus_test_type ${_janus_test_target} TYPE)
        if(_janus_test_type STREQUAL "EXECUTABLE")
            target_sources(${_janus_test_target} PRIVATE
                ${CMAKE_SOURCE_DIR}/app/resources/JanusPic.rc)
        endif()
    endforeach()
endif()
