# Qt Test suites and standalone targets.
# Consolidated via SuiteRunner.h (--suite <Key>) to reduce MSBuild target count
# while keeping every test class isolated in its own process and preserving 100% of CTest names.

function(janus_add_suite_dispatch TARGET_NAME)
    set(options)
    set(oneValueArgs)
    set(multiValueArgs ENTRIES)
    cmake_parse_arguments(_arg "${options}" "${oneValueArgs}" "${multiValueArgs}" ${ARGN})
    set(_externs "")
    set(_table "")
    foreach(_entry IN LISTS _arg_ENTRIES)
        string(APPEND _externs "extern int run_${_entry}(int argc, char** argv);\n")
        string(APPEND _table "        JANUS_SUITE_ENTRY(${_entry}),\n")
    endforeach()
    set(_main_cpp "${CMAKE_CURRENT_BINARY_DIR}/${TARGET_NAME}_SuiteMain.cpp")
    file(GENERATE OUTPUT "${_main_cpp}" CONTENT
"#include \"SuiteRunner.h\"\n\n${_externs}\nint main(int argc, char** argv) {\n    static const janus::test::SuiteEntry kEntries[] = {\n${_table}    };\n    return janus::test::runSuiteMain(argc, argv, kEntries);\n}\n")
    target_sources(${TARGET_NAME} PRIVATE "${_main_cpp}")
    target_compile_definitions(${TARGET_NAME} PRIVATE JANUS_SUITE_BUILD=1)
    target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
endfunction()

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

set(_plugin_fixture_root "$<TARGET_FILE_DIR:tPluginSdkSuite>/plugin-manager-fixtures")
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

set(_janus_compare_window_sources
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
    ${CMAKE_SOURCE_DIR}/ui/resources/janus_brand.qrc
    ${CMAKE_SOURCE_DIR}/ui/src/ImageLoadCoordinator.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageLoadCoordinator.h
)

file(GLOB _test_lensfun_xml CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/plugins/lens-correction/data/lensfun/*.xml")

# ---- tImageViewSuite (11 suites) ----
add_executable(tImageViewSuite
    ImageViewOrientationTest.cpp
    ImageViewDeepColorTest.cpp
    ImageViewThemeTest.cpp
    ImageViewColorPickerTest.cpp
    ImageViewAnimationTest.cpp
    ImageViewApngTest.cpp
    ImageViewCropTest.cpp
    ImageViewLockTest.cpp
    ImageViewCompareTest.cpp
    ImageViewMagnifierTest.cpp
    ImageViewPyramidTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageCompareRenderer.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageCompareRenderer.h
    ${CMAKE_SOURCE_DIR}/ui/src/ImageCropController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageCropController.h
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
    ${CMAKE_SOURCE_DIR}/ui/src/SegmentedControl.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/MagnifierPanel.h
    ${CMAKE_SOURCE_DIR}/ui/src/GestureRecognizer.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/GestureRecognizer.h
    ${CMAKE_SOURCE_DIR}/ui/src/GestureOverlay.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/GestureOverlay.h
)
janus_add_suite_dispatch(tImageViewSuite ENTRIES ImageViewOrientation ImageViewDeepColor ImageViewTheme ImageViewColorPicker ImageViewAnimation ImageViewApng ImageViewCrop ImageViewLock ImageViewCompare ImageViewMagnifier ImageViewPyramid)
target_include_directories(tImageViewSuite PRIVATE ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_SOURCE_DIR}/plugin-sdk/include ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include)
target_compile_definitions(tImageViewSuite PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_link_libraries(tImageViewSuite PRIVATE janus::janus-core janus::janus-ui-kit Qt6::Widgets Qt6::Test janus::janus-plugin-sdk Qt6::Svg)
add_test(NAME ImageViewOrientation COMMAND tImageViewSuite --suite ImageViewOrientation)
set_tests_properties(ImageViewOrientation PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME ImageViewDeepColor COMMAND tImageViewSuite --suite ImageViewDeepColor)
add_test(NAME ImageViewTheme COMMAND tImageViewSuite --suite ImageViewTheme)
set_tests_properties(ImageViewTheme PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME ImageViewColorPicker COMMAND tImageViewSuite --suite ImageViewColorPicker)
set_tests_properties(ImageViewColorPicker PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME ImageViewAnimation COMMAND tImageViewSuite --suite ImageViewAnimation)
set_tests_properties(ImageViewAnimation PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME ImageViewApng COMMAND tImageViewSuite --suite ImageViewApng)
set_tests_properties(ImageViewApng PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME ImageViewCrop COMMAND tImageViewSuite --suite ImageViewCrop)
set_tests_properties(ImageViewCrop PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME ImageViewLock COMMAND tImageViewSuite --suite ImageViewLock)
add_test(NAME ImageViewCompare COMMAND tImageViewSuite --suite ImageViewCompare)
set_tests_properties(ImageViewCompare PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME ImageViewMagnifier COMMAND tImageViewSuite --suite ImageViewMagnifier)
set_tests_properties(ImageViewMagnifier PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME ImageViewPyramid COMMAND tImageViewSuite --suite ImageViewPyramid)
set_tests_properties(ImageViewPyramid PROPERTIES TIMEOUT 180 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")

# ---- tFileBrowserSuite (12 suites) ----
add_executable(tFileBrowserSuite
    FileBrowserWindowE2ETest.cpp
    ThumbnailGridViewTest.cpp
    BrowseDetailsViewTest.cpp
    BrowseModelTest.cpp
    BreadcrumbBarTest.cpp
    ArchiveModeBarTest.cpp
    ArchiveTreePanelTest.cpp
    FolderTreePanelTest.cpp
    FileInfoPanelTest.cpp
    XmpSidecarTest.cpp
    ThumbnailModelTest.cpp
    ThumbnailLoaderTest.cpp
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
    ${CMAKE_SOURCE_DIR}/ui/src/CullStore.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CullStore.h
    ${CMAKE_SOURCE_DIR}/ui/src/ArchiveTreeNode.h
    ${CMAKE_SOURCE_DIR}/ui/src/ArchiveModeBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ArchiveModeBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/ArchiveTreePanel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ArchiveTreePanel.h
    ${CMAKE_SOURCE_DIR}/ui/src/VideoThumbQueue.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/VideoThumbQueue.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrandDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrandDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/ConfirmDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/DuplicateCleanerWindow.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/DuplicateCleanerWindow.h
    ${CMAKE_SOURCE_DIR}/ui/src/MetadataPrivacyDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/MetadataPrivacyDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/FileOpDialogs.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FileOpDialogs.h
    ${CMAKE_SOURCE_DIR}/ui/src/ConfirmDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/DialogTitleBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/DialogTitleBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.h
    ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.h
    ${CMAKE_SOURCE_DIR}/ui/resources/janus_brand.qrc
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailModel.h
)
janus_add_suite_dispatch(tFileBrowserSuite ENTRIES FileBrowserWindowE2E ThumbnailGridView BrowseDetailsView BrowseModel BreadcrumbBar ArchiveModeBar ArchiveTreePanel FolderTreePanel FileInfoPanel XmpSidecar ThumbnailModel ThumbnailLoader)
target_include_directories(tFileBrowserSuite PRIVATE ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_BINARY_DIR}/ui/include)
target_compile_definitions(tFileBrowserSuite PRIVATE JANUS_UI_API_STATIC_DEFINE JANUS_TEST_FIXTURES="${CMAKE_SOURCE_DIR}/tests/fixtures")
target_link_libraries(tFileBrowserSuite PRIVATE janus::janus-core janus::janus-ui-kit janus::janus-base janus::janus-plugin-sdk Qt6::Widgets Qt6::Concurrent Qt6::Svg Qt6::Test Qt6::Gui)
if(JANUS_HAS_LIBARCHIVE)
    target_compile_definitions(tFileBrowserSuite PRIVATE JANUS_TEST_HAS_LIBARCHIVE=1)
    target_link_libraries(tFileBrowserSuite PRIVATE janus::libarchive)
endif()
add_test(NAME ThumbnailLoader COMMAND tFileBrowserSuite --suite ThumbnailLoader)
add_test(NAME ThumbnailModel COMMAND tFileBrowserSuite --suite ThumbnailModel)
set_tests_properties(ThumbnailModel PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME ThumbnailGridView COMMAND tFileBrowserSuite --suite ThumbnailGridView)
set_tests_properties(ThumbnailGridView PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME BrowseDetailsView COMMAND tFileBrowserSuite --suite BrowseDetailsView)
set_tests_properties(BrowseDetailsView PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME FileBrowserWindowE2E COMMAND tFileBrowserSuite --suite FileBrowserWindowE2E)
set_tests_properties(FileBrowserWindowE2E PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/LibArchive/bin")
add_test(NAME BrowseModel COMMAND tFileBrowserSuite --suite BrowseModel)
set_tests_properties(BrowseModel PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/LibArchive/bin")
add_test(NAME BreadcrumbBar COMMAND tFileBrowserSuite --suite BreadcrumbBar)
set_tests_properties(BreadcrumbBar PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME ArchiveModeBar COMMAND tFileBrowserSuite --suite ArchiveModeBar)
set_tests_properties(ArchiveModeBar PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME ArchiveTreePanel COMMAND tFileBrowserSuite --suite ArchiveTreePanel)
set_tests_properties(ArchiveTreePanel PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME FolderTreePanel COMMAND tFileBrowserSuite --suite FolderTreePanel)
set_tests_properties(FolderTreePanel PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME FileInfoPanel COMMAND tFileBrowserSuite --suite FileInfoPanel)
set_tests_properties(FileInfoPanel PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME XmpSidecar COMMAND tFileBrowserSuite --suite XmpSidecar)
set_tests_properties(XmpSidecar PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-base>")

# ---- tVideoThumbSuite (2 suites) ----
add_executable(tVideoThumbSuite
    VideoThumbQueueTest.cpp
    VideoThumbnailerTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/VideoThumbQueue.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/VideoThumbQueue.h
)
janus_add_suite_dispatch(tVideoThumbSuite ENTRIES VideoThumbQueue VideoThumbnailer)
target_include_directories(tVideoThumbSuite PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_compile_definitions(tVideoThumbSuite PRIVATE JANUS_TEST_FIXTURES="${CMAKE_SOURCE_DIR}/tests/fixtures/video")
target_link_libraries(tVideoThumbSuite PRIVATE janus::janus-core Qt6::Gui Qt6::Test)
if(WIN32)
    target_link_libraries(tVideoThumbSuite PRIVATE shell32 ole32 gdi32 propsys)
endif()
add_test(NAME VideoThumbQueue COMMAND tVideoThumbSuite --suite VideoThumbQueue)
add_test(NAME VideoThumbnailer COMMAND tVideoThumbSuite --suite VideoThumbnailer)

# ---- tUiChromeWidgets (40 suites) ----
add_executable(tUiChromeWidgets
    WindowControlsTest.cpp
    DockToggleHandleTest.cpp
    IconRepositoryTest.cpp
    FloatToolbarTest.cpp
    FullScreenBarTest.cpp
    TrayFlyoutPanelTest.cpp
    TrayControllerTest.cpp
    TrayLifecycleCoordinatorTest.cpp
    BrandBadgeTest.cpp
    BrandIconsTest.cpp
    ThumbSizeSelectorTest.cpp
    JanusSliderTest.cpp
    SegmentedControlTest.cpp
    CompareBarTest.cpp
    JanusStatusBarTest.cpp
    StateViewTest.cpp
    CommandPaletteTest.cpp
    TitleBarHitTestTest.cpp
    AerialOverlayTest.cpp
    MagnifierPanelTest.cpp
    ImageHistogramTest.cpp
    DailyToolbarLayoutTest.cpp
    GestureRecognizerTest.cpp
    GestureMapTest.cpp
    GestureOverlayTest.cpp
    NavigationHistoryTest.cpp
    PluginHubModelTest.cpp
    PluginMarketWidgetTest.cpp
    InfoManagerModelTest.cpp
    ViewerTabModelTest.cpp
    EditHistoryTest.cpp
    TaskCardTest.cpp
    EditHistoryPanelTest.cpp
    CanvasBannerTest.cpp
    CanvasToastTest.cpp
    NavEdgeArrowTest.cpp
    PagePillTest.cpp
    PlaybackBarTest.cpp
    ViewerTabBarTest.cpp
    PluginStatusPillTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/WindowControls.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/WindowControls.h
    ${CMAKE_SOURCE_DIR}/ui/resources/janus_brand.qrc
    ${CMAKE_SOURCE_DIR}/ui/src/DockToggleHandle.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/DockToggleHandle.h
    ${CMAKE_SOURCE_DIR}/ui/src/FloatToolbar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FloatToolbar.h
    ${CMAKE_SOURCE_DIR}/ui/src/FullScreenBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FullScreenBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/TrayFlyoutPanel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/TrayFlyoutPanel.h
    ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.h
    ${CMAKE_SOURCE_DIR}/ui/src/TrayController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/TrayController.h
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbSizeSelector.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbSizeSelector.h
    ${CMAKE_SOURCE_DIR}/ui/src/SegmentedControl.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SegmentedControl.h
    ${CMAKE_SOURCE_DIR}/ui/src/CompareBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CompareBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/JanusStatusBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/JanusStatusBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/StateView.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/StateView.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrandLogo.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrandLogo.h
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailLoader.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailLoader.h
    ${CMAKE_SOURCE_DIR}/ui/src/CommandPaletteModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CommandPaletteModel.h
    ${CMAKE_SOURCE_DIR}/ui/src/CommandPalette.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CommandPalette.h
    ${CMAKE_SOURCE_DIR}/ui/src/TitleBarHitTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/TitleBarHitTest.h
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.h
    ${CMAKE_SOURCE_DIR}/ui/src/MagnifierPanel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/MagnifierPanel.h
    ${CMAKE_SOURCE_DIR}/ui/src/ImageHistogram.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageHistogram.h
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/DailyToolbarLayout.h
    ${CMAKE_SOURCE_DIR}/ui/src/GestureRecognizer.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/GestureActions.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/GestureMap.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/GestureOverlay.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/GestureOverlay.h
    ${CMAKE_SOURCE_DIR}/ui/src/PluginHubModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PluginHubModel.h
    ${CMAKE_SOURCE_DIR}/ui/src/PluginMarketWidget.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PluginMarketWidget.h
    ${CMAKE_SOURCE_DIR}/ui/src/InfoManagerModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/InfoManagerModel.h
    ${CMAKE_SOURCE_DIR}/ui/src/ViewerTabModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ViewerTabModel.h
    ${CMAKE_SOURCE_DIR}/ui/src/EditHistory.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/EditHistory.h
    ${CMAKE_SOURCE_DIR}/ui/src/TaskCard.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/TaskCard.h
    ${CMAKE_SOURCE_DIR}/ui/src/EditHistoryPanel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/EditHistoryPanel.h
    ${CMAKE_SOURCE_DIR}/ui/src/CanvasBanner.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CanvasBanner.h
    ${CMAKE_SOURCE_DIR}/ui/src/CanvasToast.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CanvasToast.h
    ${CMAKE_SOURCE_DIR}/ui/src/NavEdgeArrow.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/NavEdgeArrow.h
    ${CMAKE_SOURCE_DIR}/ui/src/PagePill.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PagePill.h
    ${CMAKE_SOURCE_DIR}/ui/src/PlaybackBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PlaybackBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/AnimPlaybackController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AnimPlaybackController.h
    ${CMAKE_SOURCE_DIR}/ui/src/FrameSequencePlayer.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FrameSequencePlayer.h
    ${CMAKE_SOURCE_DIR}/ui/src/ViewerTabBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ViewerTabBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/PluginStatusPill.h
)
janus_add_suite_dispatch(tUiChromeWidgets ENTRIES WindowControls DockToggleHandle IconRepository FloatToolbar FullScreenBar TrayFlyoutPanel TrayController TrayLifecycleCoordinator BrandBadge BrandIcons ThumbSizeSelector JanusSlider SegmentedControl CompareBar JanusStatusBar StateView CommandPalette TitleBarHitTest AerialOverlay MagnifierPanel ImageHistogram DailyToolbarLayout GestureRecognizer GestureMap GestureOverlay NavigationHistory PluginHubModel PluginMarketWidget InfoManagerModel ViewerTabModel EditHistory TaskCard EditHistoryPanel CanvasBanner CanvasToast NavEdgeArrow PagePill PlaybackBar ViewerTabBar PluginStatusPill)
target_include_directories(tUiChromeWidgets PRIVATE ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include ${CMAKE_SOURCE_DIR}/plugin-sdk/include ${CMAKE_SOURCE_DIR}/core/include)
target_compile_definitions(tUiChromeWidgets PRIVATE JANUS_UI_API_STATIC_DEFINE JANUS_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries(tUiChromeWidgets PRIVATE Qt6::Widgets Qt6::Svg Qt6::Test janus::janus-core janus::janus-ui-kit janus::janus-base Qt6::Gui Qt6::Core janus::janus-plugin-sdk Qt6::Concurrent)
if(WIN32)
    target_link_libraries(tUiChromeWidgets PRIVATE user32)
endif()
add_test(NAME ImageHistogram COMMAND tUiChromeWidgets --suite ImageHistogram)
set_tests_properties(ImageHistogram PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME EditHistory COMMAND tUiChromeWidgets --suite EditHistory)
add_test(NAME TitleBarHitTest COMMAND tUiChromeWidgets --suite TitleBarHitTest)
set_tests_properties(TitleBarHitTest PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME NavigationHistory COMMAND tUiChromeWidgets --suite NavigationHistory)
set_tests_properties(NavigationHistory PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME AerialOverlay COMMAND tUiChromeWidgets --suite AerialOverlay)
set_tests_properties(AerialOverlay PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME MagnifierPanel COMMAND tUiChromeWidgets --suite MagnifierPanel)
set_tests_properties(MagnifierPanel PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME DailyToolbarLayout COMMAND tUiChromeWidgets --suite DailyToolbarLayout -o -,txt)
set_tests_properties(DailyToolbarLayout PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
add_test(NAME CommandPalette COMMAND tUiChromeWidgets --suite CommandPalette)
set_tests_properties(CommandPalette PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME StateView COMMAND tUiChromeWidgets --suite StateView)
set_tests_properties(StateView PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME WindowControls COMMAND tUiChromeWidgets --suite WindowControls)
set_tests_properties(WindowControls PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME DockToggleHandle COMMAND tUiChromeWidgets --suite DockToggleHandle)
set_tests_properties(DockToggleHandle PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME IconRepository COMMAND tUiChromeWidgets --suite IconRepository)
set_tests_properties(IconRepository PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME FloatToolbar COMMAND tUiChromeWidgets --suite FloatToolbar)
set_tests_properties(FloatToolbar PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME FullScreenBar COMMAND tUiChromeWidgets --suite FullScreenBar)
set_tests_properties(FullScreenBar PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME TrayFlyoutPanel COMMAND tUiChromeWidgets --suite TrayFlyoutPanel)
set_tests_properties(TrayFlyoutPanel PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME GestureRecognizer COMMAND tUiChromeWidgets --suite GestureRecognizer)
add_test(NAME GestureMap COMMAND tUiChromeWidgets --suite GestureMap)
add_test(NAME GestureOverlay COMMAND tUiChromeWidgets --suite GestureOverlay)
set_tests_properties(GestureOverlay PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME TrayLifecycleCoordinator COMMAND tUiChromeWidgets --suite TrayLifecycleCoordinator)
add_test(NAME TrayController COMMAND tUiChromeWidgets --suite TrayController)
set_tests_properties(TrayController PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME BrandBadge COMMAND tUiChromeWidgets --suite BrandBadge)
set_tests_properties(BrandBadge PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME ThumbSizeSelector COMMAND tUiChromeWidgets --suite ThumbSizeSelector)
set_tests_properties(ThumbSizeSelector PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME JanusSlider COMMAND tUiChromeWidgets --suite JanusSlider)
set_tests_properties(JanusSlider PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME SegmentedControl COMMAND tUiChromeWidgets --suite SegmentedControl)
set_tests_properties(SegmentedControl PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME CompareBar COMMAND tUiChromeWidgets --suite CompareBar)
set_tests_properties(CompareBar PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME BrandIcons COMMAND tUiChromeWidgets --suite BrandIcons)
set_tests_properties(BrandIcons PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME JanusStatusBar COMMAND tUiChromeWidgets --suite JanusStatusBar)
set_tests_properties(JanusStatusBar PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME InfoManagerModel COMMAND tUiChromeWidgets --suite InfoManagerModel)
set_tests_properties(InfoManagerModel PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME PluginHubModel COMMAND tUiChromeWidgets --suite PluginHubModel)
set_tests_properties(PluginHubModel PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
add_test(NAME PluginMarketWidget COMMAND tUiChromeWidgets --suite PluginMarketWidget)
set_tests_properties(PluginMarketWidget PROPERTIES TIMEOUT 120 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;QT_FORCE_STDERR_LOGGING=set:1;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME ViewerTabModel COMMAND tUiChromeWidgets --suite ViewerTabModel)
set_tests_properties(ViewerTabModel PROPERTIES TIMEOUT 60 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME TaskCard COMMAND tUiChromeWidgets --suite TaskCard)
set_tests_properties(TaskCard PROPERTIES TIMEOUT 60 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME EditHistoryPanel COMMAND tUiChromeWidgets --suite EditHistoryPanel)
set_tests_properties(EditHistoryPanel PROPERTIES TIMEOUT 60 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME CanvasBanner COMMAND tUiChromeWidgets --suite CanvasBanner)
set_tests_properties(CanvasBanner PROPERTIES TIMEOUT 60 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME CanvasToast COMMAND tUiChromeWidgets --suite CanvasToast)
set_tests_properties(CanvasToast PROPERTIES TIMEOUT 60 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME NavEdgeArrow COMMAND tUiChromeWidgets --suite NavEdgeArrow)
set_tests_properties(NavEdgeArrow PROPERTIES TIMEOUT 60 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME PagePill COMMAND tUiChromeWidgets --suite PagePill)
set_tests_properties(PagePill PROPERTIES TIMEOUT 60 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME PlaybackBar COMMAND tUiChromeWidgets --suite PlaybackBar)
set_tests_properties(PlaybackBar PROPERTIES TIMEOUT 60 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME ViewerTabBar COMMAND tUiChromeWidgets --suite ViewerTabBar)
set_tests_properties(ViewerTabBar PROPERTIES TIMEOUT 60 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME PluginStatusPill COMMAND tUiChromeWidgets --suite PluginStatusPill)
set_tests_properties(PluginStatusPill PROPERTIES TIMEOUT 60 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")

# ---- tUiDialogs (16 suites) ----
add_executable(tUiDialogs
    ConfirmDialogTest.cpp
    AboutDialogTest.cpp
    FileOpDialogsTest.cpp
    OpenUrlDialogTest.cpp
    PrintPreviewDialogTest.cpp
    DiagnosticsDialogTest.cpp
    DailyToolbarLayoutDialogTest.cpp
    GestureRecordDialogTest.cpp
    SettingsDialogTest.cpp
    InfoManagerDialogTest.cpp
    CompareWindowTest.cpp
    SlideshowWindowTest.cpp
    DualPageWindowTest.cpp
    PluginHubWindowTest.cpp
    BookInfoCardTest.cpp
    UpdateDialogTest.cpp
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
    ${CMAKE_SOURCE_DIR}/ui/src/AboutDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AboutDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrandLogo.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrandLogo.h
    ${CMAKE_SOURCE_DIR}/ui/src/FileOpDialogs.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FileOpDialogs.h
    ${CMAKE_SOURCE_DIR}/ui/src/UrlOpenDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/UrlOpenDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/UrlImageFetcher.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PrintPreviewDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PrintPreviewDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/PrintLayout.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PrintLayout.h
    ${CMAKE_SOURCE_DIR}/ui/src/DiagnosticsDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/DiagnosticsDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/FileAssociation.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FileAssociation.h
    ${CMAKE_SOURCE_DIR}/ui/src/DailyToolbarLayoutDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/DailyToolbarLayoutDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/GestureRecordDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/GestureRecordDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/GestureMap.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/GestureActions.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/GestureRecognizer.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SettingsDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SettingsDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/SettingsForm.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SettingsForm.h
    ${CMAKE_SOURCE_DIR}/ui/src/SegmentedControl.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SegmentedControl.h
    ${CMAKE_SOURCE_DIR}/ui/src/GpuProbe.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/UpdateChecker.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/UpdateChecker.h
    ${CMAKE_SOURCE_DIR}/ui/src/UpdateInstaller.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/UpdateInstaller.h
    ${CMAKE_SOURCE_DIR}/ui/src/PrintOptionsStore.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PrintOptionsStore.h
    ${CMAKE_SOURCE_DIR}/ui/src/InfoManagerDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/InfoManagerDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/InfoManagerModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/InfoManagerModel.h
    ${CMAKE_SOURCE_DIR}/ui/src/PluginHubModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PluginHubModel.h
    ${CMAKE_SOURCE_DIR}/ui/src/PluginStatusPill.h
    ${CMAKE_SOURCE_DIR}/ui/src/ImageHistogram.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageHistogram.h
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
    ${CMAKE_SOURCE_DIR}/ui/src/ImageLoadCoordinator.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageLoadCoordinator.h
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowWindow.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowWindow.h
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowImageLoader.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowImageLoader.h
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowMusicController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowMusicController.h
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowMusicQtBackend.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowController.h
    ${CMAKE_SOURCE_DIR}/ui/src/DualPageWindow.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/DualPageWindow.h
    ${CMAKE_SOURCE_DIR}/ui/src/DualPageContinuousLayout.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/DualPageContinuousLayout.h
    ${CMAKE_SOURCE_DIR}/ui/src/DualPageController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/DualPageController.h
    ${CMAKE_SOURCE_DIR}/ui/src/PluginHubWindow.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PluginHubWindow.h
    ${CMAKE_SOURCE_DIR}/ui/src/PluginMarketWidget.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PluginMarketWidget.h
    ${CMAKE_SOURCE_DIR}/ui/src/BookInfoCard.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BookInfoCard.h
    ${CMAKE_SOURCE_DIR}/ui/src/UpdateDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/UpdateDialog.h
)
janus_add_suite_dispatch(tUiDialogs ENTRIES ConfirmDialog AboutDialog FileOpDialogs OpenUrlDialog PrintPreviewDialog DiagnosticsDialog DailyToolbarLayoutDialog GestureRecordDialog SettingsDialog InfoManagerDialog CompareWindow SlideshowWindow DualPageWindow PluginHubWindow BookInfoCard UpdateDialog)
target_include_directories(tUiDialogs PRIVATE ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_BINARY_DIR}/ui/include ${CMAKE_SOURCE_DIR}/plugin-sdk/include ${CMAKE_SOURCE_DIR}/base/include)
target_compile_definitions(tUiDialogs PRIVATE JANUS_UI_API_STATIC_DEFINE JANUS_UPDATE_PUBLISHER="JanusPic")
target_link_libraries(tUiDialogs PRIVATE janus::janus-core janus::janus-ui-kit janus::janus-base Qt6::Widgets Qt6::Svg Qt6::Test Qt6::Concurrent Qt6::Network Qt6::PrintSupport Qt6::GuiPrivate janus::janus-plugin-sdk Qt6::Multimedia)
if(WIN32)
    target_link_libraries(tUiDialogs PRIVATE ole32 shell32 shlwapi wintrust crypt32 version)
endif()
add_test(NAME PrintPreviewDialog COMMAND tUiDialogs --suite PrintPreviewDialog)
set_tests_properties(PrintPreviewDialog PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME OpenUrlDialog COMMAND tUiDialogs --suite OpenUrlDialog)
set_tests_properties(OpenUrlDialog PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME DiagnosticsDialog COMMAND tUiDialogs --suite DiagnosticsDialog -o -,txt)
set_tests_properties(DiagnosticsDialog PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME DailyToolbarLayoutDialog COMMAND tUiDialogs --suite DailyToolbarLayoutDialog -o -,txt)
set_tests_properties(DailyToolbarLayoutDialog PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME SettingsDialog COMMAND tUiDialogs --suite SettingsDialog)
set_tests_properties(SettingsDialog PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME GestureRecordDialog COMMAND tUiDialogs --suite GestureRecordDialog)
set_tests_properties(GestureRecordDialog PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME AboutDialog COMMAND tUiDialogs --suite AboutDialog)
set_tests_properties(AboutDialog PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME ConfirmDialog COMMAND tUiDialogs --suite ConfirmDialog)
set_tests_properties(ConfirmDialog PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME FileOpDialogs COMMAND tUiDialogs --suite FileOpDialogs)
set_tests_properties(FileOpDialogs PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME SlideshowWindow COMMAND tUiDialogs --suite SlideshowWindow)
set_tests_properties(SlideshowWindow PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME InfoManagerDialog COMMAND tUiDialogs --suite InfoManagerDialog)
set_tests_properties(InfoManagerDialog PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME CompareWindow COMMAND tUiDialogs --suite CompareWindow)
set_tests_properties(CompareWindow PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME DualPageWindow COMMAND tUiDialogs --suite DualPageWindow)
set_tests_properties(DualPageWindow PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME PluginHubWindow COMMAND tUiDialogs --suite PluginHubWindow)
set_tests_properties(PluginHubWindow PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME BookInfoCard COMMAND tUiDialogs --suite BookInfoCard)
set_tests_properties(BookInfoCard PROPERTIES TIMEOUT 60 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME UpdateDialog COMMAND tUiDialogs --suite UpdateDialog)
set_tests_properties(UpdateDialog PROPERTIES TIMEOUT 60 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")

# ---- tUiControllersSuite (22 suites) ----
add_executable(tUiControllersSuite
    AnimationProbeTest.cpp
    FrameSequencePlayerTest.cpp
    PyramidRendererTest.cpp
    SlideshowControllerTest.cpp
    SlideshowImageLoaderTest.cpp
    SlideshowMusicTest.cpp
    SlideshowMusicRuntimeTest.cpp
    CompareControllerTest.cpp
    CullStoreTest.cpp
    CullActionsTest.cpp
    DualPageControllerTest.cpp
    SimilaritySortTest.cpp
    WallpaperSetterTest.cpp
    PrintLayoutTest.cpp
    PrintOptionsStoreTest.cpp
    UpdateCheckerTest.cpp
    UpdateInstallerTest.cpp
    UrlImageFetcherTest.cpp
    FileAssociationTest.cpp
    ClipboardFileCacheTest.cpp
    WindowsShareControllerTest.cpp
    GuiPerfNaturalNavigationTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AnimationProbe.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AnimationProbe.h
    ${CMAKE_SOURCE_DIR}/ui/src/FrameSequencePlayer.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FrameSequencePlayer.h
    ${CMAKE_SOURCE_DIR}/ui/src/PyramidRenderer.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PyramidRenderer.h
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowController.h
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowImageLoader.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowImageLoader.h
    ${CMAKE_SOURCE_DIR}/ui/src/ImageLoadCoordinator.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageLoadCoordinator.h
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowMusicController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowMusicController.h
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowMusicQtBackend.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CompareController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CompareController.h
    ${CMAKE_SOURCE_DIR}/ui/src/CullStore.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CullStore.h
    ${CMAKE_SOURCE_DIR}/ui/src/CullActions.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CullActions.h
    ${CMAKE_SOURCE_DIR}/ui/src/DualPageController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/DualPageController.h
    ${CMAKE_SOURCE_DIR}/ui/src/SimilaritySort.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SimilaritySort.h
    ${CMAKE_SOURCE_DIR}/ui/src/WallpaperSetter.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/WallpaperSetter.h
    ${CMAKE_SOURCE_DIR}/ui/src/PrintLayout.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PrintLayout.h
    ${CMAKE_SOURCE_DIR}/ui/src/PrintOptionsStore.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PrintOptionsStore.h
    ${CMAKE_SOURCE_DIR}/ui/src/UpdateChecker.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/UpdateChecker.h
    ${CMAKE_SOURCE_DIR}/ui/src/UpdateInstaller.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/UpdateInstaller.h
    ${CMAKE_SOURCE_DIR}/ui/src/UrlImageFetcher.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/UrlImageFetcher.h
    ${CMAKE_SOURCE_DIR}/ui/src/FileAssociation.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FileAssociation.h
    ${CMAKE_SOURCE_DIR}/ui/src/ClipboardFileCache.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/ClipboardFileCache.h
    ${CMAKE_SOURCE_DIR}/ui/src/WindowsShareController.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/WindowsShareController.h
)
janus_add_suite_dispatch(tUiControllersSuite ENTRIES AnimationProbe FrameSequencePlayer PyramidRenderer SlideshowController SlideshowImageLoader SlideshowMusic SlideshowMusicRuntime CompareController CullStore CullActions DualPageController SimilaritySort WallpaperSetter PrintLayout PrintOptionsStore UpdateChecker UpdateInstaller UrlImageFetcher FileAssociation ClipboardFileCache WindowsShareController GuiPerfNaturalNavigation)
target_include_directories(tUiControllersSuite PRIVATE ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_SOURCE_DIR}/base/include)
target_compile_definitions(tUiControllersSuite PRIVATE JANUS_UI_API_STATIC_DEFINE JANUS_UPDATE_PUBLISHER="JanusPic")
target_link_libraries(tUiControllersSuite PRIVATE janus::janus-core Qt6::Gui Qt6::Test Qt6::Widgets janus::janus-base Qt6::Concurrent Qt6::Core Qt6::Multimedia Qt6::Network janus-base)
if(WIN32)
    target_link_libraries(tUiControllersSuite PRIVATE user32 wintrust crypt32 version ole32 shell32 shlwapi windowsapp)
endif()
add_test(NAME PrintLayout COMMAND tUiControllersSuite --suite PrintLayout)
set_tests_properties(PrintLayout PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME PrintOptionsStore COMMAND tUiControllersSuite --suite PrintOptionsStore)
set_tests_properties(PrintOptionsStore PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-base>")
add_test(NAME WallpaperSetter COMMAND tUiControllersSuite --suite WallpaperSetter)
add_test(NAME SimilaritySort COMMAND tUiControllersSuite --suite SimilaritySort)
add_test(NAME UpdateChecker COMMAND tUiControllersSuite --suite UpdateChecker)
add_test(NAME UpdateInstaller COMMAND tUiControllersSuite --suite UpdateInstaller)
add_test(NAME UrlImageFetcher COMMAND tUiControllersSuite --suite UrlImageFetcher)
set_tests_properties(UrlImageFetcher PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME FileAssociation COMMAND tUiControllersSuite --suite FileAssociation)
add_test(NAME AnimationProbe COMMAND tUiControllersSuite --suite AnimationProbe)
set_tests_properties(AnimationProbe PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME FrameSequencePlayer COMMAND tUiControllersSuite --suite FrameSequencePlayer)
set_tests_properties(FrameSequencePlayer PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME GuiPerfNaturalNavigation COMMAND tUiControllersSuite --suite GuiPerfNaturalNavigation)
set_tests_properties(GuiPerfNaturalNavigation PROPERTIES TIMEOUT 60 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME ClipboardFileCache COMMAND tUiControllersSuite --suite ClipboardFileCache)
set_tests_properties(ClipboardFileCache PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
add_test(NAME WindowsShareController COMMAND tUiControllersSuite --suite WindowsShareController)
set_tests_properties(WindowsShareController PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
add_test(NAME SlideshowController COMMAND tUiControllersSuite --suite SlideshowController)
set_tests_properties(SlideshowController PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME CompareController COMMAND tUiControllersSuite --suite CompareController)
set_tests_properties(CompareController PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
add_test(NAME CullStore COMMAND tUiControllersSuite --suite CullStore)
set_tests_properties(CullStore PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
add_test(NAME CullActions COMMAND tUiControllersSuite --suite CullActions)
set_tests_properties(CullActions PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
add_test(NAME DualPageController COMMAND tUiControllersSuite --suite DualPageController)
set_tests_properties(DualPageController PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
add_test(NAME SlideshowImageLoader COMMAND tUiControllersSuite --suite SlideshowImageLoader)
set_tests_properties(SlideshowImageLoader PROPERTIES TIMEOUT 120 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME SlideshowMusic COMMAND tUiControllersSuite --suite SlideshowMusic)
set_tests_properties(SlideshowMusic PROPERTIES TIMEOUT 120 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;QT_QPA_PLATFORM=set:offscreen;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME SlideshowMusicRuntime COMMAND tUiControllersSuite --suite SlideshowMusicRuntime)
set_tests_properties(SlideshowMusicRuntime PROPERTIES TIMEOUT 120 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;QT_QPA_PLATFORM=set:offscreen;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME PyramidRenderer COMMAND tUiControllersSuite --suite PyramidRenderer)
set_tests_properties(PyramidRenderer PROPERTIES TIMEOUT 180 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")

# ---- tGeometryPluginTests (4 suites) ----
add_executable(tGeometryPluginTests
    GeometryEngineTest.cpp
    CropRotateModelTest.cpp
    CropRotateDialogTest.cpp
    GeometryPluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/GeometryEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/GeometryEngine.h
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/CropRotateModel.cpp
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/CropRotateModel.h
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/CropRotateDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/CropRotateDialog.h
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/CropRotateOperation.cpp
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/CropRotateOperation.h
)
janus_add_suite_dispatch(tGeometryPluginTests ENTRIES GeometryEngine CropRotateModel CropRotateDialog GeometryPluginUi)
target_include_directories(tGeometryPluginTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/geometry/src)
target_link_libraries(tGeometryPluginTests PRIVATE janus::imgkernel janus::janus-core janus::janus-base Qt6::Gui Qt6::Test janus::janus-ui Qt6::Widgets janus::janus-plugin-sdk)
add_dependencies(tGeometryPluginTests geometry)
add_test(NAME GeometryEngine COMMAND tGeometryPluginTests --suite GeometryEngine)
set_tests_properties(GeometryEngine PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME CropRotateModel COMMAND tGeometryPluginTests --suite CropRotateModel)
set_tests_properties(CropRotateModel PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME CropRotateDialog COMMAND tGeometryPluginTests --suite CropRotateDialog)
set_tests_properties(CropRotateDialog PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME GeometryPluginUi COMMAND tGeometryPluginTests --suite GeometryPluginUi)
set_tests_properties(GeometryPluginUi PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# ---- tResizePluginTests (3 suites) ----
add_executable(tResizePluginTests
    ResizeEngineTest.cpp
    ResizeExportArtifactTest.cpp
    ResizePluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/resize/src/ResizeEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/resize/src/ResizeEngine.h
    ${CMAKE_SOURCE_DIR}/plugins/resize/src/EncodedArtifact.cpp
    ${CMAKE_SOURCE_DIR}/plugins/resize/src/EncodedArtifact.h
    ${CMAKE_SOURCE_DIR}/plugins/resize/src/ResizeExportWorker.cpp
    ${CMAKE_SOURCE_DIR}/plugins/resize/src/ResizeExportWorker.h
)
janus_add_suite_dispatch(tResizePluginTests ENTRIES ResizeEngine ResizeExportArtifact ResizePluginUi)
target_include_directories(tResizePluginTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/resize/src)
target_link_libraries(tResizePluginTests PRIVATE janus::imgkernel janus::janus-core janus::janus-base Qt6::Gui Qt6::Test Qt6::Concurrent janus::janus-ui janus::janus-plugin-sdk Qt6::Widgets)
add_dependencies(tResizePluginTests resize)
add_test(NAME ResizeEngine COMMAND tResizePluginTests --suite ResizeEngine)
set_tests_properties(ResizeEngine PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME ResizeExportArtifact COMMAND tResizePluginTests --suite ResizeExportArtifact)
set_tests_properties(ResizeExportArtifact PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME ResizePluginUi COMMAND tResizePluginTests --suite ResizePluginUi)
set_tests_properties(ResizePluginUi PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# ---- tFiltersPluginTests (4 suites) ----
add_executable(tFiltersPluginTests
    FilterLooksTest.cpp
    FilterDialogTest.cpp
    Lut3DTest.cpp
    FiltersPluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/filters/src/FilterPresets.cpp
    ${CMAKE_SOURCE_DIR}/plugins/filters/src/FilterPresets.h
    ${CMAKE_SOURCE_DIR}/plugins/filters/src/FilterDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/filters/src/FilterDialog.h
    ${CMAKE_SOURCE_DIR}/plugins/filters/src/Lut3D.cpp
    ${CMAKE_SOURCE_DIR}/plugins/filters/src/Lut3D.h
)
janus_add_suite_dispatch(tFiltersPluginTests ENTRIES FilterLooks FilterDialog Lut3D FiltersPluginUi)
target_include_directories(tFiltersPluginTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/filters/src)
target_link_libraries(tFiltersPluginTests PRIVATE Qt6::Gui Qt6::Test janus::janus-ui janus::janus-core Qt6::Widgets janus::janus-base janus::janus-plugin-sdk)
add_dependencies(tFiltersPluginTests filters)
add_test(NAME FilterLooks COMMAND tFiltersPluginTests --suite FilterLooks)
set_tests_properties(FilterLooks PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME FiltersPluginUi COMMAND tFiltersPluginTests --suite FiltersPluginUi)
set_tests_properties(FiltersPluginUi PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME Lut3D COMMAND tFiltersPluginTests --suite Lut3D)
set_tests_properties(Lut3D PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME FilterDialog COMMAND tFiltersPluginTests --suite FilterDialog)
set_tests_properties(FilterDialog PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# ---- tColorAdjustPluginTests (6 suites) ----
add_executable(tColorAdjustPluginTests
    ColorAdjustEngineTest.cpp
    ColorAdjustDialogTest.cpp
    ColorAdjustPluginUiTest.cpp
    HistogramTest.cpp
    HistogramWidgetTest.cpp
    DeepPipelineE2ETest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/ColorAdjustEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/ColorAdjustEngine.h
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/ColorAdjustDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/ColorAdjustDialog.h
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/CurveEditor.cpp
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/CurveEditor.h
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/Histogram.cpp
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/Histogram.h
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/HistogramWidget.cpp
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/HistogramWidget.h
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/ColorAdjustOperation.cpp
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/ColorAdjustOperation.h
)
janus_add_suite_dispatch(tColorAdjustPluginTests ENTRIES ColorAdjustEngine ColorAdjustDialog ColorAdjustPluginUi Histogram HistogramWidget DeepPipelineE2E)
target_include_directories(tColorAdjustPluginTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src)
target_link_libraries(tColorAdjustPluginTests PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test janus::janus-ui Qt6::Widgets janus::janus-plugin-sdk)
add_dependencies(tColorAdjustPluginTests color-adjust)
add_test(NAME ColorAdjustPluginUi COMMAND tColorAdjustPluginTests --suite ColorAdjustPluginUi)
set_tests_properties(ColorAdjustPluginUi PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME HistogramWidget COMMAND tColorAdjustPluginTests --suite HistogramWidget)
set_tests_properties(HistogramWidget PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME ColorAdjustDialog COMMAND tColorAdjustPluginTests --suite ColorAdjustDialog)
set_tests_properties(ColorAdjustDialog PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME Histogram COMMAND tColorAdjustPluginTests --suite Histogram)
set_tests_properties(Histogram PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME ColorAdjustEngine COMMAND tColorAdjustPluginTests --suite ColorAdjustEngine)
set_tests_properties(ColorAdjustEngine PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME DeepPipelineE2E COMMAND tColorAdjustPluginTests --suite DeepPipelineE2E)
set_tests_properties(DeepPipelineE2E PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# ---- tWatermarkPluginTests (3 suites) ----
add_executable(tWatermarkPluginTests
    WatermarkEngineTest.cpp
    WatermarkDialogTest.cpp
    WatermarkPluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/watermark/src/WatermarkEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/watermark/src/WatermarkEngine.h
    ${CMAKE_SOURCE_DIR}/plugins/watermark/src/WatermarkDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/watermark/src/WatermarkDialog.h
)
janus_add_suite_dispatch(tWatermarkPluginTests ENTRIES WatermarkEngine WatermarkDialog WatermarkPluginUi)
target_include_directories(tWatermarkPluginTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/watermark/src)
target_link_libraries(tWatermarkPluginTests PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test janus::janus-ui Qt6::Widgets janus::janus-plugin-sdk)
add_dependencies(tWatermarkPluginTests watermark)
add_test(NAME WatermarkPluginUi COMMAND tWatermarkPluginTests --suite WatermarkPluginUi)
set_tests_properties(WatermarkPluginUi PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME WatermarkEngine COMMAND tWatermarkPluginTests --suite WatermarkEngine)
set_tests_properties(WatermarkEngine PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME WatermarkDialog COMMAND tWatermarkPluginTests --suite WatermarkDialog)
set_tests_properties(WatermarkDialog PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# ---- tMosaicPluginTests (4 suites) ----
add_executable(tMosaicPluginTests
    MosaicEngineTest.cpp
    MosaicModelTest.cpp
    MosaicDialogTest.cpp
    MosaicPluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicEngine.h
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicModel.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicModel.h
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicDialog.h
)
janus_add_suite_dispatch(tMosaicPluginTests ENTRIES MosaicEngine MosaicModel MosaicDialog MosaicPluginUi)
target_include_directories(tMosaicPluginTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/mosaic/src ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include)
target_link_libraries(tMosaicPluginTests PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test Qt6::Widgets Qt6::Svg janus::janus-ui janus::janus-plugin-sdk)
add_dependencies(tMosaicPluginTests mosaic)
add_test(NAME MosaicPluginUi COMMAND tMosaicPluginTests --suite MosaicPluginUi)
set_tests_properties(MosaicPluginUi PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME MosaicEngine COMMAND tMosaicPluginTests --suite MosaicEngine)
set_tests_properties(MosaicEngine PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME MosaicModel COMMAND tMosaicPluginTests --suite MosaicModel)
set_tests_properties(MosaicModel PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME MosaicDialog COMMAND tMosaicPluginTests --suite MosaicDialog)
set_tests_properties(MosaicDialog PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# ---- tAnnotationPluginTests (4 suites) ----
add_executable(tAnnotationPluginTests
    AnnotationDocTest.cpp
    AnnotationCanvasTest.cpp
    AnnotationDialogTest.cpp
    AnnotationPluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/annotation/src/AnnotationDoc.cpp
    ${CMAKE_SOURCE_DIR}/plugins/annotation/src/AnnotationDoc.h
    ${CMAKE_SOURCE_DIR}/plugins/annotation/src/AnnotationCanvas.cpp
    ${CMAKE_SOURCE_DIR}/plugins/annotation/src/AnnotationCanvas.h
    ${CMAKE_SOURCE_DIR}/plugins/annotation/src/AnnotationDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/annotation/src/AnnotationDialog.h
)
janus_add_suite_dispatch(tAnnotationPluginTests ENTRIES AnnotationDoc AnnotationCanvas AnnotationDialog AnnotationPluginUi)
target_include_directories(tAnnotationPluginTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/annotation/src ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include)
target_link_libraries(tAnnotationPluginTests PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test Qt6::Widgets Qt6::Svg janus::janus-ui janus::janus-plugin-sdk)
add_dependencies(tAnnotationPluginTests annotation)
add_test(NAME AnnotationPluginUi COMMAND tAnnotationPluginTests --suite AnnotationPluginUi)
set_tests_properties(AnnotationPluginUi PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME AnnotationDoc COMMAND tAnnotationPluginTests --suite AnnotationDoc)
set_tests_properties(AnnotationDoc PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME AnnotationDialog COMMAND tAnnotationPluginTests --suite AnnotationDialog)
set_tests_properties(AnnotationDialog PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME AnnotationCanvas COMMAND tAnnotationPluginTests --suite AnnotationCanvas)
set_tests_properties(AnnotationCanvas PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# ---- tFramePluginTests (2 suites) ----
add_executable(tFramePluginTests
    FrameEngineTest.cpp
    FramePluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/frame/src/FrameEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/frame/src/FrameEngine.h
)
janus_add_suite_dispatch(tFramePluginTests ENTRIES FrameEngine FramePluginUi)
target_include_directories(tFramePluginTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/frame/src)
target_link_libraries(tFramePluginTests PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test janus::janus-ui janus::janus-plugin-sdk Qt6::Widgets)
add_dependencies(tFramePluginTests frame)
add_test(NAME FramePluginUi COMMAND tFramePluginTests --suite FramePluginUi)
set_tests_properties(FramePluginUi PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME FrameEngine COMMAND tFramePluginTests --suite FrameEngine)
set_tests_properties(FrameEngine PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# ---- tAutoEnhancePluginTests (2 suites) ----
add_executable(tAutoEnhancePluginTests
    AutoEnhanceEngineTest.cpp
    AutoEnhancePluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/auto-enhance/src/AutoEnhanceEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/auto-enhance/src/AutoEnhanceEngine.h
)
janus_add_suite_dispatch(tAutoEnhancePluginTests ENTRIES AutoEnhanceEngine AutoEnhancePluginUi)
target_include_directories(tAutoEnhancePluginTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/auto-enhance/src)
target_link_libraries(tAutoEnhancePluginTests PRIVATE janus::imgkernel Qt6::Gui Qt6::Test janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Widgets)
add_dependencies(tAutoEnhancePluginTests auto-enhance)
add_test(NAME AutoEnhancePluginUi COMMAND tAutoEnhancePluginTests --suite AutoEnhancePluginUi)
set_tests_properties(AutoEnhancePluginUi PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME AutoEnhanceEngine COMMAND tAutoEnhancePluginTests --suite AutoEnhanceEngine)
set_tests_properties(AutoEnhanceEngine PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# ---- tRedEyePluginTests (2 suites) ----
add_executable(tRedEyePluginTests
    RedEyeEngineTest.cpp
    RedEyePluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/redeye/src/RedEyeEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/redeye/src/RedEyeEngine.h
)
janus_add_suite_dispatch(tRedEyePluginTests ENTRIES RedEyeEngine RedEyePluginUi)
target_include_directories(tRedEyePluginTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/redeye/src)
target_link_libraries(tRedEyePluginTests PRIVATE Qt6::Gui Qt6::Test janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Widgets)
add_dependencies(tRedEyePluginTests redeye)
add_test(NAME RedEyePluginUi COMMAND tRedEyePluginTests --suite RedEyePluginUi)
set_tests_properties(RedEyePluginUi PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME RedEyeEngine COMMAND tRedEyePluginTests --suite RedEyeEngine)
set_tests_properties(RedEyeEngine PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# ---- tMagnifierPluginTests (3 suites) ----
add_executable(tMagnifierPluginTests
    MagnifierEngineTest.cpp
    MagnifierWidgetTest.cpp
    MagnifierPluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/magnifier/src/MagnifierEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/magnifier/src/MagnifierEngine.h
    ${CMAKE_SOURCE_DIR}/plugins/magnifier/src/MagnifierWidget.cpp
    ${CMAKE_SOURCE_DIR}/plugins/magnifier/src/MagnifierWidget.h
)
janus_add_suite_dispatch(tMagnifierPluginTests ENTRIES MagnifierEngine MagnifierWidget MagnifierPluginUi)
target_include_directories(tMagnifierPluginTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/magnifier/src)
target_link_libraries(tMagnifierPluginTests PRIVATE Qt6::Gui Qt6::Test Qt6::Widgets janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk)
add_dependencies(tMagnifierPluginTests magnifier)
add_test(NAME MagnifierWidget COMMAND tMagnifierPluginTests --suite MagnifierWidget)
set_tests_properties(MagnifierWidget PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME MagnifierPluginUi COMMAND tMagnifierPluginTests --suite MagnifierPluginUi)
set_tests_properties(MagnifierPluginUi PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME MagnifierEngine COMMAND tMagnifierPluginTests --suite MagnifierEngine)
set_tests_properties(MagnifierEngine PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# ---- tLensPluginTests (3 suites) ----
add_executable(tLensPluginTests
    LensCorrectionTest.cpp
    LensDialogTest.cpp
    LensPluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/lens-correction/src/LensDatabase.cpp
    ${CMAKE_SOURCE_DIR}/plugins/lens-correction/src/LensCorrection.cpp
    ${CMAKE_SOURCE_DIR}/plugins/lens-correction/src/LensOperation.cpp
    ${CMAKE_SOURCE_DIR}/plugins/lens-correction/src/LensDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/lens-correction/src/LensDialog.h
)
janus_add_suite_dispatch(tLensPluginTests ENTRIES LensCorrection LensDialog LensPluginUi)
target_include_directories(tLensPluginTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/lens-correction/src)
target_compile_definitions(tLensPluginTests PRIVATE JANUS_LENSFUN_DIR="${CMAKE_SOURCE_DIR}/plugins/lens-correction/data/lensfun")
target_link_libraries(tLensPluginTests PRIVATE Qt6::Gui Qt6::Concurrent Qt6::Test janus::janus-ui Qt6::Widgets janus::janus-core janus::janus-base janus::janus-plugin-sdk)
add_dependencies(tLensPluginTests lens-correction)
qt_add_resources(tLensPluginTests "test_lensfun_db" PREFIX "/lensfun"
    BASE "${CMAKE_SOURCE_DIR}/plugins/lens-correction/data/lensfun"
    FILES ${_test_lensfun_xml})
add_test(NAME LensCorrection COMMAND tLensPluginTests --suite LensCorrection)
add_test(NAME LensDialog COMMAND tLensPluginTests --suite LensDialog)
add_test(NAME LensPluginUi COMMAND tLensPluginTests --suite LensPluginUi)

# ---- tConvertPluginTests (2 suites) ----
add_executable(tConvertPluginTests
    ConvertEngineTest.cpp
    ConvertPluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/convert/src/ConvertEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/convert/src/ConvertEngine.h
)
janus_add_suite_dispatch(tConvertPluginTests ENTRIES ConvertEngine ConvertPluginUi)
target_include_directories(tConvertPluginTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/convert/src)
target_link_libraries(tConvertPluginTests PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test janus::janus-ui janus::janus-plugin-sdk Qt6::Widgets)
add_dependencies(tConvertPluginTests convert)
add_test(NAME ConvertEngine COMMAND tConvertPluginTests --suite ConvertEngine)
set_tests_properties(ConvertEngine PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME ConvertPluginUi COMMAND tConvertPluginTests --suite ConvertPluginUi)
set_tests_properties(ConvertPluginUi PROPERTIES TIMEOUT 900)
set_tests_properties(ConvertPluginUi PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# ---- tBatchPluginTests (2 suites) ----
add_executable(tBatchPluginTests
    BatchEngineTest.cpp
    BatchPluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/batch/src/BatchEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/batch/src/BatchEngine.h
)
janus_add_suite_dispatch(tBatchPluginTests ENTRIES BatchEngine BatchPluginUi)
target_include_directories(tBatchPluginTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/batch/src ${CMAKE_SOURCE_DIR}/plugin-sdk/include)
target_link_libraries(tBatchPluginTests PRIVATE janus::janus-core Qt6::Gui Qt6::Test janus::janus-ui janus::janus-base janus::janus-plugin-sdk Qt6::Widgets)
add_dependencies(tBatchPluginTests batch resize filters watermark frame auto-enhance)
add_test(NAME BatchEngine COMMAND tBatchPluginTests --suite BatchEngine)
set_tests_properties(BatchEngine PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME BatchPluginUi COMMAND tBatchPluginTests --suite BatchPluginUi)
set_tests_properties(BatchPluginUi PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# ---- tPalettePluginTests (2 suites) ----
add_executable(tPalettePluginTests
    PaletteEngineTest.cpp
    PalettePluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/palette/src/PaletteEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/palette/src/PaletteEngine.h
)
janus_add_suite_dispatch(tPalettePluginTests ENTRIES PaletteEngine PalettePluginUi)
target_include_directories(tPalettePluginTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/palette/src)
target_link_libraries(tPalettePluginTests PRIVATE janus::imgkernel Qt6::Gui Qt6::Test janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Widgets)
add_dependencies(tPalettePluginTests palette)
add_test(NAME PalettePluginUi COMMAND tPalettePluginTests --suite PalettePluginUi)
set_tests_properties(PalettePluginUi PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME PaletteEngine COMMAND tPalettePluginTests --suite PaletteEngine)
set_tests_properties(PaletteEngine PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# ---- tImageToPdfPluginTests (3 suites) ----
add_executable(tImageToPdfPluginTests
    PdfBuilderTest.cpp
    ImageToPdfDialogTest.cpp
    ImageToPdfPluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/image-to-pdf/src/PdfBuilder.cpp
    ${CMAKE_SOURCE_DIR}/plugins/image-to-pdf/src/PdfBuilder.h
    ${CMAKE_SOURCE_DIR}/plugins/image-to-pdf/src/ImageToPdfDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/image-to-pdf/src/ImageToPdfDialog.h
)
janus_add_suite_dispatch(tImageToPdfPluginTests ENTRIES PdfBuilder ImageToPdfDialog ImageToPdfPluginUi)
target_include_directories(tImageToPdfPluginTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/image-to-pdf/src)
target_link_libraries(tImageToPdfPluginTests PRIVATE Qt6::Gui Qt6::Test janus::janus-ui janus::janus-core Qt6::Widgets Qt6::Concurrent janus::janus-base janus::janus-plugin-sdk)
add_dependencies(tImageToPdfPluginTests image-to-pdf)
add_test(NAME PdfBuilder COMMAND tImageToPdfPluginTests --suite PdfBuilder)
set_tests_properties(PdfBuilder PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME ImageToPdfDialog COMMAND tImageToPdfPluginTests --suite ImageToPdfDialog)
set_tests_properties(ImageToPdfDialog PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME ImageToPdfPluginUi COMMAND tImageToPdfPluginTests --suite ImageToPdfPluginUi)
set_tests_properties(ImageToPdfPluginUi PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# ---- tLongImageSplitPluginTests (3 suites) ----
add_executable(tLongImageSplitPluginTests
    SliceEngineTest.cpp
    LongImageSplitDialogTest.cpp
    LongImageSplitPluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/long-image-split/src/SliceEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/long-image-split/src/SliceEngine.h
    ${CMAKE_SOURCE_DIR}/plugins/long-image-split/src/LongImageSplitDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/long-image-split/src/LongImageSplitDialog.h
)
janus_add_suite_dispatch(tLongImageSplitPluginTests ENTRIES SliceEngine LongImageSplitDialog LongImageSplitPluginUi)
target_include_directories(tLongImageSplitPluginTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/long-image-split/src)
target_link_libraries(tLongImageSplitPluginTests PRIVATE Qt6::Gui Qt6::Test janus::janus-ui janus::janus-core Qt6::Widgets janus::janus-base janus::janus-plugin-sdk)
add_dependencies(tLongImageSplitPluginTests long-image-split)
add_test(NAME SliceEngine COMMAND tLongImageSplitPluginTests --suite SliceEngine)
set_tests_properties(SliceEngine PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME LongImageSplitDialog COMMAND tLongImageSplitPluginTests --suite LongImageSplitDialog)
set_tests_properties(LongImageSplitDialog PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME LongImageSplitPluginUi COMMAND tLongImageSplitPluginTests --suite LongImageSplitPluginUi)
set_tests_properties(LongImageSplitPluginUi PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# ---- tCollagePluginTests (3 suites) ----
add_executable(tCollagePluginTests
    CollageEngineTest.cpp
    CollageDialogTest.cpp
    CollagePluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/collage/src/CollageEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/collage/src/CollageEngine.h
    ${CMAKE_SOURCE_DIR}/plugins/collage/src/CollageDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/collage/src/CollageDialog.h
)
janus_add_suite_dispatch(tCollagePluginTests ENTRIES CollageEngine CollageDialog CollagePluginUi)
target_include_directories(tCollagePluginTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/collage/src)
target_link_libraries(tCollagePluginTests PRIVATE Qt6::Gui Qt6::Test janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Concurrent janus::janus-plugin-sdk)
add_dependencies(tCollagePluginTests collage)
add_test(NAME CollageEngine COMMAND tCollagePluginTests --suite CollageEngine)
set_tests_properties(CollageEngine PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME CollageDialog COMMAND tCollagePluginTests --suite CollageDialog)
set_tests_properties(CollageDialog PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME CollagePluginUi COMMAND tCollagePluginTests --suite CollagePluginUi)
set_tests_properties(CollagePluginUi PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# ---- tKeybindingsPluginTests (4 suites) ----
add_executable(tKeybindingsPluginTests
    KeybindingsCoreTest.cpp
    KeybindingsStoreTest.cpp
    ShortcutUpdateDialogTest.cpp
    KeybindingsPluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/keybindings/src/KeybindingsStore.cpp
    ${CMAKE_SOURCE_DIR}/plugins/keybindings/src/KeybindingsStore.h
    ${CMAKE_SOURCE_DIR}/plugins/keybindings/src/ShortcutBinding.cpp
    ${CMAKE_SOURCE_DIR}/plugins/keybindings/src/ShortcutBinding.h
    ${CMAKE_SOURCE_DIR}/plugins/keybindings/src/ShortcutUpdateDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/keybindings/src/ShortcutUpdateDialog.h
)
janus_add_suite_dispatch(tKeybindingsPluginTests ENTRIES KeybindingsCore KeybindingsStore ShortcutUpdateDialog KeybindingsPluginUi)
target_include_directories(tKeybindingsPluginTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/keybindings/src)
target_link_libraries(tKeybindingsPluginTests PRIVATE janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Widgets Qt6::Test Qt6::Core)
add_dependencies(tKeybindingsPluginTests keybindings favorites)
add_test(NAME KeybindingsStore COMMAND tKeybindingsPluginTests --suite KeybindingsStore)
set_tests_properties(KeybindingsStore PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
add_test(NAME ShortcutUpdateDialog COMMAND tKeybindingsPluginTests --suite ShortcutUpdateDialog)
set_tests_properties(ShortcutUpdateDialog PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME KeybindingsCore COMMAND tKeybindingsPluginTests --suite KeybindingsCore)
set_tests_properties(KeybindingsCore PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME KeybindingsPluginUi COMMAND tKeybindingsPluginTests --suite KeybindingsPluginUi)
set_tests_properties(KeybindingsPluginUi PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# ---- tFavoritesPluginTests (2 suites) ----
add_executable(tFavoritesPluginTests
    FavoritesStoreTest.cpp
    FavoritesPluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/favorites/src/FavoritesStore.cpp
    ${CMAKE_SOURCE_DIR}/plugins/favorites/src/FavoritesStore.h
)
janus_add_suite_dispatch(tFavoritesPluginTests ENTRIES FavoritesStore FavoritesPluginUi)
target_include_directories(tFavoritesPluginTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/favorites/src)
target_link_libraries(tFavoritesPluginTests PRIVATE Qt6::Core Qt6::Sql Qt6::Test janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Widgets)
add_dependencies(tFavoritesPluginTests favorites)
add_test(NAME FavoritesStore COMMAND tFavoritesPluginTests --suite FavoritesStore)
set_tests_properties(FavoritesStore PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME FavoritesPluginUi COMMAND tFavoritesPluginTests --suite FavoritesPluginUi)
set_tests_properties(FavoritesPluginUi PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# ---- tQrCodePluginTests (2 suites) ----
add_executable(tQrCodePluginTests
    QrCodeEngineTest.cpp
    QrCodePluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/src/QrCodeEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/src/QrCodeEngine.h
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc/quirc.c
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc/decode.c
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc/identify.c
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc/version_db.c
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/qrcodegen/qrcodegen.cpp
)
janus_add_suite_dispatch(tQrCodePluginTests ENTRIES QrCodeEngine QrCodePluginUi)
target_include_directories(tQrCodePluginTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/qrcode/src ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/qrcodegen)
target_link_libraries(tQrCodePluginTests PRIVATE Qt6::Core Qt6::Gui Qt6::Test janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Widgets)
add_dependencies(tQrCodePluginTests qrcode)
if(MSVC)
    set_source_files_properties(
        ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc/quirc.c
        ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc/decode.c
        ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc/identify.c
        ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc/version_db.c
        PROPERTIES COMPILE_OPTIONS "/W0")
endif()
add_test(NAME QrCodeEngine COMMAND tQrCodePluginTests --suite QrCodeEngine)
set_tests_properties(QrCodeEngine PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME QrCodePluginUi COMMAND tQrCodePluginTests --suite QrCodePluginUi)
set_tests_properties(QrCodePluginUi PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

if(WIN32)
    # ---- tOcrPluginTests (5 suites) ----
    add_executable(tOcrPluginTests
        OcrEngineTest.cpp
        OcrDialogTest.cpp
        OcrOnnxBackendTest.cpp
        OcrPluginUiTest.cpp
        TableOcrTest.cpp
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/OcrEngine.cpp
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/OcrEngine.h
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/OcrDialog.cpp
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/OcrDialog.h
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/OcrSelectDialog.cpp
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/OcrSelectDialog.h
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/TableOcrClient.cpp
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/TableOcrClient.h
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/TableOcrDialog.cpp
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/TableOcrDialog.h
    )
    janus_add_suite_dispatch(tOcrPluginTests ENTRIES OcrEngine OcrDialog OcrOnnxBackend OcrPluginUi TableOcr)
    target_include_directories(tOcrPluginTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/ocr/src)
    target_link_libraries(tOcrPluginTests PRIVATE Qt6::Core Qt6::Gui Qt6::Concurrent Qt6::Test windowsapp janus::janus-ui janus::janus-core janus::janus-plugin-sdk janus::janus-base janus::ai Qt6::Widgets Qt6::Network)
    add_dependencies(tOcrPluginTests JanusAiWorker ocr)
    add_test(NAME OcrEngine COMMAND tOcrPluginTests --suite OcrEngine)
    set_tests_properties(OcrEngine PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
    add_test(NAME OcrDialog COMMAND tOcrPluginTests --suite OcrDialog)
    set_tests_properties(OcrDialog PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-base>;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-ui>")
    add_test(NAME OcrOnnxBackend COMMAND tOcrPluginTests --suite OcrOnnxBackend)
    set_tests_properties(OcrOnnxBackend PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-base>;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-ui>")
    add_test(NAME OcrPluginUi COMMAND tOcrPluginTests --suite OcrPluginUi)
    set_tests_properties(OcrPluginUi PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
    add_test(NAME TableOcr COMMAND tOcrPluginTests --suite TableOcr)
    set_tests_properties(TableOcr PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-base>")
endif()

# ---- tMattingPluginTests (4 suites) ----
add_executable(tMattingPluginTests
    MattingEngineTest.cpp
    MattingModelEngineTest.cpp
    MattingModelUiTest.cpp
    MattingPluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/matting/src/MattingEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/matting/src/MattingEngine.h
    ${CMAKE_SOURCE_DIR}/plugins/matting/src/MattingModelEngine.cpp
)
janus_add_suite_dispatch(tMattingPluginTests ENTRIES MattingEngine MattingModelEngine MattingModelUi MattingPluginUi)
target_include_directories(tMattingPluginTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/matting/src ${CMAKE_SOURCE_DIR}/plugin-sdk/include)
target_link_libraries(tMattingPluginTests PRIVATE Qt6::Gui Qt6::Test janus::ai janus::janus-core janus::janus-ui janus::janus-base janus::janus-plugin-sdk Qt6::Widgets)
add_dependencies(tMattingPluginTests JanusAiWorker ai-matting)
add_test(NAME MattingEngine COMMAND tMattingPluginTests --suite MattingEngine)
set_tests_properties(MattingEngine PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME MattingPluginUi COMMAND tMattingPluginTests --suite MattingPluginUi)
set_tests_properties(MattingPluginUi PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME MattingModelEngine COMMAND tMattingPluginTests --suite MattingModelEngine)
set_tests_properties(MattingModelEngine PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME MattingModelUi COMMAND tMattingPluginTests --suite MattingModelUi)
set_tests_properties(MattingModelUi PROPERTIES TIMEOUT 120 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")

# ---- tUpscalePluginTests (3 suites) ----
add_executable(tUpscalePluginTests
    UpscaleEngineTest.cpp
    UpscalePrecheckDialogTest.cpp
    UpscalePluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/ai-upscale/src/UpscaleEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/ai-upscale/src/UpscalePrecheckDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/ai-upscale/src/UpscalePrecheckDialog.h
)
janus_add_suite_dispatch(tUpscalePluginTests ENTRIES UpscaleEngine UpscalePrecheckDialog UpscalePluginUi)
target_include_directories(tUpscalePluginTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/ai-upscale/src)
target_link_libraries(tUpscalePluginTests PRIVATE janus::ai janus::janus-core Qt6::Test Qt6::Widgets janus::janus-ui janus::janus-base janus::janus-plugin-sdk)
add_dependencies(tUpscalePluginTests JanusAiWorker ai-upscale)
add_test(NAME UpscaleEngine COMMAND tUpscalePluginTests --suite UpscaleEngine)
set_tests_properties(UpscaleEngine PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME UpscalePrecheckDialog COMMAND tUpscalePluginTests --suite UpscalePrecheckDialog)
set_tests_properties(UpscalePrecheckDialog PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME UpscalePluginUi COMMAND tUpscalePluginTests --suite UpscalePluginUi)
set_tests_properties(UpscalePluginUi PROPERTIES TIMEOUT 180 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")

# ---- tInpaintPluginTests (3 suites) ----
add_executable(tInpaintPluginTests
    InpaintEngineTest.cpp
    InpaintMaskTest.cpp
    InpaintPluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/ai-inpaint/src/InpaintEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/ai-inpaint/src/InpaintMask.cpp
    ${CMAKE_SOURCE_DIR}/plugins/ai-inpaint/src/InpaintCanvas.cpp
)
janus_add_suite_dispatch(tInpaintPluginTests ENTRIES InpaintEngine InpaintMask InpaintPluginUi)
target_include_directories(tInpaintPluginTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/ai-inpaint/src)
target_link_libraries(tInpaintPluginTests PRIVATE janus::ai janus::janus-core Qt6::Test Qt6::Widgets janus::janus-ui janus::janus-base janus::janus-plugin-sdk)
add_dependencies(tInpaintPluginTests JanusAiWorker ai-inpaint)
add_test(NAME InpaintEngine COMMAND tInpaintPluginTests --suite InpaintEngine)
set_tests_properties(InpaintEngine PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME InpaintMask COMMAND tInpaintPluginTests --suite InpaintMask)
set_tests_properties(InpaintMask PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME InpaintPluginUi COMMAND tInpaintPluginTests --suite InpaintPluginUi)
set_tests_properties(InpaintPluginUi PROPERTIES TIMEOUT 240 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")

# ---- tScreenshotPluginTests (1 suite) ----
add_executable(tScreenshotPluginTests
    ScreenshotPluginTest.cpp
)
janus_add_suite_dispatch(tScreenshotPluginTests ENTRIES ScreenshotPlugin)
target_include_directories(tScreenshotPluginTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/screenshot/src)
target_link_libraries(tScreenshotPluginTests PRIVATE Qt6::Core Qt6::Concurrent Qt6::Gui Qt6::Widgets Qt6::Test janus::janus-base janus::janus-plugin-sdk janus::janus-core janus::janus-ui-kit)
add_dependencies(tScreenshotPluginTests screenshot)
add_test(NAME ScreenshotPlugin COMMAND tScreenshotPluginTests --suite ScreenshotPlugin)
set_tests_properties(ScreenshotPlugin PROPERTIES TIMEOUT 60 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")

# ---- tMainWindowSuite (53 suites) ----
add_executable(tMainWindowSuite
    MainWindowThumbTest.cpp
    MainWindowSessionTest.cpp
    MainWindowUndoTest.cpp
    MainWindowAnimationTest.cpp
    MainWindowApngTest.cpp
    MainWindowGestureTest.cpp
    MainWindowTrayTest.cpp
    MainWindowFileOpsTest.cpp
    MainWindowEnsureFullTest.cpp
    MainWindowOutputSourceTest.cpp
    MainWindowLoadingTest.cpp
    MainWindowClipboardTest.cpp
    MainWindowDropTest.cpp
    MainWindowNavArrowsTest.cpp
    MainWindowWheelTest.cpp
    MainWindowUrlOpenTest.cpp
    MainWindowStatusBarTest.cpp
    MainWindowFindBarTest.cpp
    MainWindowMenuBarTest.cpp
    MainWindowFullScreenTest.cpp
    MainWindowDockTest.cpp
    MainWindowChromeTest.cpp
    MainWindowFontScaleTest.cpp
    MainWindowDailyModeTest.cpp
    MainWindowUnsavedTest.cpp
    MainWindowUsageModeTest.cpp
    MainWindowEditorSessionTest.cpp
    MainWindowEditRecordTest.cpp
    MainWindowPyramidTest.cpp
    MainWindowTabsTest.cpp
    QuickSaveE2ETest.cpp
    SlideshowRequestE2ETest.cpp
    DeletePipelineE2ETest.cpp
    AerialOverlayE2ETest.cpp
    MagnifierPanelE2ETest.cpp
    FileWatcherE2ETest.cpp
    DuplicateCleanerWindowTest.cpp
    MetadataPrivacyDialogTest.cpp
    ProFormatPreviewTest.cpp
    DisplayColorTest.cpp
    LibraryIndexTest.cpp
    ThemeServiceTest.cpp
    EditorAccentTest.cpp
    ThemeToggleE2ETest.cpp
    ThemeFontsTest.cpp
    WindowGeometryPolicyTest.cpp
    ImageViewGestureTest.cpp
    RawDevelopDialogTest.cpp
    ScreenshotCaptureTest.cpp
    WindowsShellActionsTest.cpp
    WindowsLockScreenControllerTest.cpp
    PixelResidencyControllerTest.cpp
    GpuCanvasTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/MenuBarMenu.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/MenuBarMenu.h
    TestDng.h
    ${CMAKE_SOURCE_DIR}/ui/src/RawDevelopDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/RawDevelopDialog.h
    ${CMAKE_SOURCE_DIR}/ui-kit/src/ScreenshotCapture.cpp
    ${CMAKE_SOURCE_DIR}/ui-kit/src/ScreenshotCapture.h
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/WindowsOpenWithController.h
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/WindowsFileExplorerController.h
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/WindowsLockScreenController.h
    ${CMAKE_SOURCE_DIR}/core/src/DocumentSession.cpp
    ${CMAKE_SOURCE_DIR}/core/src/DocumentSession.h
)
janus_add_suite_dispatch(tMainWindowSuite ENTRIES MainWindowThumb MainWindowSession MainWindowUndo MainWindowAnimation MainWindowApng MainWindowGesture MainWindowTray MainWindowFileOps MainWindowEnsureFull MainWindowOutputSource MainWindowLoading MainWindowClipboard MainWindowDrop MainWindowNavArrows MainWindowWheel MainWindowUrlOpen MainWindowStatusBar MainWindowFindBar MainWindowMenuBar MainWindowFullScreen MainWindowDock MainWindowChrome MainWindowFontScale MainWindowDailyMode MainWindowUnsaved MainWindowUsageMode MainWindowEditorSession MainWindowEditRecord MainWindowPyramid MainWindowTabs QuickSaveE2E SlideshowRequestE2E DeletePipelineE2E AerialOverlayE2E MagnifierPanelE2E FileWatcherE2E DuplicateCleanerWindow MetadataPrivacyDialog ProFormatPreview DisplayColor LibraryIndex ThemeService EditorAccent ThemeToggleE2E ThemeFonts WindowGeometryPolicy ImageViewGesture RawDevelopDialog ScreenshotCapture WindowsShellActions WindowsLockScreenController PixelResidencyController GpuCanvas)
target_include_directories(tMainWindowSuite PRIVATE ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui-kit/src ${CMAKE_SOURCE_DIR}/core/src ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include)
target_link_libraries(tMainWindowSuite PRIVATE janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test janus::janus-plugin-sdk Qt6::Concurrent Qt6::Sql Qt6::Gui Qt6::OpenGLWidgets)
if(JANUS_HAS_LIBRAW)
    target_compile_definitions(tMainWindowSuite PRIVATE JANUS_TEST_HAS_LIBRAW=1)
endif()
if(WIN32)
    target_link_libraries(tMainWindowSuite PRIVATE dwmapi user32)
endif()
add_test(NAME WindowsShellActions COMMAND tMainWindowSuite --suite WindowsShellActions)
set_tests_properties(WindowsShellActions PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-ui>")
add_test(NAME WindowsLockScreenController COMMAND tMainWindowSuite --suite WindowsLockScreenController)
set_tests_properties(WindowsLockScreenController PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-ui>")
add_test(NAME DuplicateCleanerWindow COMMAND tMainWindowSuite --suite DuplicateCleanerWindow)
set_tests_properties(DuplicateCleanerWindow PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-base>;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-ui>;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME MetadataPrivacyDialog COMMAND tMainWindowSuite --suite MetadataPrivacyDialog)
set_tests_properties(MetadataPrivacyDialog PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-base>;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-ui>;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME ProFormatPreview COMMAND tMainWindowSuite --suite ProFormatPreview)
set_tests_properties(ProFormatPreview PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-base>;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-ui>;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME DisplayColor COMMAND tMainWindowSuite --suite DisplayColor)
set_tests_properties(DisplayColor PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-base>;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-ui>;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME QuickSaveE2E COMMAND tMainWindowSuite --suite QuickSaveE2E)
set_tests_properties(QuickSaveE2E PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME MainWindowThumb COMMAND tMainWindowSuite --suite MainWindowThumb)
set_tests_properties(MainWindowThumb PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME MainWindowSession COMMAND tMainWindowSuite --suite MainWindowSession)
set_tests_properties(MainWindowSession PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME WindowGeometryPolicy COMMAND tMainWindowSuite --suite WindowGeometryPolicy)
set_tests_properties(WindowGeometryPolicy PROPERTIES TIMEOUT 30 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME RawDevelopDialog COMMAND tMainWindowSuite --suite RawDevelopDialog)
set_tests_properties(RawDevelopDialog PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME MainWindowEditRecord COMMAND tMainWindowSuite --suite MainWindowEditRecord)
set_tests_properties(MainWindowEditRecord PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME MainWindowEditorSession COMMAND tMainWindowSuite --suite MainWindowEditorSession)
set_tests_properties(MainWindowEditorSession PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME MainWindowDailyMode COMMAND tMainWindowSuite --suite MainWindowDailyMode)
set_tests_properties(MainWindowDailyMode PROPERTIES TIMEOUT 120 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME MainWindowUnsaved COMMAND tMainWindowSuite --suite MainWindowUnsaved)
set_tests_properties(MainWindowUnsaved PROPERTIES TIMEOUT 120 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME MainWindowUsageMode COMMAND tMainWindowSuite --suite MainWindowUsageMode)
set_tests_properties(MainWindowUsageMode PROPERTIES TIMEOUT 120 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME MainWindowUndo COMMAND tMainWindowSuite --suite MainWindowUndo)
set_tests_properties(MainWindowUndo PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME MainWindowAnimation COMMAND tMainWindowSuite --suite MainWindowAnimation)
set_tests_properties(MainWindowAnimation PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME MainWindowApng COMMAND tMainWindowSuite --suite MainWindowApng)
set_tests_properties(MainWindowApng PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME ImageViewGesture COMMAND tMainWindowSuite --suite ImageViewGesture)
set_tests_properties(ImageViewGesture PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME MainWindowGesture COMMAND tMainWindowSuite --suite MainWindowGesture)
set_tests_properties(MainWindowGesture PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME MainWindowTray COMMAND tMainWindowSuite --suite MainWindowTray)
set_tests_properties(MainWindowTray PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME MainWindowFileOps COMMAND tMainWindowSuite --suite MainWindowFileOps)
add_test(NAME MainWindowEnsureFull COMMAND tMainWindowSuite --suite MainWindowEnsureFull)
set_tests_properties(MainWindowEnsureFull PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME MainWindowOutputSource COMMAND tMainWindowSuite --suite MainWindowOutputSource)
set_tests_properties(MainWindowOutputSource PROPERTIES TIMEOUT 90 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME MainWindowLoading COMMAND tMainWindowSuite --suite MainWindowLoading)
set_tests_properties(MainWindowLoading PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME MainWindowClipboard COMMAND tMainWindowSuite --suite MainWindowClipboard)
set_tests_properties(MainWindowClipboard PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME MainWindowDrop COMMAND tMainWindowSuite --suite MainWindowDrop)
add_test(NAME MainWindowNavArrows COMMAND tMainWindowSuite --suite MainWindowNavArrows)
add_test(NAME MainWindowWheel COMMAND tMainWindowSuite --suite MainWindowWheel)
add_test(NAME MainWindowUrlOpen COMMAND tMainWindowSuite --suite MainWindowUrlOpen)
set_tests_properties(MainWindowUrlOpen PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME SlideshowRequestE2E COMMAND tMainWindowSuite --suite SlideshowRequestE2E)
add_test(NAME DeletePipelineE2E COMMAND tMainWindowSuite --suite DeletePipelineE2E)
add_test(NAME MainWindowStatusBar COMMAND tMainWindowSuite --suite MainWindowStatusBar)
set_tests_properties(MainWindowStatusBar PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME MainWindowFindBar COMMAND tMainWindowSuite --suite MainWindowFindBar)
set_tests_properties(MainWindowFindBar PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME MainWindowMenuBar COMMAND tMainWindowSuite --suite MainWindowMenuBar)
set_tests_properties(MainWindowMenuBar PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME MainWindowFullScreen COMMAND tMainWindowSuite --suite MainWindowFullScreen)
set_tests_properties(MainWindowFullScreen PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME MainWindowDock COMMAND tMainWindowSuite --suite MainWindowDock)
set_tests_properties(MainWindowDock PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME MainWindowChrome COMMAND tMainWindowSuite --suite MainWindowChrome)
set_tests_properties(MainWindowChrome PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME MainWindowFontScale COMMAND tMainWindowSuite --suite MainWindowFontScale)
set_tests_properties(MainWindowFontScale PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME AerialOverlayE2E COMMAND tMainWindowSuite --suite AerialOverlayE2E)
set_tests_properties(AerialOverlayE2E PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME MagnifierPanelE2E COMMAND tMainWindowSuite --suite MagnifierPanelE2E)
set_tests_properties(MagnifierPanelE2E PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME FileWatcherE2E COMMAND tMainWindowSuite --suite FileWatcherE2E)
set_tests_properties(FileWatcherE2E PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME ThemeService COMMAND tMainWindowSuite --suite ThemeService)
set_tests_properties(ThemeService PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME EditorAccent COMMAND tMainWindowSuite --suite EditorAccent)
set_tests_properties(EditorAccent PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME ThemeToggleE2E COMMAND tMainWindowSuite --suite ThemeToggleE2E)
set_tests_properties(ThemeToggleE2E PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME ThemeFonts COMMAND tMainWindowSuite --suite ThemeFonts)
set_tests_properties(ThemeFonts PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME LibraryIndex COMMAND tMainWindowSuite --suite LibraryIndex)
set_tests_properties(LibraryIndex PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-ui>;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-base>")
add_test(NAME GpuCanvas COMMAND tMainWindowSuite --suite GpuCanvas)
set_tests_properties(GpuCanvas PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME ScreenshotCapture COMMAND tMainWindowSuite --suite ScreenshotCapture)
set_tests_properties(ScreenshotCapture PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME PixelResidencyController COMMAND tMainWindowSuite --suite PixelResidencyController)
set_tests_properties(PixelResidencyController PROPERTIES TIMEOUT 180 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME MainWindowPyramid COMMAND tMainWindowSuite --suite MainWindowPyramid)
set_tests_properties(MainWindowPyramid PROPERTIES TIMEOUT 180 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME MainWindowTabs COMMAND tMainWindowSuite --suite MainWindowTabs)
set_tests_properties(MainWindowTabs PROPERTIES TIMEOUT 90 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")

# ---- tMainWindowRhiSuite (4 suites) ----
add_executable(tMainWindowRhiSuite
    MainWindowPixelStorageTest.cpp
    MainWindowRhiCanvasTest.cpp
    ImageViewBackingTest.cpp
    RhiResidencyWidgetTest.cpp
)
janus_add_suite_dispatch(tMainWindowRhiSuite ENTRIES MainWindowPixelStorage MainWindowRhiCanvas ImageViewBacking RhiResidencyWidget)
target_include_directories(tMainWindowRhiSuite PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tMainWindowRhiSuite PRIVATE janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Test Qt6::Widgets)
if(WIN32)
    target_link_libraries(tMainWindowRhiSuite PRIVATE user32 gdi32)
endif()
add_test(NAME MainWindowPixelStorage COMMAND tMainWindowRhiSuite --suite MainWindowPixelStorage)
set_tests_properties(MainWindowPixelStorage PROPERTIES TIMEOUT 120 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
if(WIN32)
    add_test(NAME MainWindowPixelStorageD3D11 COMMAND tMainWindowRhiSuite --suite MainWindowPixelStorage nativeAutomaticResidencyRestoresOutputsAndReusesUndoBacking nativeResidencyResumesAfterCropModalCompareAndShow nativeWindowDestructionCancelsQueuedResidency)
    set_tests_properties(MainWindowPixelStorageD3D11 PROPERTIES TIMEOUT 180 RUN_SERIAL TRUE ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:windows;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;JANUS_TEST_NATIVE_RHI=set:1;QSG_RHI_PREFER_SOFTWARE_RENDERER=set:1;QT_FORCE_STDERR_LOGGING=set:1")
endif()
add_test(NAME MainWindowRhiCanvas COMMAND tMainWindowRhiSuite --suite MainWindowRhiCanvas)
set_tests_properties(MainWindowRhiCanvas PROPERTIES TIMEOUT 60 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;QT_FORCE_STDERR_LOGGING=set:1")
if(WIN32)
    add_test(NAME MainWindowRhiCanvasD3D11 COMMAND tMainWindowRhiSuite --suite MainWindowRhiCanvas nativeStaticPixelsAndInteractions nativeTransparentCheckerMatchesRaster nativeUnsupportedSourcesAndFailureReturnToRaster nativePyramidTilesTransformsAndFallback nativeHugeProviderAndLowResolutionPromotion nativeTiledCopyUsesAuthoritativeEdit)
    set_tests_properties(MainWindowRhiCanvasD3D11 PROPERTIES TIMEOUT 120 RUN_SERIAL TRUE ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:windows;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;JANUS_TEST_NATIVE_RHI=set:1;QSG_RHI_PREFER_SOFTWARE_RENDERER=set:1;QT_FORCE_STDERR_LOGGING=set:1")
endif()
add_test(NAME ImageViewBacking COMMAND tMainWindowRhiSuite --suite ImageViewBacking)
set_tests_properties(ImageViewBacking PROPERTIES TIMEOUT 120 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")
if(WIN32)
    add_test(NAME ImageViewBackingD3D11 COMMAND tMainWindowRhiSuite --suite ImageViewBacking nativeStaticRhiReplacementUsesSubmittedFrameAndReleasesCpuTile nativeBackendFailureFallsBackBeforeAcknowledgement)
    set_tests_properties(ImageViewBackingD3D11 PROPERTIES TIMEOUT 120 RUN_SERIAL TRUE ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:windows;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;JANUS_TEST_NATIVE_RHI=set:1;QSG_RHI_PREFER_SOFTWARE_RENDERER=set:1;QT_FORCE_STDERR_LOGGING=set:1")
endif()
add_test(NAME RhiResidencyWidget COMMAND tMainWindowRhiSuite --suite RhiResidencyWidget)
set_tests_properties(RhiResidencyWidget PROPERTIES TIMEOUT 60 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")
if(WIN32)
    add_test(NAME RhiResidencyWidgetD3D11 COMMAND tMainWindowRhiSuite --suite RhiResidencyWidget nullResourceLifecycleLocksBackend d3d11RendersImageAndResizes d3d11TransparentEdgeHasNoHalo d3d11AsyncReadbackPreservesSource d3d11CancelReplaceAndDestroy d3d11HiddenRequestTimesOut d3d11SourceTransformAndFrames d3d11CanvasBackgroundAndOverlay d3d11PyramidBudgetPanAndReplacement d3d11PyramidHalosRotationAndDpr)
    set_tests_properties(RhiResidencyWidgetD3D11 PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:windows;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;JANUS_TEST_NATIVE_RHI=set:1;QSG_RHI_PREFER_SOFTWARE_RENDERER=set:1;QT_FORCE_STDERR_LOGGING=set:1")
endif()

# ---- tBaseSuite (11 suites) ----
add_executable(tBaseSuite
    LoggerTest.cpp
    SingleInstanceGuardTest.cpp
    ConfigStoreTest.cpp
    NetworkProxyPolicyTest.cpp
    TempSessionCleanupTest.cpp
    FutureResultTest.cpp
    AutostartManagerTest.cpp
    GlobalHotkeyManagerTest.cpp
    ThreadPoolTuningTest.cpp
    CrashHandlerTest.cpp
    CommandLineTest.cpp
    ByteSizeFormatTest.cpp
    ${CMAKE_SOURCE_DIR}/app/src/CommandLine.cpp
    ${CMAKE_SOURCE_DIR}/app/src/CommandLine.h
)
janus_add_suite_dispatch(tBaseSuite ENTRIES Logger SingleInstanceGuard ConfigStore NetworkProxyPolicy TempSessionCleanup FutureResult AutostartManager GlobalHotkeyManager ThreadPoolTuning CrashHandler CommandLine ByteSizeFormat)
target_include_directories(tBaseSuite PRIVATE ${CMAKE_SOURCE_DIR}/app/src)
target_link_libraries(tBaseSuite PRIVATE janus::janus-base Qt6::Test Qt6::Network Qt6::Concurrent Qt6::Gui Qt6::Core)
if(WIN32)
    target_link_libraries(tBaseSuite PRIVATE user32)
endif()
add_test(NAME Logger COMMAND tBaseSuite --suite Logger)
set_tests_properties(Logger PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
add_test(NAME SingleInstanceGuard COMMAND tBaseSuite --suite SingleInstanceGuard)
add_test(NAME ConfigStore COMMAND tBaseSuite --suite ConfigStore)
set_tests_properties(ConfigStore PROPERTIES TIMEOUT 60 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
add_test(NAME NetworkProxyPolicy COMMAND tBaseSuite --suite NetworkProxyPolicy)
set_tests_properties(NetworkProxyPolicy PROPERTIES TIMEOUT 60 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME TempSessionCleanup COMMAND tBaseSuite --suite TempSessionCleanup)
set_tests_properties(TempSessionCleanup PROPERTIES TIMEOUT 60 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
add_test(NAME FutureResult COMMAND tBaseSuite --suite FutureResult)
set_tests_properties(FutureResult PROPERTIES TIMEOUT 60 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
add_test(NAME AutostartManager COMMAND tBaseSuite --suite AutostartManager)
add_test(NAME GlobalHotkeyManager COMMAND tBaseSuite --suite GlobalHotkeyManager)
add_test(NAME ThreadPoolTuning COMMAND tBaseSuite --suite ThreadPoolTuning)
add_test(NAME CrashHandler COMMAND tBaseSuite --suite CrashHandler)
set_tests_properties(CrashHandler PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
add_test(NAME CommandLine COMMAND tBaseSuite --suite CommandLine)
add_test(NAME ByteSizeFormat COMMAND tBaseSuite --suite ByteSizeFormat)
set_tests_properties(ByteSizeFormat PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")

# ---- tPluginSdkSuite (8 suites) ----
add_executable(tPluginSdkSuite
    EventBusThreadTest.cpp
    CommandRegistryTest.cpp
    ServiceLocatorTest.cpp
    ThemeTypesTest.cpp
    MarketSignatureTest.cpp
    PluginMarketplaceTest.cpp
    ScopedPluginContextTest.cpp
    PluginManagerTest.cpp
    ${CMAKE_SOURCE_DIR}/core/src/ScopedPluginContext.cpp
    ${CMAKE_SOURCE_DIR}/core/src/ScopedPluginContext.h
)
janus_add_suite_dispatch(tPluginSdkSuite ENTRIES EventBusThread CommandRegistry ServiceLocator ThemeTypes MarketSignature PluginMarketplace ScopedPluginContext PluginManager)
target_include_directories(tPluginSdkSuite PRIVATE ${CMAKE_SOURCE_DIR}/plugin-sdk/src ${CMAKE_SOURCE_DIR}/core/src)
target_link_libraries(tPluginSdkSuite PRIVATE janus::janus-plugin-sdk janus::janus-base Qt6::Test Qt6::Core Qt6::Gui janus::janus-core)
add_dependencies(tPluginSdkSuite tPluginManagerFixtures)
add_test(NAME PluginManager COMMAND tPluginSdkSuite --suite PluginManager)
set_tests_properties(PluginManager PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
add_test(NAME ScopedPluginContext COMMAND tPluginSdkSuite --suite ScopedPluginContext)
add_test(NAME EventBusThread COMMAND tPluginSdkSuite --suite EventBusThread)
add_test(NAME CommandRegistry COMMAND tPluginSdkSuite --suite CommandRegistry)
set_tests_properties(CommandRegistry PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
add_test(NAME ServiceLocator COMMAND tPluginSdkSuite --suite ServiceLocator)
set_tests_properties(ServiceLocator PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
add_test(NAME ThemeTypes COMMAND tPluginSdkSuite --suite ThemeTypes)
set_tests_properties(ThemeTypes PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
add_test(NAME MarketSignature COMMAND tPluginSdkSuite --suite MarketSignature)
set_tests_properties(MarketSignature PROPERTIES TIMEOUT 120 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME PluginMarketplace COMMAND tPluginSdkSuite --suite PluginMarketplace)
set_tests_properties(PluginMarketplace PROPERTIES TIMEOUT 120 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_FORCE_STDERR_LOGGING=set:1")

# ---- tCoreSuite (37 suites) ----
add_executable(tCoreSuite
    DirectoryNavigatorTest.cpp
    RecentFilesTest.cpp
    ImageSourceRegistryTest.cpp
    DecodePolicyTest.cpp
    SystemThumbnailerTest.cpp
    QtImageSourceTest.cpp
    FrameCacheTest.cpp
    DocumentSessionTest.cpp
    DocumentPixelStorageTest.cpp
    FrameCacheStorageTest.cpp
    SvgImageSourceTest.cpp
    TextureFormatTest.cpp
    DuplicateFinderTest.cpp
    MetadataPrivacyTest.cpp
    WicRuntimeTest.cpp
    FloatNormalizeTest.cpp
    WicImageSourceTest.cpp
    WicRegistryE2ETest.cpp
    SafeSaverPixelMetadataTest.cpp
    QuickSaverTest.cpp
    EditUndoStackTest.cpp
    EditorSessionTest.cpp
    EditRecordTest.cpp
    RawDevelopTest.cpp
    ApngDecoderTest.cpp
    OklchColorTest.cpp
    PrecisionTest.cpp
    DeepColorSourceTest.cpp
    ThemeTokensTest.cpp
    ThemeStyleSheetTest.cpp
    ExactImageBackingTest.cpp
    ExactImageBackingStoreTest.cpp
    ExactImageBackingProofTest.cpp
    ExactImagePyramidTest.cpp
    ImagePyramidTest.cpp
    DocumentSessionPyramidTest.cpp
    ImageAttributesTest.cpp
    ImgKernelTest.cpp
    ${CMAKE_SOURCE_DIR}/core/src/DirectoryNavigator.cpp
    ${CMAKE_SOURCE_DIR}/core/src/ImageSourceRegistry.cpp
    ${CMAKE_SOURCE_DIR}/core/src/QtImageSource.cpp
    ${CMAKE_SOURCE_DIR}/core/src/QtImageSource.h
    ${CMAKE_SOURCE_DIR}/core/src/DocumentSession.cpp
    ${CMAKE_SOURCE_DIR}/core/src/DocumentSession.h
    ${CMAKE_SOURCE_DIR}/core/src/WicRuntime.cpp
    ${CMAKE_SOURCE_DIR}/core/src/WicRuntime.h
    ${CMAKE_SOURCE_DIR}/core/src/FloatNormalize.cpp
    ${CMAKE_SOURCE_DIR}/core/src/FloatNormalize.h
    ${CMAKE_SOURCE_DIR}/core/src/WicImageSource.cpp
    ${CMAKE_SOURCE_DIR}/core/src/WicImageSource.h
    ${CMAKE_SOURCE_DIR}/core/src/EditUndoStack.cpp
    TestDng.h
)
janus_add_suite_dispatch(tCoreSuite ENTRIES DirectoryNavigator RecentFiles ImageSourceRegistry DecodePolicy SystemThumbnailer QtImageSource FrameCache DocumentSession DocumentPixelStorage FrameCacheStorage SvgImageSource TextureFormat DuplicateFinder MetadataPrivacy WicRuntime FloatNormalize WicImageSource WicRegistryE2E SafeSaverPixelMetadata QuickSaver EditUndoStack EditorSession EditRecord RawDevelop ApngDecoder OklchColor Precision DeepColorSource ThemeTokens ThemeStyleSheet ExactImageBacking ExactImageBackingStore ExactImageBackingProof ExactImagePyramid ImagePyramid DocumentSessionPyramid ImageAttributes ImgKernel)
target_include_directories(tCoreSuite PRIVATE ${CMAKE_SOURCE_DIR}/core/src ${CMAKE_SOURCE_DIR}/libs/imgkernel/src)
target_compile_definitions(tCoreSuite PRIVATE JANUS_TEST_FIXTURES="${CMAKE_SOURCE_DIR}/tests/fixtures")
target_link_libraries(tCoreSuite PRIVATE janus::janus-core janus::janus-ui-kit janus::janus-base janus::janus-plugin-sdk Qt6::Test Qt6::Gui windowscodecs ole32 Qt6::Widgets janus::imgkernel)
if(JANUS_HAS_ZLIB)
    target_compile_definitions(tCoreSuite PRIVATE JANUS_SVG_HAS_ZLIB=1)
    target_link_libraries(tCoreSuite PRIVATE janus::zlib)
endif()
if(JANUS_HAS_LIBRAW)
    target_compile_definitions(tCoreSuite PRIVATE JANUS_TEST_HAS_LIBRAW=1)
endif()
add_test(NAME DirectoryNavigator COMMAND tCoreSuite --suite DirectoryNavigator)
set_tests_properties(DirectoryNavigator PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
add_test(NAME RecentFiles COMMAND tCoreSuite --suite RecentFiles)
set_tests_properties(RecentFiles PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
add_test(NAME ImageSourceRegistry COMMAND tCoreSuite --suite ImageSourceRegistry)
set_tests_properties(ImageSourceRegistry PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
add_test(NAME DecodePolicy COMMAND tCoreSuite --suite DecodePolicy)
add_test(NAME SystemThumbnailer COMMAND tCoreSuite --suite SystemThumbnailer)
set_tests_properties(SystemThumbnailer PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME QtImageSource COMMAND tCoreSuite --suite QtImageSource)
set_tests_properties(QtImageSource PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME FrameCache COMMAND tCoreSuite --suite FrameCache)
set_tests_properties(FrameCache PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
add_test(NAME DocumentSession COMMAND tCoreSuite --suite DocumentSession)
set_tests_properties(DocumentSession PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
add_test(NAME DocumentPixelStorage COMMAND tCoreSuite --suite DocumentPixelStorage)
set_tests_properties(DocumentPixelStorage PROPERTIES TIMEOUT 120 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME FrameCacheStorage COMMAND tCoreSuite --suite FrameCacheStorage)
set_tests_properties(FrameCacheStorage PROPERTIES TIMEOUT 60 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME SvgImageSource COMMAND tCoreSuite --suite SvgImageSource)
set_tests_properties(SvgImageSource PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME TextureFormat COMMAND tCoreSuite --suite TextureFormat)
add_test(NAME DuplicateFinder COMMAND tCoreSuite --suite DuplicateFinder)
add_test(NAME MetadataPrivacy COMMAND tCoreSuite --suite MetadataPrivacy)
add_test(NAME WicRuntime COMMAND tCoreSuite --suite WicRuntime)
set_tests_properties(WicRuntime PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME FloatNormalize COMMAND tCoreSuite --suite FloatNormalize)
set_tests_properties(FloatNormalize PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME WicImageSource COMMAND tCoreSuite --suite WicImageSource)
set_tests_properties(WicImageSource PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME WicRegistryE2E COMMAND tCoreSuite --suite WicRegistryE2E)
set_tests_properties(WicRegistryE2E PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
add_test(NAME SafeSaverPixelMetadata COMMAND tCoreSuite --suite SafeSaverPixelMetadata)
set_tests_properties(SafeSaverPixelMetadata PROPERTIES TIMEOUT 60 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME QuickSaver COMMAND tCoreSuite --suite QuickSaver)
set_tests_properties(QuickSaver PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME EditUndoStack COMMAND tCoreSuite --suite EditUndoStack)
set_tests_properties(EditUndoStack PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME EditorSession COMMAND tCoreSuite --suite EditorSession)
set_tests_properties(EditorSession PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME EditRecord COMMAND tCoreSuite --suite EditRecord)
add_test(NAME RawDevelop COMMAND tCoreSuite --suite RawDevelop)
add_test(NAME ImgKernel COMMAND tCoreSuite --suite ImgKernel)
set_tests_properties(ImgKernel PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME ApngDecoder COMMAND tCoreSuite --suite ApngDecoder)
set_tests_properties(ApngDecoder PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME OklchColor COMMAND tCoreSuite --suite OklchColor)
set_tests_properties(OklchColor PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
add_test(NAME Precision COMMAND tCoreSuite --suite Precision)
set_tests_properties(Precision PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
add_test(NAME DeepColorSource COMMAND tCoreSuite --suite DeepColorSource)
set_tests_properties(DeepColorSource PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
add_test(NAME ThemeTokens COMMAND tCoreSuite --suite ThemeTokens)
set_tests_properties(ThemeTokens PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
add_test(NAME ThemeStyleSheet COMMAND tCoreSuite --suite ThemeStyleSheet)
set_tests_properties(ThemeStyleSheet PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME ExactImageBacking COMMAND tCoreSuite --suite ExactImageBacking)
set_tests_properties(ExactImageBacking PROPERTIES TIMEOUT 120 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME ExactImageBackingStore COMMAND tCoreSuite --suite ExactImageBackingStore)
set_tests_properties(ExactImageBackingStore PROPERTIES TIMEOUT 180 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME ExactImageBackingProof COMMAND tCoreSuite --suite ExactImageBackingProof)
set_tests_properties(ExactImageBackingProof PROPERTIES TIMEOUT 180 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME ExactImagePyramid COMMAND tCoreSuite --suite ExactImagePyramid)
set_tests_properties(ExactImagePyramid PROPERTIES TIMEOUT 180 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME ImagePyramid COMMAND tCoreSuite --suite ImagePyramid)
set_tests_properties(ImagePyramid PROPERTIES TIMEOUT 180 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME DocumentSessionPyramid COMMAND tCoreSuite --suite DocumentSessionPyramid)
set_tests_properties(DocumentSessionPyramid PROPERTIES TIMEOUT 180 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME ImageAttributes COMMAND tCoreSuite --suite ImageAttributes)
set_tests_properties(ImageAttributes PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

# ---- tAiSuite (9 suites) ----
add_executable(tAiSuite
    AiWorkerTest.cpp
    AiModelStoreTest.cpp
    SuperResolutionTest.cpp
    InpaintingTest.cpp
    AiWorkerClientTest.cpp
    AiPerfImageIoTest.cpp
    AiInpaintSessionProfileTest.cpp
    WorkerStartupProbeTest.cpp
    AiUpscalePostprocessTest.cpp
)
janus_add_suite_dispatch(tAiSuite ENTRIES AiWorker AiModelStore SuperResolution Inpainting AiWorkerClient AiPerfImageIo AiInpaintSessionProfile WorkerStartupProbe AiUpscalePostprocess)
target_include_directories(tAiSuite PRIVATE ${CMAKE_SOURCE_DIR}/libs/ai/src ${CMAKE_SOURCE_DIR}/base/src ${CMAKE_SOURCE_DIR}/libs/ai/third_party/onnxruntime/include)
target_compile_definitions(tAiSuite PRIVATE
    JANUS_TEST_FIXTURES="${CMAKE_SOURCE_DIR}/tests/fixtures"
    JANUS_AI_RUNTIME_HINT="${CMAKE_SOURCE_DIR}/3rdparty/ai-assets/onnxruntime-win-x64-1.31.0/lib/onnxruntime.dll")
target_link_libraries(tAiSuite PRIVATE Qt6::Core Qt6::Gui Qt6::Test janus::ai Qt6::Concurrent janus::janus-base)
add_dependencies(tAiSuite JanusAiWorker)
add_test(NAME AiInpaintSessionProfile COMMAND tAiSuite --suite AiInpaintSessionProfile)
set_tests_properties(AiInpaintSessionProfile PROPERTIES TIMEOUT 60 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
add_test(NAME WorkerStartupProbe COMMAND tAiSuite --suite WorkerStartupProbe)
set_tests_properties(WorkerStartupProbe PROPERTIES TIMEOUT 60 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME AiUpscalePostprocess COMMAND tAiSuite --suite AiUpscalePostprocess)
set_tests_properties(AiUpscalePostprocess PROPERTIES TIMEOUT 60 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME AiPerfImageIo COMMAND tAiSuite --suite AiPerfImageIo)
set_tests_properties(AiPerfImageIo PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
add_test(NAME AiWorker COMMAND tAiSuite --suite AiWorker)
set_tests_properties(AiWorker PROPERTIES TIMEOUT 120 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME AiModelStore COMMAND tAiSuite --suite AiModelStore)
set_tests_properties(AiModelStore PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME SuperResolution COMMAND tAiSuite --suite SuperResolution)
set_tests_properties(SuperResolution PROPERTIES TIMEOUT 180 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME Inpainting COMMAND tAiSuite --suite Inpainting)
set_tests_properties(Inpainting PROPERTIES TIMEOUT 180 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_FORCE_STDERR_LOGGING=set:1")
add_test(NAME AiWorkerClient COMMAND tAiSuite --suite AiWorkerClient)
set_tests_properties(AiWorkerClient PROPERTIES TIMEOUT 120 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_FORCE_STDERR_LOGGING=set:1")

if(JANUS_HAS_TIFF)
    # ---- tTiffSuite (3 suites) ----
    add_executable(tTiffSuite
        TiffImageSourceTest.cpp
        TiffFloatE2ETest.cpp
        TiffPyramidTest.cpp
        ${CMAKE_SOURCE_DIR}/core/src/TiffImageSource.cpp
        ${CMAKE_SOURCE_DIR}/core/src/TiffPyramid.cpp
        ${CMAKE_SOURCE_DIR}/core/src/FloatNormalize.cpp
    )
    janus_add_suite_dispatch(tTiffSuite ENTRIES TiffImageSource TiffFloatE2E TiffPyramid)
    target_include_directories(tTiffSuite PRIVATE ${CMAKE_SOURCE_DIR}/core/src)
    target_link_libraries(tTiffSuite PRIVATE janus::janus-core janus::janus-base TIFF::tiff Qt6::Test)
    add_test(NAME TiffImageSource COMMAND tTiffSuite --suite TiffImageSource)
    set_tests_properties(TiffImageSource PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
    add_test(NAME TiffFloatE2E COMMAND tTiffSuite --suite TiffFloatE2E)
    set_tests_properties(TiffFloatE2E PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
    add_test(NAME TiffPyramid COMMAND tTiffSuite --suite TiffPyramid)
    set_tests_properties(TiffPyramid PROPERTIES TIMEOUT 240 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")
endif()

if(JANUS_HAS_LIBEXIF)
    # ---- tExifSuite (2 suites) ----
    add_executable(tExifSuite
        ImageMetadataTest.cpp
        SafeSaverTest.cpp
    )
    janus_add_suite_dispatch(tExifSuite ENTRIES ImageMetadata SafeSaver)
    target_link_libraries(tExifSuite PRIVATE janus::janus-core janus::janus-base janus::libexif Qt6::Test Qt6::Gui)
    add_test(NAME ImageMetadata COMMAND tExifSuite --suite ImageMetadata)
    set_tests_properties(ImageMetadata PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
    add_test(NAME SafeSaver COMMAND tExifSuite --suite SafeSaver)
    set_tests_properties(SafeSaver PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
endif()

if(JANUS_HAS_LIBARCHIVE)
    # ---- tArchiveCoreSuite (4 suites) ----
    add_executable(tArchiveCoreSuite
        ArchiveSmokeTest.cpp
        ArchiveExtractorTest.cpp
        ArchiveNavigatorTest.cpp
        ArchiveBrowseSessionTest.cpp
        ${CMAKE_SOURCE_DIR}/core/src/ArchiveExtractor.cpp
        ${CMAKE_SOURCE_DIR}/core/src/ArchiveExtractor.h
        ${CMAKE_SOURCE_DIR}/core/src/DirectoryNavigator.cpp
        ${CMAKE_SOURCE_DIR}/core/src/ArchiveSession.cpp
    )
    janus_add_suite_dispatch(tArchiveCoreSuite ENTRIES ArchiveSmoke ArchiveExtractor ArchiveNavigator ArchiveBrowseSession)
    target_include_directories(tArchiveCoreSuite PRIVATE ${CMAKE_SOURCE_DIR}/core/src)
    target_compile_definitions(tArchiveCoreSuite PRIVATE JANUS_HAS_LIBARCHIVE=1)
    target_link_libraries(tArchiveCoreSuite PRIVATE janus::libarchive Qt6::Test Qt6::Core janus::janus-core janus::janus-base janus::janus-plugin-sdk)
    add_test(NAME ArchiveSmoke COMMAND tArchiveCoreSuite --suite ArchiveSmoke)
    if(JANUS_HAS_LIBARCHIVE AND TEST ArchiveSmoke)
        set_tests_properties(ArchiveSmoke PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/LibArchive/bin")
    endif()
    add_test(NAME ArchiveExtractor COMMAND tArchiveCoreSuite --suite ArchiveExtractor)
    if(JANUS_HAS_LIBARCHIVE AND TEST ArchiveExtractor)
        set_tests_properties(ArchiveExtractor PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/LibArchive/bin")
    endif()
    add_test(NAME ArchiveNavigator COMMAND tArchiveCoreSuite --suite ArchiveNavigator)
    if(JANUS_HAS_LIBARCHIVE AND TEST ArchiveNavigator)
        set_tests_properties(ArchiveNavigator PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/LibArchive/bin")
    endif()
    add_test(NAME ArchiveBrowseSession COMMAND tArchiveCoreSuite --suite ArchiveBrowseSession)
    if(JANUS_HAS_LIBARCHIVE AND TEST ArchiveBrowseSession)
        set_tests_properties(ArchiveBrowseSession PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/LibArchive/bin")
    endif()
endif()

# ---- Intentional Standalone Targets ----
add_executable(tSortingPluginUi SortingPluginUiTest.cpp)
target_link_libraries(tSortingPluginUi PRIVATE janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Widgets Qt6::Test)
add_dependencies(tSortingPluginUi sorting)
add_test(NAME SortingPluginUi COMMAND tSortingPluginUi)
set_tests_properties(SortingPluginUi PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

add_executable(tAiModelsDialog AiModelsDialogTest.cpp ${CMAKE_SOURCE_DIR}/plugins/ai-models/src/AiModelsDialog.cpp ${CMAKE_SOURCE_DIR}/plugins/ai-models/src/AiModelsDialog.h ${CMAKE_SOURCE_DIR}/plugins/ai-models/src/AiDeviceDialog.cpp ${CMAKE_SOURCE_DIR}/plugins/ai-models/src/AiDeviceDialog.h ${CMAKE_SOURCE_DIR}/plugins/ai-models/src/AiDialogParts.cpp)
target_include_directories(tAiModelsDialog PRIVATE ${CMAKE_SOURCE_DIR}/plugins/ai-models/src)
target_link_libraries(tAiModelsDialog PRIVATE janus::ai janus::janus-plugin-sdk Qt6::Widgets Qt6::Concurrent Qt6::Test)
add_test(NAME AiModelsDialog COMMAND tAiModelsDialog)
set_tests_properties(AiModelsDialog PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_FORCE_STDERR_LOGGING=set:1")

if(WIN32)
    add_executable(tDailyToolbarNativeDrag DailyToolbarNativeDragTest.cpp ${CMAKE_SOURCE_DIR}/ui/src/DailyToolbarLayoutDialog.cpp ${CMAKE_SOURCE_DIR}/ui/src/DailyToolbarLayoutDialog.h ${CMAKE_SOURCE_DIR}/ui/resources/janus_brand.qrc ${CMAKE_SOURCE_DIR}/ui/src/BrandDialog.cpp ${CMAKE_SOURCE_DIR}/ui/src/BrandDialog.h ${CMAKE_SOURCE_DIR}/ui/src/DialogTitleBar.cpp ${CMAKE_SOURCE_DIR}/ui/src/DialogTitleBar.h ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.cpp ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.h ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.cpp ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.h)
    target_include_directories(tDailyToolbarNativeDrag PRIVATE ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_BINARY_DIR}/ui/include)
    target_compile_definitions(tDailyToolbarNativeDrag PRIVATE JANUS_UI_API_STATIC_DEFINE)
    target_link_libraries(tDailyToolbarNativeDrag PRIVATE janus::janus-core janus::janus-ui-kit janus::janus-base Qt6::Widgets Qt6::Svg Qt6::Test user32)
    add_test(NAME DailyToolbarNativeDrag COMMAND tDailyToolbarNativeDrag -o -,txt)
    set_tests_properties(DailyToolbarNativeDrag PROPERTIES RUN_SERIAL TRUE TIMEOUT 30 SKIP_RETURN_CODE 77 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:windows;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
endif()

if(WIN32)
    add_executable(tMainWindowSnapLayout MainWindowSnapLayoutTest.cpp)
    target_link_libraries(tMainWindowSnapLayout PRIVATE janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
    add_test(NAME MainWindowSnapLayout COMMAND tMainWindowSnapLayout)
    set_tests_properties(MainWindowSnapLayout PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:windows;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
endif()

add_executable(tMainWindowDailyEditChain MainWindowDailyEditChainTest.cpp)
target_link_libraries(tMainWindowDailyEditChain PRIVATE janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Widgets Qt6::Test)
add_dependencies(tMainWindowDailyEditChain geometry annotation mosaic)
add_test(NAME MainWindowDailyEditChain COMMAND tMainWindowDailyEditChain)
set_tests_properties(MainWindowDailyEditChain PROPERTIES TIMEOUT 60 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;QT_FORCE_STDERR_LOGGING=set:1")

if(JANUS_HAS_TIFF)
    add_executable(tMainWindowPaging MainWindowPagingTest.cpp)
    target_link_libraries(tMainWindowPaging PRIVATE janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk TIFF::tiff Qt6::Widgets Qt6::Test)
    add_test(NAME MainWindowPaging COMMAND tMainWindowPaging)
    set_tests_properties(MainWindowPaging PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
endif()

if(JANUS_HAS_LIBARCHIVE)
    add_executable(tArchiveMainWindowE2E ArchiveMainWindowE2ETest.cpp)
    target_link_libraries(tArchiveMainWindowE2E PRIVATE janus::janus-ui janus::janus-core janus::janus-base janus::libarchive Qt6::Widgets Qt6::Test)
    add_test(NAME ArchiveMainWindowE2E COMMAND tArchiveMainWindowE2E)
    set_tests_properties(ArchiveMainWindowE2E PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/LibArchive/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
endif()

if(JANUS_HAS_LIBHEIF)
    add_executable(tHeifImageSource HeifImageSourceTest.cpp ${CMAKE_SOURCE_DIR}/core/src/HeifImageSource.cpp ${CMAKE_SOURCE_DIR}/core/src/HeifImageSource.h)
    target_include_directories(tHeifImageSource PRIVATE ${CMAKE_SOURCE_DIR}/core/src)
    target_compile_definitions(tHeifImageSource PRIVATE JANUS_TEST_FIXTURES="${CMAKE_SOURCE_DIR}/tests/fixtures/heif")
    target_link_libraries(tHeifImageSource PRIVATE janus::janus-core janus::janus-base janus::libheif Qt6::Test)
    add_test(NAME HeifImageSource COMMAND tHeifImageSource)
    set_tests_properties(HeifImageSource PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/libheif/bin")
endif()

if(JANUS_HAS_LIBJXL)
    add_executable(tJxlImageSource "$<$<CONFIG:Debug>:${CMAKE_CURRENT_SOURCE_DIR}/JxlImageSourceDebugUnavailableTest.cpp>" "$<$<NOT:$<CONFIG:Debug>>:${CMAKE_CURRENT_SOURCE_DIR}/JxlImageSourceTest.cpp>" "$<$<NOT:$<CONFIG:Debug>>:${CMAKE_SOURCE_DIR}/core/src/JxlImageSource.cpp>" ${CMAKE_SOURCE_DIR}/core/src/JxlImageSource.h)
    target_include_directories(tJxlImageSource PRIVATE ${CMAKE_SOURCE_DIR}/core/src)
    target_compile_definitions(tJxlImageSource PRIVATE JANUS_TEST_FIXTURES="${CMAKE_SOURCE_DIR}/tests/fixtures/jxl")
    target_link_libraries(tJxlImageSource PRIVATE janus::janus-core janus::janus-base "$<$<NOT:$<CONFIG:Debug>>:janus::libjxl>" Qt6::Test)
    add_test(NAME JxlImageSource COMMAND tJxlImageSource)
    set_tests_properties(JxlImageSource PROPERTIES SKIP_RETURN_CODE 77)
    set_tests_properties(JxlImageSource PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
endif()

if(JANUS_HAS_LIBRAW)
    add_executable(tRawImageSource RawImageSourceTest.cpp)
    target_link_libraries(tRawImageSource PRIVATE janus::janus-core janus::janus-base Qt6::Test)
    add_test(NAME RawImageSource COMMAND tRawImageSource)
    set_tests_properties(RawImageSource PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
endif()

add_executable(tTranslationManager TranslationManagerTest.cpp)
target_link_libraries(tTranslationManager PRIVATE janus::janus-base Qt6::Test)
add_test(NAME TranslationManager COMMAND tTranslationManager)

add_executable(tPerfTrace PerfTraceTest.cpp ${CMAKE_SOURCE_DIR}/base/src/PerfTraceExport.cpp)
target_include_directories(tPerfTrace PRIVATE ${CMAKE_SOURCE_DIR}/base/src)
target_link_libraries(tPerfTrace PRIVATE janus::janus-base Qt6::Core Qt6::Test)
add_test(NAME PerfTrace COMMAND tPerfTrace)
set_tests_properties(PerfTrace PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")

add_executable(tPerfBenchmark PerfBenchmarkTest.cpp BenchUtil.h ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/ColorAdjustEngine.cpp ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/ColorAdjustEngine.h ${CMAKE_SOURCE_DIR}/plugins/convert/src/ConvertEngine.cpp ${CMAKE_SOURCE_DIR}/plugins/convert/src/ConvertEngine.h ${CMAKE_SOURCE_DIR}/plugins/filters/src/Lut3D.cpp ${CMAKE_SOURCE_DIR}/plugins/filters/src/Lut3D.h ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicEngine.cpp ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicEngine.h)
target_include_directories(tPerfBenchmark PRIVATE ${CMAKE_SOURCE_DIR}/core/src ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src ${CMAKE_SOURCE_DIR}/plugins/convert/src ${CMAKE_SOURCE_DIR}/plugins/filters/src ${CMAKE_SOURCE_DIR}/plugins/mosaic/src)
target_link_libraries(tPerfBenchmark PRIVATE janus::janus-core janus::janus-base janus::imgkernel Qt6::Gui Qt6::Test)
if(WIN32)
    target_link_libraries(tPerfBenchmark PRIVATE Psapi)
endif()

add_executable(tGuiPerfBenchmark GuiPerfBenchmark.cpp)
target_include_directories(tGuiPerfBenchmark PRIVATE ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/src)
target_link_libraries(tGuiPerfBenchmark PRIVATE janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
if(WIN32)
    target_link_libraries(tGuiPerfBenchmark PRIVATE Psapi)
endif()

add_executable(tAiPerfBenchmark AiPerfBenchmark.cpp)
target_link_libraries(tAiPerfBenchmark PRIVATE janus::ai janus::janus-base Qt6::Gui)
add_dependencies(tAiPerfBenchmark JanusAiWorker)

if(JANUS_HAS_TIFF)
    add_executable(tTiffPerfBenchmark TiffPerfBenchmark.cpp)
    target_link_libraries(tTiffPerfBenchmark PRIVATE janus::janus-core janus::janus-base TIFF::tiff Qt6::Gui)
endif()

if(JANUS_BUILD_QT_PAINT_DIAGNOSTICS)
    if(NOT Qt6Widgets_VERSION VERSION_EQUAL "6.10.1")
        message(FATAL_ERROR "tGuiPerfQtDiagnostic private header probe requires Qt 6.10.1 (found ${Qt6Widgets_VERSION})")
    endif()
    add_executable(tGuiPerfQtDiagnostic GuiPerfBenchmark.cpp GuiWindowStackProbe.h)
    target_include_directories(tGuiPerfQtDiagnostic PRIVATE ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/src)
    target_compile_definitions(tGuiPerfQtDiagnostic PRIVATE JANUS_PERF_QT_PRIVATE_DIAGNOSTICS=1)
    target_link_libraries(tGuiPerfQtDiagnostic PRIVATE janus::janus-ui janus::janus-core janus::janus-base Qt6::WidgetsPrivate Qt6::Test)
    if(WIN32)
        target_link_libraries(tGuiPerfQtDiagnostic PRIVATE Psapi)
    endif()
endif()

if(JANUS_BUILD_QT_PAINT_DIAGNOSTICS)
    add_executable(tQtPaintProbeTest QtPaintProbeTest.cpp GuiWindowStackProbe.h ${_janus_compare_window_sources})
    target_include_directories(tQtPaintProbeTest PRIVATE ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include)
    target_compile_definitions(tQtPaintProbeTest PRIVATE JANUS_PERF_QT_PRIVATE_DIAGNOSTICS=1 JANUS_UI_API_STATIC_DEFINE)
    target_link_libraries(tQtPaintProbeTest PRIVATE janus::janus-core janus::janus-ui-kit janus::janus-base Qt6::WidgetsPrivate Qt6::Concurrent Qt6::Svg Qt6::Test)
    if(WIN32)
        target_link_libraries(tQtPaintProbeTest PRIVATE Psapi)
    endif()
    add_test(NAME QtPaintProbe COMMAND tQtPaintProbeTest)
    set_tests_properties(QtPaintProbe PROPERTIES TIMEOUT 60 ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
endif()

# ---- M3: Headless Multi-Process App Launcher E2E ----
add_executable(tAppLauncherE2E AppLauncherE2ETest.cpp)
target_compile_definitions(tAppLauncherE2E PRIVATE
    JANUS_APP_EXECUTABLE="$<TARGET_FILE:JanusPic>"
    JANUS_QT_PLUGIN_DIR="${JANUS_QT_ROOT}/plugins")
target_link_libraries(tAppLauncherE2E PRIVATE Qt6::Core Qt6::Gui Qt6::Test)
add_dependencies(tAppLauncherE2E JanusPic)
add_test(NAME AppLauncherE2E COMMAND tAppLauncherE2E)
set_tests_properties(AppLauncherE2E PROPERTIES TIMEOUT 120 RUN_SERIAL TRUE
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;QT_FORCE_STDERR_LOGGING=set:1")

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
