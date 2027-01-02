# Qt Test suites and standalone targets.
# Consolidated via SuiteRunner.h (--suite <Key>) to reduce MSBuild target count
# while keeping every test class isolated in its own process and preserving 100% of CTest names.

set(_janus_qt_bin_dir "")
set(_janus_qt_plugins_dir "")
if(DEFINED JANUS_QT_ROOT AND NOT JANUS_QT_ROOT STREQUAL "")
    set(_janus_qt_bin_dir "${JANUS_QT_ROOT}/bin")
    set(_janus_qt_plugins_dir "${JANUS_QT_ROOT}/plugins")
elseif(TARGET Qt6::qmake)
    get_target_property(_janus_qmake_exe Qt6::qmake IMPORTED_LOCATION)
    if(_janus_qmake_exe)
        execute_process(COMMAND "${_janus_qmake_exe}" -query QT_INSTALL_BINS
            OUTPUT_VARIABLE _janus_qt_bin_dir OUTPUT_STRIP_TRAILING_WHITESPACE)
        execute_process(COMMAND "${_janus_qmake_exe}" -query QT_INSTALL_PLUGINS
            OUTPUT_VARIABLE _janus_qt_plugins_dir OUTPUT_STRIP_TRAILING_WHITESPACE)
    endif()
endif()

set(_janus_win_fonts "")
if(WIN32)
    if(DEFINED ENV{WINDIR} AND NOT "$ENV{WINDIR}" STREQUAL "")
        file(TO_CMAKE_PATH "$ENV{WINDIR}/Fonts" _janus_win_fonts)
    else()
        set(_janus_win_fonts "C:/Windows/Fonts")
    endif()
endif()

set(_janus_libarchive_extra_paths "")
if(WIN32 AND JANUS_3RDPARTY_DIR)
    list(APPEND _janus_libarchive_extra_paths "${JANUS_3RDPARTY_DIR}/LibArchive/bin")
endif()

set(_janus_libheif_extra_paths "")
if(WIN32 AND JANUS_3RDPARTY_DIR)
    list(APPEND _janus_libheif_extra_paths "${JANUS_3RDPARTY_DIR}/libheif/bin")
endif()

function(janus_configure_test_env test_name)
    if(NOT TEST "${test_name}")
        return()
    endif()
    set(options OFFSCREEN WIN32_NATIVE_QPA MACOS_NATIVE_QPA NATIVE_RHI STDERR_LOGGING RUN_SERIAL)
    set(oneValueArgs TIMEOUT SKIP_RETURN_CODE)
    set(multiValueArgs LABELS EXTRA_PATH_DIRS)
    cmake_parse_arguments(_arg "${options}" "${oneValueArgs}" "${multiValueArgs}" ${ARGN})

    set(_env_mods)
    if(WIN32)
        if(_janus_qt_bin_dir)
            list(APPEND _env_mods "PATH=path_list_prepend:${_janus_qt_bin_dir}")
        endif()
        foreach(_dir IN LISTS _arg_EXTRA_PATH_DIRS)
            if(_dir)
                list(APPEND _env_mods "PATH=path_list_prepend:${_dir}")
            endif()
        endforeach()
        if(_janus_win_fonts)
            list(APPEND _env_mods "QT_QPA_FONTDIR=set:${_janus_win_fonts}")
        endif()
    elseif(APPLE)
        if(EXISTS "/System/Library/Fonts")
            list(APPEND _env_mods "QT_QPA_FONTDIR=set:/System/Library/Fonts")
        endif()
    else()
        if(EXISTS "/usr/share/fonts")
            list(APPEND _env_mods "QT_QPA_FONTDIR=set:/usr/share/fonts")
        endif()
    endif()

    if(_janus_qt_plugins_dir)
        list(APPEND _env_mods "QT_PLUGIN_PATH=set:${_janus_qt_plugins_dir}")
    endif()

    if(_arg_WIN32_NATIVE_QPA AND WIN32)
        list(APPEND _env_mods "QT_QPA_PLATFORM=set:windows")
    elseif(_arg_MACOS_NATIVE_QPA AND APPLE)
        list(APPEND _env_mods "QT_QPA_PLATFORM=set:cocoa")
    elseif(_arg_OFFSCREEN)
        list(APPEND _env_mods "QT_QPA_PLATFORM=set:offscreen")
    endif()

    if(_arg_NATIVE_RHI)
        list(APPEND _env_mods "JANUS_TEST_NATIVE_RHI=set:1" "QSG_RHI_PREFER_SOFTWARE_RENDERER=set:1")
    endif()

    list(APPEND _env_mods "QT_FORCE_STDERR_LOGGING=set:1")

    if(_env_mods)
        set_tests_properties(${test_name} PROPERTIES ENVIRONMENT_MODIFICATION "${_env_mods}")
    endif()
    if(DEFINED _arg_TIMEOUT)
        set_tests_properties(${test_name} PROPERTIES TIMEOUT ${_arg_TIMEOUT})
    endif()
    if(DEFINED _arg_SKIP_RETURN_CODE)
        set_tests_properties(${test_name} PROPERTIES SKIP_RETURN_CODE ${_arg_SKIP_RETURN_CODE})
    endif()
    if(_arg_RUN_SERIAL)
        set_tests_properties(${test_name} PROPERTIES RUN_SERIAL TRUE)
    endif()
    if(_arg_LABELS)
        set_tests_properties(${test_name} PROPERTIES LABELS "${_arg_LABELS}")
    endif()
endfunction()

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
    if(APPLE)
        set_target_properties(${target} PROPERTIES
            SUFFIX ".dylib"
            MACOSX_RPATH ON
            BUILD_RPATH "@loader_path;@executable_path;@executable_path/../Frameworks")
    endif()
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
janus_add_test_plugin(tPluginLazyCommand fixtures/plugins/LazyCommandPlugin.cpp)

set(_plugin_fixture_root "$<TARGET_FILE_DIR:tPluginSdkSuite>/plugin-manager-fixtures")
add_custom_target(tPluginManagerFixtures ALL
    COMMAND ${CMAKE_COMMAND} -E remove_directory "${_plugin_fixture_root}"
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
        "${_plugin_fixture_root}/lazy-root/com.janus.test-lazy"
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
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:tPluginLazyCommand>"
        "${_plugin_fixture_root}/lazy-root/com.janus.test-lazy/$<TARGET_FILE_NAME:tPluginLazyCommand>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/plugins/lazy-command-plugin.json.in"
        "${_plugin_fixture_root}/lazy-root/com.janus.test-lazy/plugin.json"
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
    tPluginActivateShutdownThrow
    tPluginLazyCommand)

if(NOT JANUS_HEADLESS_CORE_ONLY)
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
    ${CMAKE_SOURCE_DIR}/ui/src/UiShellBackend.h
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/UiShellRegistry.h
    ${CMAKE_SOURCE_DIR}/ui/src/UiShellRegistry.cpp
)
if(WIN32)
    list(APPEND _janus_compare_window_sources
        ${CMAKE_SOURCE_DIR}/ui/src/platform/win/PaintDiagnostics_win.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/win/UiShellBackend_win.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/win/WindowChromeBridge_win.cpp)
elseif(APPLE)
    list(APPEND _janus_compare_window_sources
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/PaintDiagnostics_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/UiShellBackend_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/MacWindowChrome.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/TrayHostAdapter_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/FileAssociation_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/HostShellService_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/ShareService_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/WallpaperService_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/AppUpdateService_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/PrinterStatusService_mac.mm)
elseif(JANUS_PLATFORM_HARMONY)
    list(APPEND _janus_compare_window_sources
        ${CMAKE_SOURCE_DIR}/ui/src/platform/harmony/PaintDiagnostics_harmony.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/harmony/UiShellBackend_harmony.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/harmony/UiShellStubs_harmony.cpp)
elseif(UNIX)
    list(APPEND _janus_compare_window_sources
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/PaintDiagnostics_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/UiShellBackend_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/FileAssociation_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/HostShellService_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/ShareService_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/WallpaperService_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/WindowChromeBridge_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/TrayHostAdapter_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/AppUpdateService_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/PrinterStatusService_linux.cpp)
endif()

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
janus_configure_test_env(ImageViewOrientation OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME ImageViewDeepColor COMMAND tImageViewSuite --suite ImageViewDeepColor)
janus_configure_test_env(ImageViewDeepColor OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME ImageViewTheme COMMAND tImageViewSuite --suite ImageViewTheme)
janus_configure_test_env(ImageViewTheme OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME ImageViewColorPicker COMMAND tImageViewSuite --suite ImageViewColorPicker)
janus_configure_test_env(ImageViewColorPicker OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME ImageViewAnimation COMMAND tImageViewSuite --suite ImageViewAnimation)
janus_configure_test_env(ImageViewAnimation OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME ImageViewApng COMMAND tImageViewSuite --suite ImageViewApng)
janus_configure_test_env(ImageViewApng OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME ImageViewCrop COMMAND tImageViewSuite --suite ImageViewCrop)
janus_configure_test_env(ImageViewCrop OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME ImageViewLock COMMAND tImageViewSuite --suite ImageViewLock)
janus_configure_test_env(ImageViewLock OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME ImageViewCompare COMMAND tImageViewSuite --suite ImageViewCompare)
janus_configure_test_env(ImageViewCompare OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME ImageViewMagnifier COMMAND tImageViewSuite --suite ImageViewMagnifier)
janus_configure_test_env(ImageViewMagnifier OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME ImageViewPyramid COMMAND tImageViewSuite --suite ImageViewPyramid)
janus_configure_test_env(ImageViewPyramid OFFSCREEN STDERR_LOGGING TIMEOUT 180 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)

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
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/UiShellRegistry.h
    ${CMAKE_SOURCE_DIR}/ui/src/UiShellBackend.h
    ${CMAKE_SOURCE_DIR}/ui/src/UiShellRegistry.cpp
)
if(WIN32)
    target_sources(tFileBrowserSuite PRIVATE
        ${CMAKE_SOURCE_DIR}/ui/src/platform/win/UiShellBackend_win.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/win/WindowChromeBridge_win.cpp)
elseif(APPLE)
    target_sources(tFileBrowserSuite PRIVATE
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/UiShellBackend_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/MacWindowChrome.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/TrayHostAdapter_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/FileAssociation_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/HostShellService_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/ShareService_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/WallpaperService_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/AppUpdateService_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/PrinterStatusService_mac.mm)
elseif(JANUS_PLATFORM_HARMONY)
    target_sources(tFileBrowserSuite PRIVATE
        ${CMAKE_SOURCE_DIR}/ui/src/platform/harmony/UiShellBackend_harmony.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/harmony/UiShellStubs_harmony.cpp)
elseif(UNIX)
    target_sources(tFileBrowserSuite PRIVATE
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/UiShellBackend_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/FileAssociation_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/HostShellService_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/ShareService_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/WallpaperService_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/WindowChromeBridge_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/TrayHostAdapter_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/AppUpdateService_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/PrinterStatusService_linux.cpp)
endif()
janus_add_suite_dispatch(tFileBrowserSuite ENTRIES FileBrowserWindowE2E ThumbnailGridView BrowseDetailsView BrowseModel BreadcrumbBar ArchiveModeBar ArchiveTreePanel FolderTreePanel FileInfoPanel XmpSidecar ThumbnailModel ThumbnailLoader)
target_include_directories(tFileBrowserSuite PRIVATE ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_BINARY_DIR}/ui/include)
target_compile_definitions(tFileBrowserSuite PRIVATE JANUS_UI_API_STATIC_DEFINE JANUS_TEST_FIXTURES="${CMAKE_SOURCE_DIR}/tests/fixtures")
target_link_libraries(tFileBrowserSuite PRIVATE janus::janus-core janus::janus-ui-kit janus::janus-base janus::janus-plugin-sdk Qt6::Widgets Qt6::Concurrent Qt6::Svg Qt6::Test Qt6::Gui)
if(WIN32)
    target_link_libraries(tFileBrowserSuite PRIVATE dwmapi user32)
elseif(APPLE)
    find_library(JANUS_CUPS_LIBRARY cups REQUIRED)
    target_link_libraries(tFileBrowserSuite PRIVATE
        "-framework AppKit" "-framework Cocoa" "-framework CoreServices"
        "-framework ApplicationServices" "-framework Security" "${JANUS_CUPS_LIBRARY}")
elseif(UNIX AND NOT JANUS_PLATFORM_HARMONY)
    find_library(JANUS_CUPS_LIBRARY cups REQUIRED)
    target_link_libraries(tFileBrowserSuite PRIVATE "${JANUS_CUPS_LIBRARY}")
    find_package(Qt6 ${_janus_qt_min_version} QUIET COMPONENTS DBus)
    if(TARGET Qt6::DBus)
        target_link_libraries(tFileBrowserSuite PRIVATE Qt6::DBus)
        target_compile_definitions(tFileBrowserSuite PRIVATE JANUS_HAS_QT_DBUS=1)
    endif()
endif()
if(JANUS_HAS_LIBARCHIVE)
    target_compile_definitions(tFileBrowserSuite PRIVATE JANUS_TEST_HAS_LIBARCHIVE=1)
    target_link_libraries(tFileBrowserSuite PRIVATE janus::libarchive)
endif()
add_test(NAME ThumbnailLoader COMMAND tFileBrowserSuite --suite ThumbnailLoader)
janus_configure_test_env(ThumbnailLoader OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME ThumbnailModel COMMAND tFileBrowserSuite --suite ThumbnailModel)
janus_configure_test_env(ThumbnailModel OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME ThumbnailGridView COMMAND tFileBrowserSuite --suite ThumbnailGridView)
janus_configure_test_env(ThumbnailGridView OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME BrowseDetailsView COMMAND tFileBrowserSuite --suite BrowseDetailsView)
janus_configure_test_env(BrowseDetailsView OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME FileBrowserWindowE2E COMMAND tFileBrowserSuite --suite FileBrowserWindowE2E)
janus_configure_test_env(FileBrowserWindowE2E OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> ${_janus_libarchive_extra_paths} LABELS QtWidgetsHost)
add_test(NAME BrowseModel COMMAND tFileBrowserSuite --suite BrowseModel)
janus_configure_test_env(BrowseModel OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> ${_janus_libarchive_extra_paths} LABELS QtWidgetsHost)
add_test(NAME BreadcrumbBar COMMAND tFileBrowserSuite --suite BreadcrumbBar)
janus_configure_test_env(BreadcrumbBar OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME ArchiveModeBar COMMAND tFileBrowserSuite --suite ArchiveModeBar)
janus_configure_test_env(ArchiveModeBar OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME ArchiveTreePanel COMMAND tFileBrowserSuite --suite ArchiveTreePanel)
janus_configure_test_env(ArchiveTreePanel OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME FolderTreePanel COMMAND tFileBrowserSuite --suite FolderTreePanel)
janus_configure_test_env(FolderTreePanel OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME FileInfoPanel COMMAND tFileBrowserSuite --suite FileInfoPanel)
janus_configure_test_env(FileInfoPanel OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME XmpSidecar COMMAND tFileBrowserSuite --suite XmpSidecar)
janus_configure_test_env(XmpSidecar OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> $<TARGET_FILE_DIR:janus-base> LABELS QtWidgetsHost)

# ---- tVideoThumbSuite (2 suites) ----
add_executable(tVideoThumbSuite
    VideoThumbQueueTest.cpp
    VideoThumbnailerTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/VideoThumbQueue.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/VideoThumbQueue.h
)
janus_add_suite_dispatch(tVideoThumbSuite ENTRIES VideoThumbQueue VideoThumbnailer)
target_include_directories(tVideoThumbSuite PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_compile_definitions(tVideoThumbSuite PRIVATE JANUS_UI_API_STATIC_DEFINE JANUS_TEST_FIXTURES="${CMAKE_SOURCE_DIR}/tests/fixtures/video")
target_link_libraries(tVideoThumbSuite PRIVATE janus::janus-core Qt6::Gui Qt6::Test)
if(WIN32)
    target_link_libraries(tVideoThumbSuite PRIVATE shell32 ole32 gdi32 propsys)
endif()
add_test(NAME VideoThumbQueue COMMAND tVideoThumbSuite --suite VideoThumbQueue)
janus_configure_test_env(VideoThumbQueue OFFSCREEN LABELS CoreEngine)
add_test(NAME VideoThumbnailer COMMAND tVideoThumbSuite --suite VideoThumbnailer)
janus_configure_test_env(VideoThumbnailer OFFSCREEN LABELS CoreEngine)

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
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/UiShellRegistry.h
    ${CMAKE_SOURCE_DIR}/ui/src/UiShellBackend.h
    ${CMAKE_SOURCE_DIR}/ui/src/UiShellRegistry.cpp
)
if(WIN32)
    target_sources(tUiChromeWidgets PRIVATE
        ${CMAKE_SOURCE_DIR}/ui/src/platform/win/UiShellBackend_win.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/win/TrayHostAdapter_win.cpp)
elseif(APPLE)
    target_sources(tUiChromeWidgets PRIVATE
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/UiShellBackend_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/MacWindowChrome.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/TrayHostAdapter_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/FileAssociation_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/HostShellService_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/ShareService_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/WallpaperService_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/AppUpdateService_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/PrinterStatusService_mac.mm)
elseif(JANUS_PLATFORM_HARMONY)
    target_sources(tUiChromeWidgets PRIVATE
        ${CMAKE_SOURCE_DIR}/ui/src/platform/harmony/UiShellBackend_harmony.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/harmony/UiShellStubs_harmony.cpp)
elseif(UNIX)
    target_sources(tUiChromeWidgets PRIVATE
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/UiShellBackend_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/FileAssociation_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/HostShellService_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/ShareService_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/WallpaperService_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/WindowChromeBridge_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/TrayHostAdapter_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/AppUpdateService_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/PrinterStatusService_linux.cpp)
endif()
janus_add_suite_dispatch(tUiChromeWidgets ENTRIES WindowControls DockToggleHandle IconRepository FloatToolbar FullScreenBar TrayFlyoutPanel TrayController TrayLifecycleCoordinator BrandBadge BrandIcons ThumbSizeSelector JanusSlider SegmentedControl CompareBar JanusStatusBar StateView CommandPalette TitleBarHitTest AerialOverlay MagnifierPanel ImageHistogram DailyToolbarLayout GestureRecognizer GestureMap GestureOverlay NavigationHistory PluginHubModel PluginMarketWidget InfoManagerModel ViewerTabModel EditHistory TaskCard EditHistoryPanel CanvasBanner CanvasToast NavEdgeArrow PagePill PlaybackBar ViewerTabBar PluginStatusPill)
target_include_directories(tUiChromeWidgets PRIVATE ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include ${CMAKE_SOURCE_DIR}/plugin-sdk/include ${CMAKE_SOURCE_DIR}/core/include)
target_compile_definitions(tUiChromeWidgets PRIVATE JANUS_UI_API_STATIC_DEFINE JANUS_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries(tUiChromeWidgets PRIVATE Qt6::Widgets Qt6::Svg Qt6::Test janus::janus-core janus::janus-ui-kit janus::janus-base Qt6::Gui Qt6::Core janus::janus-plugin-sdk Qt6::Concurrent)
if(WIN32)
    target_link_libraries(tUiChromeWidgets PRIVATE user32)
elseif(APPLE)
    find_library(JANUS_CUPS_LIBRARY cups REQUIRED)
    target_link_libraries(tUiChromeWidgets PRIVATE
        "-framework Cocoa" "-framework AppKit" "-framework CoreServices"
        "-framework ApplicationServices" "-framework Security" "${JANUS_CUPS_LIBRARY}")
elseif(UNIX AND NOT JANUS_PLATFORM_HARMONY)
    find_library(JANUS_CUPS_LIBRARY cups REQUIRED)
    target_link_libraries(tUiChromeWidgets PRIVATE "${JANUS_CUPS_LIBRARY}")
    find_package(Qt6 ${_janus_qt_min_version} QUIET COMPONENTS DBus)
    if(TARGET Qt6::DBus)
        target_link_libraries(tUiChromeWidgets PRIVATE Qt6::DBus)
        target_compile_definitions(tUiChromeWidgets PRIVATE JANUS_HAS_QT_DBUS=1)
    endif()
endif()
add_test(NAME ImageHistogram COMMAND tUiChromeWidgets --suite ImageHistogram)
janus_configure_test_env(ImageHistogram OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME EditHistory COMMAND tUiChromeWidgets --suite EditHistory)
janus_configure_test_env(EditHistory OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME TitleBarHitTest COMMAND tUiChromeWidgets --suite TitleBarHitTest)
janus_configure_test_env(TitleBarHitTest OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME NavigationHistory COMMAND tUiChromeWidgets --suite NavigationHistory)
janus_configure_test_env(NavigationHistory OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME AerialOverlay COMMAND tUiChromeWidgets --suite AerialOverlay)
janus_configure_test_env(AerialOverlay OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME MagnifierPanel COMMAND tUiChromeWidgets --suite MagnifierPanel)
janus_configure_test_env(MagnifierPanel OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME DailyToolbarLayout COMMAND tUiChromeWidgets --suite DailyToolbarLayout -o -,txt)
janus_configure_test_env(DailyToolbarLayout OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME CommandPalette COMMAND tUiChromeWidgets --suite CommandPalette)
janus_configure_test_env(CommandPalette OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME StateView COMMAND tUiChromeWidgets --suite StateView)
janus_configure_test_env(StateView OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME WindowControls COMMAND tUiChromeWidgets --suite WindowControls)
janus_configure_test_env(WindowControls OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME DockToggleHandle COMMAND tUiChromeWidgets --suite DockToggleHandle)
janus_configure_test_env(DockToggleHandle OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME IconRepository COMMAND tUiChromeWidgets --suite IconRepository)
janus_configure_test_env(IconRepository OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME FloatToolbar COMMAND tUiChromeWidgets --suite FloatToolbar)
janus_configure_test_env(FloatToolbar OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME FullScreenBar COMMAND tUiChromeWidgets --suite FullScreenBar)
janus_configure_test_env(FullScreenBar OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME TrayFlyoutPanel COMMAND tUiChromeWidgets --suite TrayFlyoutPanel)
janus_configure_test_env(TrayFlyoutPanel OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME GestureRecognizer COMMAND tUiChromeWidgets --suite GestureRecognizer)
janus_configure_test_env(GestureRecognizer OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME GestureMap COMMAND tUiChromeWidgets --suite GestureMap)
janus_configure_test_env(GestureMap OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME GestureOverlay COMMAND tUiChromeWidgets --suite GestureOverlay)
janus_configure_test_env(GestureOverlay OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME TrayLifecycleCoordinator COMMAND tUiChromeWidgets --suite TrayLifecycleCoordinator)
janus_configure_test_env(TrayLifecycleCoordinator OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME TrayController COMMAND tUiChromeWidgets --suite TrayController)
janus_configure_test_env(TrayController OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME BrandBadge COMMAND tUiChromeWidgets --suite BrandBadge)
janus_configure_test_env(BrandBadge OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME ThumbSizeSelector COMMAND tUiChromeWidgets --suite ThumbSizeSelector)
janus_configure_test_env(ThumbSizeSelector OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME JanusSlider COMMAND tUiChromeWidgets --suite JanusSlider)
janus_configure_test_env(JanusSlider OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME SegmentedControl COMMAND tUiChromeWidgets --suite SegmentedControl)
janus_configure_test_env(SegmentedControl OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME CompareBar COMMAND tUiChromeWidgets --suite CompareBar)
janus_configure_test_env(CompareBar OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME BrandIcons COMMAND tUiChromeWidgets --suite BrandIcons)
janus_configure_test_env(BrandIcons OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME JanusStatusBar COMMAND tUiChromeWidgets --suite JanusStatusBar)
janus_configure_test_env(JanusStatusBar OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME InfoManagerModel COMMAND tUiChromeWidgets --suite InfoManagerModel)
janus_configure_test_env(InfoManagerModel OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME PluginHubModel COMMAND tUiChromeWidgets --suite PluginHubModel)
janus_configure_test_env(PluginHubModel OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME PluginMarketWidget COMMAND tUiChromeWidgets --suite PluginMarketWidget)
janus_configure_test_env(PluginMarketWidget OFFSCREEN STDERR_LOGGING TIMEOUT 120 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME ViewerTabModel COMMAND tUiChromeWidgets --suite ViewerTabModel)
janus_configure_test_env(ViewerTabModel OFFSCREEN STDERR_LOGGING TIMEOUT 60 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME TaskCard COMMAND tUiChromeWidgets --suite TaskCard)
janus_configure_test_env(TaskCard OFFSCREEN STDERR_LOGGING TIMEOUT 60 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME EditHistoryPanel COMMAND tUiChromeWidgets --suite EditHistoryPanel)
janus_configure_test_env(EditHistoryPanel OFFSCREEN STDERR_LOGGING TIMEOUT 60 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME CanvasBanner COMMAND tUiChromeWidgets --suite CanvasBanner)
janus_configure_test_env(CanvasBanner OFFSCREEN STDERR_LOGGING TIMEOUT 60 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME CanvasToast COMMAND tUiChromeWidgets --suite CanvasToast)
janus_configure_test_env(CanvasToast OFFSCREEN STDERR_LOGGING TIMEOUT 60 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME NavEdgeArrow COMMAND tUiChromeWidgets --suite NavEdgeArrow)
janus_configure_test_env(NavEdgeArrow OFFSCREEN STDERR_LOGGING TIMEOUT 60 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME PagePill COMMAND tUiChromeWidgets --suite PagePill)
janus_configure_test_env(PagePill OFFSCREEN STDERR_LOGGING TIMEOUT 60 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME PlaybackBar COMMAND tUiChromeWidgets --suite PlaybackBar)
janus_configure_test_env(PlaybackBar OFFSCREEN STDERR_LOGGING TIMEOUT 60 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME ViewerTabBar COMMAND tUiChromeWidgets --suite ViewerTabBar)
janus_configure_test_env(ViewerTabBar OFFSCREEN STDERR_LOGGING TIMEOUT 60 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME PluginStatusPill COMMAND tUiChromeWidgets --suite PluginStatusPill)
janus_configure_test_env(PluginStatusPill OFFSCREEN STDERR_LOGGING TIMEOUT 60 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)

# ---- tUiDialogs (17 suites) ----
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
    RawDevelopDialogTest.cpp
    TestDng.h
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
    ${CMAKE_SOURCE_DIR}/ui/src/UmaImageAllocator.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/UmaImageAllocator.h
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
    ${CMAKE_SOURCE_DIR}/ui/src/RawDevelopDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/RawDevelopDialog.h
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/UiShellRegistry.h
    ${CMAKE_SOURCE_DIR}/ui/src/UiShellBackend.h
    ${CMAKE_SOURCE_DIR}/ui/src/UiShellRegistry.cpp
)
if(WIN32)
    target_sources(tUiDialogs PRIVATE
        ${CMAKE_SOURCE_DIR}/ui/src/platform/win/UiShellBackend_win.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/win/PaintDiagnostics_win.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/win/FileAssociation_win.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/win/HostShellService_win.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/win/PrinterStatusService_win.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/win/AppUpdateService_win.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/win/D3d11UmaProbe_win.cpp)
elseif(APPLE)
    target_sources(tUiDialogs PRIVATE
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/UiShellBackend_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/PaintDiagnostics_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/MacWindowChrome.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/TrayHostAdapter_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/FileAssociation_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/HostShellService_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/ShareService_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/WallpaperService_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/AppUpdateService_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/PrinterStatusService_mac.mm)
elseif(JANUS_PLATFORM_HARMONY)
    target_sources(tUiDialogs PRIVATE
        ${CMAKE_SOURCE_DIR}/ui/src/platform/harmony/UiShellBackend_harmony.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/harmony/PaintDiagnostics_harmony.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/harmony/UiShellStubs_harmony.cpp)
elseif(UNIX)
    target_sources(tUiDialogs PRIVATE
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/UiShellBackend_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/PaintDiagnostics_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/FileAssociation_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/HostShellService_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/ShareService_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/WallpaperService_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/WindowChromeBridge_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/TrayHostAdapter_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/AppUpdateService_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/PrinterStatusService_linux.cpp)
endif()
janus_add_suite_dispatch(tUiDialogs ENTRIES ConfirmDialog AboutDialog FileOpDialogs OpenUrlDialog PrintPreviewDialog DiagnosticsDialog DailyToolbarLayoutDialog GestureRecordDialog SettingsDialog InfoManagerDialog CompareWindow SlideshowWindow DualPageWindow PluginHubWindow BookInfoCard UpdateDialog RawDevelopDialog)
target_include_directories(tUiDialogs PRIVATE ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_BINARY_DIR}/ui/include ${CMAKE_SOURCE_DIR}/plugin-sdk/include ${CMAKE_SOURCE_DIR}/base/include)
target_compile_definitions(tUiDialogs PRIVATE JANUS_UI_API_STATIC_DEFINE JANUS_UPDATE_PUBLISHER="JanusPic")
if(JANUS_HAS_LIBRAW)
    target_compile_definitions(tUiDialogs PRIVATE JANUS_TEST_HAS_LIBRAW=1)
endif()
target_link_libraries(tUiDialogs PRIVATE janus::janus-core janus::janus-ui-kit janus::janus-base Qt6::Widgets Qt6::Svg Qt6::Test Qt6::Concurrent Qt6::Network Qt6::PrintSupport janus::janus-plugin-sdk)
if(APPLE)
    find_library(JANUS_CUPS_LIBRARY cups REQUIRED)
    target_link_libraries(tUiDialogs PRIVATE
        "-framework Cocoa" "-framework AppKit" "-framework CoreServices"
        "-framework ApplicationServices" "-framework Security" "${JANUS_CUPS_LIBRARY}")
elseif(UNIX AND NOT JANUS_PLATFORM_HARMONY)
    find_library(JANUS_CUPS_LIBRARY cups REQUIRED)
    target_link_libraries(tUiDialogs PRIVATE "${JANUS_CUPS_LIBRARY}")
    find_package(Qt6 ${_janus_qt_min_version} QUIET COMPONENTS DBus)
    if(TARGET Qt6::DBus)
        target_link_libraries(tUiDialogs PRIVATE Qt6::DBus)
        target_compile_definitions(tUiDialogs PRIVATE JANUS_HAS_QT_DBUS=1)
    endif()
endif()
if(JANUS_ENABLE_QRHI_WIDGET)
    target_compile_definitions(tUiDialogs PRIVATE JANUS_ENABLE_QRHI_WIDGET=1)
    target_link_libraries(tUiDialogs PRIVATE Qt6::GuiPrivate)
endif()
if(JANUS_ENABLE_MULTIMEDIA)
    target_compile_definitions(tUiDialogs PRIVATE JANUS_ENABLE_MULTIMEDIA=1)
    target_link_libraries(tUiDialogs PRIVATE Qt6::Multimedia)
endif()
if(WIN32)
    target_link_libraries(tUiDialogs PRIVATE ole32 shell32 shlwapi wintrust crypt32 version winspool user32)
endif()
add_test(NAME PrintPreviewDialog COMMAND tUiDialogs --suite PrintPreviewDialog)
janus_configure_test_env(PrintPreviewDialog OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME OpenUrlDialog COMMAND tUiDialogs --suite OpenUrlDialog)
janus_configure_test_env(OpenUrlDialog OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME DiagnosticsDialog COMMAND tUiDialogs --suite DiagnosticsDialog -o -,txt)
janus_configure_test_env(DiagnosticsDialog OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME DailyToolbarLayoutDialog COMMAND tUiDialogs --suite DailyToolbarLayoutDialog -o -,txt)
janus_configure_test_env(DailyToolbarLayoutDialog OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME SettingsDialog COMMAND tUiDialogs --suite SettingsDialog)
janus_configure_test_env(SettingsDialog OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME GestureRecordDialog COMMAND tUiDialogs --suite GestureRecordDialog)
janus_configure_test_env(GestureRecordDialog OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME AboutDialog COMMAND tUiDialogs --suite AboutDialog)
janus_configure_test_env(AboutDialog OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME ConfirmDialog COMMAND tUiDialogs --suite ConfirmDialog)
janus_configure_test_env(ConfirmDialog OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME FileOpDialogs COMMAND tUiDialogs --suite FileOpDialogs)
janus_configure_test_env(FileOpDialogs OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME SlideshowWindow COMMAND tUiDialogs --suite SlideshowWindow)
janus_configure_test_env(SlideshowWindow OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME InfoManagerDialog COMMAND tUiDialogs --suite InfoManagerDialog)
janus_configure_test_env(InfoManagerDialog OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME CompareWindow COMMAND tUiDialogs --suite CompareWindow)
janus_configure_test_env(CompareWindow OFFSCREEN STDERR_LOGGING EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME DualPageWindow COMMAND tUiDialogs --suite DualPageWindow)
janus_configure_test_env(DualPageWindow OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME PluginHubWindow COMMAND tUiDialogs --suite PluginHubWindow)
janus_configure_test_env(PluginHubWindow OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME BookInfoCard COMMAND tUiDialogs --suite BookInfoCard)
janus_configure_test_env(BookInfoCard OFFSCREEN STDERR_LOGGING TIMEOUT 60 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME UpdateDialog COMMAND tUiDialogs --suite UpdateDialog)
janus_configure_test_env(UpdateDialog OFFSCREEN STDERR_LOGGING TIMEOUT 60 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME RawDevelopDialog COMMAND tUiDialogs --suite RawDevelopDialog)
janus_configure_test_env(RawDevelopDialog OFFSCREEN LABELS QtWidgetsHost)

# ---- tUiControllersSuite (22 suites) ----
set(_janus_ui_controller_sources
    AnimationProbeTest.cpp
    FrameSequencePlayerTest.cpp
    PyramidRendererTest.cpp
    SlideshowControllerTest.cpp
    SlideshowImageLoaderTest.cpp
    SlideshowMusicTest.cpp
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
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/UiShellRegistry.h
    ${CMAKE_SOURCE_DIR}/ui/src/UiShellBackend.h
    ${CMAKE_SOURCE_DIR}/ui/src/UiShellRegistry.cpp
)
if(WIN32)
    list(APPEND _janus_ui_controller_sources
        ${CMAKE_SOURCE_DIR}/ui/src/platform/win/UiShellBackend_win.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/win/FileAssociation_win.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/win/WallpaperService_win.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/win/AppUpdateService_win.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/win/ShareService_win.cpp)
elseif(APPLE)
    list(APPEND _janus_ui_controller_sources
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/UiShellBackend_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/MacWindowChrome.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/TrayHostAdapter_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/FileAssociation_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/HostShellService_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/ShareService_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/WallpaperService_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/AppUpdateService_mac.mm
        ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/PrinterStatusService_mac.mm)
elseif(JANUS_PLATFORM_HARMONY)
    list(APPEND _janus_ui_controller_sources
        ${CMAKE_SOURCE_DIR}/ui/src/platform/harmony/UiShellBackend_harmony.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/harmony/UiShellStubs_harmony.cpp)
elseif(UNIX)
    list(APPEND _janus_ui_controller_sources
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/UiShellBackend_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/FileAssociation_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/HostShellService_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/ShareService_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/WallpaperService_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/WindowChromeBridge_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/TrayHostAdapter_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/AppUpdateService_linux.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/platform/linux/PrinterStatusService_linux.cpp)
endif()
set(_janus_ui_controller_entries
    AnimationProbe FrameSequencePlayer PyramidRenderer SlideshowController SlideshowImageLoader SlideshowMusic CompareController CullStore CullActions DualPageController SimilaritySort WallpaperSetter PrintLayout PrintOptionsStore UpdateChecker UpdateInstaller UrlImageFetcher FileAssociation ClipboardFileCache WindowsShareController GuiPerfNaturalNavigation
)
if(JANUS_ENABLE_MULTIMEDIA)
    list(APPEND _janus_ui_controller_sources SlideshowMusicRuntimeTest.cpp)
    list(APPEND _janus_ui_controller_entries SlideshowMusicRuntime)
endif()
add_executable(tUiControllersSuite ${_janus_ui_controller_sources})
janus_add_suite_dispatch(tUiControllersSuite ENTRIES ${_janus_ui_controller_entries})
target_include_directories(tUiControllersSuite PRIVATE ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_SOURCE_DIR}/base/include)
target_compile_definitions(tUiControllersSuite PRIVATE JANUS_UI_API_STATIC_DEFINE JANUS_UPDATE_PUBLISHER="JanusPic")
target_link_libraries(tUiControllersSuite PRIVATE janus::janus-core Qt6::Gui Qt6::Test Qt6::Widgets janus::janus-base Qt6::Concurrent Qt6::Core Qt6::Network)
if(APPLE)
    find_library(JANUS_CUPS_LIBRARY cups REQUIRED)
    target_link_libraries(tUiControllersSuite PRIVATE
        "-framework Cocoa" "-framework AppKit" "-framework CoreServices"
        "-framework ApplicationServices" "-framework Security" "${JANUS_CUPS_LIBRARY}")
elseif(UNIX AND NOT JANUS_PLATFORM_HARMONY)
    find_library(JANUS_CUPS_LIBRARY cups REQUIRED)
    target_link_libraries(tUiControllersSuite PRIVATE "${JANUS_CUPS_LIBRARY}")
    find_package(Qt6 ${_janus_qt_min_version} QUIET COMPONENTS DBus)
    if(TARGET Qt6::DBus)
        target_link_libraries(tUiControllersSuite PRIVATE Qt6::DBus)
        target_compile_definitions(tUiControllersSuite PRIVATE JANUS_HAS_QT_DBUS=1)
    endif()
endif()
if(JANUS_ENABLE_MULTIMEDIA)
    target_compile_definitions(tUiControllersSuite PRIVATE JANUS_ENABLE_MULTIMEDIA=1)
    target_link_libraries(tUiControllersSuite PRIVATE Qt6::Multimedia)
endif()
if(WIN32)
    target_link_libraries(tUiControllersSuite PRIVATE user32 wintrust crypt32 version ole32 shell32 shlwapi windowsapp)
endif()
add_test(NAME PrintLayout COMMAND tUiControllersSuite --suite PrintLayout)
janus_configure_test_env(PrintLayout OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME PrintOptionsStore COMMAND tUiControllersSuite --suite PrintOptionsStore)
janus_configure_test_env(PrintOptionsStore OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-base> LABELS QtWidgetsHost)
add_test(NAME WallpaperSetter COMMAND tUiControllersSuite --suite WallpaperSetter)
janus_configure_test_env(WallpaperSetter OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME SimilaritySort COMMAND tUiControllersSuite --suite SimilaritySort)
janus_configure_test_env(SimilaritySort OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME UpdateChecker COMMAND tUiControllersSuite --suite UpdateChecker)
janus_configure_test_env(UpdateChecker OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME UpdateInstaller COMMAND tUiControllersSuite --suite UpdateInstaller)
janus_configure_test_env(UpdateInstaller OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME UrlImageFetcher COMMAND tUiControllersSuite --suite UrlImageFetcher)
janus_configure_test_env(UrlImageFetcher OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME FileAssociation COMMAND tUiControllersSuite --suite FileAssociation)
janus_configure_test_env(FileAssociation OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME AnimationProbe COMMAND tUiControllersSuite --suite AnimationProbe)
janus_configure_test_env(AnimationProbe OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME FrameSequencePlayer COMMAND tUiControllersSuite --suite FrameSequencePlayer)
janus_configure_test_env(FrameSequencePlayer OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME GuiPerfNaturalNavigation COMMAND tUiControllersSuite --suite GuiPerfNaturalNavigation)
janus_configure_test_env(GuiPerfNaturalNavigation OFFSCREEN STDERR_LOGGING TIMEOUT 60 LABELS QtWidgetsHost)
add_test(NAME ClipboardFileCache COMMAND tUiControllersSuite --suite ClipboardFileCache)
janus_configure_test_env(ClipboardFileCache OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME WindowsShareController COMMAND tUiControllersSuite --suite WindowsShareController)
janus_configure_test_env(WindowsShareController OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME SlideshowController COMMAND tUiControllersSuite --suite SlideshowController)
janus_configure_test_env(SlideshowController OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME CompareController COMMAND tUiControllersSuite --suite CompareController)
janus_configure_test_env(CompareController OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME CullStore COMMAND tUiControllersSuite --suite CullStore)
janus_configure_test_env(CullStore OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME CullActions COMMAND tUiControllersSuite --suite CullActions)
janus_configure_test_env(CullActions OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME DualPageController COMMAND tUiControllersSuite --suite DualPageController)
janus_configure_test_env(DualPageController OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME SlideshowImageLoader COMMAND tUiControllersSuite --suite SlideshowImageLoader)
janus_configure_test_env(SlideshowImageLoader OFFSCREEN STDERR_LOGGING TIMEOUT 120 LABELS QtWidgetsHost)
add_test(NAME SlideshowMusic COMMAND tUiControllersSuite --suite SlideshowMusic)
janus_configure_test_env(SlideshowMusic OFFSCREEN STDERR_LOGGING TIMEOUT 120 LABELS QtWidgetsHost)
if(JANUS_ENABLE_MULTIMEDIA)
    add_test(NAME SlideshowMusicRuntime COMMAND tUiControllersSuite --suite SlideshowMusicRuntime)
    janus_configure_test_env(SlideshowMusicRuntime OFFSCREEN STDERR_LOGGING TIMEOUT 120 LABELS QtWidgetsHost)
endif()
add_test(NAME PyramidRenderer COMMAND tUiControllersSuite --suite PyramidRenderer)
janus_configure_test_env(PyramidRenderer OFFSCREEN STDERR_LOGGING TIMEOUT 180 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
endif()

# ---- tGeometryEngineSuite (3 suites) ----
add_executable(tGeometryEngineSuite
    GeometryEngineTest.cpp
    CropRotateModelTest.cpp
    TurboJpegTransformTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/GeometryEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/GeometryEngine.h
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/CropRotateModel.cpp
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/CropRotateModel.h
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/TurboJpegTransform.cpp
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/TurboJpegTransform.h
)
janus_add_suite_dispatch(tGeometryEngineSuite ENTRIES GeometryEngine CropRotateModel TurboJpegTransform)
target_include_directories(tGeometryEngineSuite PRIVATE ${CMAKE_SOURCE_DIR}/plugins/geometry/src)
target_link_libraries(tGeometryEngineSuite PRIVATE janus::imgkernel janus::janus-core janus::janus-base Qt6::Gui Qt6::Test janus::janus-plugin-sdk)
if(JANUS_HAS_TURBOJPEG)
    target_compile_definitions(tGeometryEngineSuite PRIVATE JANUS_HAS_TURBOJPEG=1)
    target_link_libraries(tGeometryEngineSuite PRIVATE janus::turbojpeg)
endif()
if(JANUS_HAS_JPEGTRAN)
    target_compile_definitions(tGeometryEngineSuite PRIVATE JANUS_HAS_JPEGTRAN=1)
    if(JANUS_JPEGTRAN_EXECUTABLE)
        target_compile_definitions(tGeometryEngineSuite PRIVATE
            JANUS_JPEGTRAN_EXECUTABLE="${JANUS_JPEGTRAN_EXECUTABLE}")
    endif()
endif()
add_test(NAME GeometryEngine COMMAND tGeometryEngineSuite --suite GeometryEngine)
janus_configure_test_env(GeometryEngine OFFSCREEN LABELS CoreEngine)
add_test(NAME CropRotateModel COMMAND tGeometryEngineSuite --suite CropRotateModel)
janus_configure_test_env(CropRotateModel OFFSCREEN LABELS CoreEngine)
add_test(NAME TurboJpegTransform COMMAND tGeometryEngineSuite --suite TurboJpegTransform)
janus_configure_test_env(TurboJpegTransform OFFSCREEN LABELS CoreEngine)

if(NOT JANUS_HEADLESS_CORE_ONLY AND NOT JANUS_PLUGINS_HEADLESS)
# ---- tGeometryPluginUiTests (2 suites) ----
add_executable(tGeometryPluginUiTests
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
janus_add_suite_dispatch(tGeometryPluginUiTests ENTRIES CropRotateDialog GeometryPluginUi)
target_include_directories(tGeometryPluginUiTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/geometry/src)
target_link_libraries(tGeometryPluginUiTests PRIVATE janus::imgkernel janus::janus-core janus::janus-base Qt6::Gui Qt6::Test janus::janus-ui Qt6::Widgets janus::janus-plugin-sdk)
if(JANUS_HAS_JPEGTRAN)
    target_compile_definitions(tGeometryPluginUiTests PRIVATE JANUS_HAS_JPEGTRAN=1)
    if(JANUS_JPEGTRAN_EXECUTABLE)
        target_compile_definitions(tGeometryPluginUiTests PRIVATE
            JANUS_JPEGTRAN_EXECUTABLE="${JANUS_JPEGTRAN_EXECUTABLE}")
    endif()
endif()
add_dependencies(tGeometryPluginUiTests geometry)
add_test(NAME CropRotateDialog COMMAND tGeometryPluginUiTests --suite CropRotateDialog)
janus_configure_test_env(CropRotateDialog OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME GeometryPluginUi COMMAND tGeometryPluginUiTests --suite GeometryPluginUi)
janus_configure_test_env(GeometryPluginUi OFFSCREEN LABELS QtWidgetsHost)
endif()

if(JANUS_ENABLE_GPL_PLUGINS)
# ---- tResizeEngineSuite (2 suites) ----
add_executable(tResizeEngineSuite
    ResizeEngineTest.cpp
    ResizeExportArtifactTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/resize/src/ResizeEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/resize/src/ResizeEngine.h
    ${CMAKE_SOURCE_DIR}/plugins/resize/src/EncodedArtifact.cpp
    ${CMAKE_SOURCE_DIR}/plugins/resize/src/EncodedArtifact.h
    ${CMAKE_SOURCE_DIR}/plugins/resize/src/ResizeExportWorker.cpp
    ${CMAKE_SOURCE_DIR}/plugins/resize/src/ResizeExportWorker.h
)
janus_add_suite_dispatch(tResizeEngineSuite ENTRIES ResizeEngine ResizeExportArtifact)
target_include_directories(tResizeEngineSuite PRIVATE ${CMAKE_SOURCE_DIR}/plugins/resize/src)
target_link_libraries(tResizeEngineSuite PRIVATE janus::imgkernel janus::janus-core janus::janus-base Qt6::Gui Qt6::Test Qt6::Concurrent janus::janus-plugin-sdk)
add_test(NAME ResizeEngine COMMAND tResizeEngineSuite --suite ResizeEngine)
janus_configure_test_env(ResizeEngine OFFSCREEN LABELS CoreEngine)
add_test(NAME ResizeExportArtifact COMMAND tResizeEngineSuite --suite ResizeExportArtifact)
janus_configure_test_env(ResizeExportArtifact OFFSCREEN LABELS CoreEngine)

if(NOT JANUS_HEADLESS_CORE_ONLY AND NOT JANUS_PLUGINS_HEADLESS)
# ---- tResizePluginUiTests (1 suite) ----
add_executable(tResizePluginUiTests
    ResizePluginUiTest.cpp
)
janus_add_suite_dispatch(tResizePluginUiTests ENTRIES ResizePluginUi)
target_include_directories(tResizePluginUiTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/resize/src)
target_link_libraries(tResizePluginUiTests PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test janus::janus-ui janus::janus-plugin-sdk Qt6::Widgets)
add_dependencies(tResizePluginUiTests resize)
add_test(NAME ResizePluginUi COMMAND tResizePluginUiTests --suite ResizePluginUi)
janus_configure_test_env(ResizePluginUi OFFSCREEN LABELS QtWidgetsHost)
endif()
endif()

# ---- tFiltersEngineSuite (2 suites) ----
add_executable(tFiltersEngineSuite
    FilterLooksTest.cpp
    Lut3DTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/filters/src/FilterPresets.cpp
    ${CMAKE_SOURCE_DIR}/plugins/filters/src/FilterPresets.h
    ${CMAKE_SOURCE_DIR}/plugins/filters/src/Lut3D.cpp
    ${CMAKE_SOURCE_DIR}/plugins/filters/src/Lut3D.h
)
janus_add_suite_dispatch(tFiltersEngineSuite ENTRIES FilterLooks Lut3D)
target_include_directories(tFiltersEngineSuite PRIVATE ${CMAKE_SOURCE_DIR}/plugins/filters/src)
target_link_libraries(tFiltersEngineSuite PRIVATE Qt6::Gui Qt6::Test janus::janus-core janus::janus-base janus::janus-plugin-sdk)
add_test(NAME FilterLooks COMMAND tFiltersEngineSuite --suite FilterLooks)
janus_configure_test_env(FilterLooks OFFSCREEN LABELS CoreEngine)
add_test(NAME Lut3D COMMAND tFiltersEngineSuite --suite Lut3D)
janus_configure_test_env(Lut3D OFFSCREEN LABELS CoreEngine)

if(NOT JANUS_HEADLESS_CORE_ONLY AND NOT JANUS_PLUGINS_HEADLESS)
# ---- tFiltersPluginUiTests (2 suites) ----
add_executable(tFiltersPluginUiTests
    FilterDialogTest.cpp
    FiltersPluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/filters/src/FilterPresets.cpp
    ${CMAKE_SOURCE_DIR}/plugins/filters/src/FilterPresets.h
    ${CMAKE_SOURCE_DIR}/plugins/filters/src/FilterDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/filters/src/FilterDialog.h
    ${CMAKE_SOURCE_DIR}/plugins/filters/src/Lut3D.cpp
    ${CMAKE_SOURCE_DIR}/plugins/filters/src/Lut3D.h
)
janus_add_suite_dispatch(tFiltersPluginUiTests ENTRIES FilterDialog FiltersPluginUi)
target_include_directories(tFiltersPluginUiTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/filters/src)
target_link_libraries(tFiltersPluginUiTests PRIVATE Qt6::Gui Qt6::Test janus::janus-ui janus::janus-core Qt6::Widgets janus::janus-base janus::janus-plugin-sdk)
add_dependencies(tFiltersPluginUiTests filters)
add_test(NAME FiltersPluginUi COMMAND tFiltersPluginUiTests --suite FiltersPluginUi)
janus_configure_test_env(FiltersPluginUi OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME FilterDialog COMMAND tFiltersPluginUiTests --suite FilterDialog)
janus_configure_test_env(FilterDialog OFFSCREEN LABELS QtWidgetsHost)
endif()

# ---- tColorAdjustEngineSuite (3 suites) ----
add_executable(tColorAdjustEngineSuite
    ColorAdjustEngineTest.cpp
    HistogramTest.cpp
    DeepPipelineE2ETest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/ColorAdjustEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/ColorAdjustEngine.h
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/Histogram.cpp
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/Histogram.h
)
janus_add_suite_dispatch(tColorAdjustEngineSuite ENTRIES ColorAdjustEngine Histogram DeepPipelineE2E)
target_include_directories(tColorAdjustEngineSuite PRIVATE ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src)
target_link_libraries(tColorAdjustEngineSuite PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test janus::janus-plugin-sdk)
add_test(NAME Histogram COMMAND tColorAdjustEngineSuite --suite Histogram)
janus_configure_test_env(Histogram OFFSCREEN LABELS CoreEngine)
add_test(NAME ColorAdjustEngine COMMAND tColorAdjustEngineSuite --suite ColorAdjustEngine)
janus_configure_test_env(ColorAdjustEngine OFFSCREEN LABELS CoreEngine)
add_test(NAME DeepPipelineE2E COMMAND tColorAdjustEngineSuite --suite DeepPipelineE2E)
janus_configure_test_env(DeepPipelineE2E OFFSCREEN LABELS CoreEngine)

if(NOT JANUS_HEADLESS_CORE_ONLY AND NOT JANUS_PLUGINS_HEADLESS)
# ---- tColorAdjustPluginUiTests (3 suites) ----
add_executable(tColorAdjustPluginUiTests
    ColorAdjustDialogTest.cpp
    HistogramWidgetTest.cpp
    ColorAdjustPluginUiTest.cpp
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
janus_add_suite_dispatch(tColorAdjustPluginUiTests ENTRIES ColorAdjustDialog HistogramWidget ColorAdjustPluginUi)
target_include_directories(tColorAdjustPluginUiTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src)
target_link_libraries(tColorAdjustPluginUiTests PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test janus::janus-ui Qt6::Widgets janus::janus-plugin-sdk)
add_dependencies(tColorAdjustPluginUiTests color-adjust)
add_test(NAME ColorAdjustPluginUi COMMAND tColorAdjustPluginUiTests --suite ColorAdjustPluginUi)
janus_configure_test_env(ColorAdjustPluginUi OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME HistogramWidget COMMAND tColorAdjustPluginUiTests --suite HistogramWidget)
janus_configure_test_env(HistogramWidget OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME ColorAdjustDialog COMMAND tColorAdjustPluginUiTests --suite ColorAdjustDialog)
janus_configure_test_env(ColorAdjustDialog OFFSCREEN LABELS QtWidgetsHost)
endif()

# ---- tWatermarkEngineSuite (1 suite) ----
add_executable(tWatermarkEngineSuite
    WatermarkEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/watermark/src/WatermarkEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/watermark/src/WatermarkEngine.h
)
janus_add_suite_dispatch(tWatermarkEngineSuite ENTRIES WatermarkEngine)
target_include_directories(tWatermarkEngineSuite PRIVATE ${CMAKE_SOURCE_DIR}/plugins/watermark/src)
target_link_libraries(tWatermarkEngineSuite PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test janus::janus-plugin-sdk)
add_test(NAME WatermarkEngine COMMAND tWatermarkEngineSuite --suite WatermarkEngine)
janus_configure_test_env(WatermarkEngine OFFSCREEN LABELS CoreEngine)

if(NOT JANUS_HEADLESS_CORE_ONLY AND NOT JANUS_PLUGINS_HEADLESS)
# ---- tWatermarkPluginUiTests (2 suites) ----
add_executable(tWatermarkPluginUiTests
    WatermarkDialogTest.cpp
    WatermarkPluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/watermark/src/WatermarkEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/watermark/src/WatermarkEngine.h
    ${CMAKE_SOURCE_DIR}/plugins/watermark/src/WatermarkDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/watermark/src/WatermarkDialog.h
)
janus_add_suite_dispatch(tWatermarkPluginUiTests ENTRIES WatermarkDialog WatermarkPluginUi)
target_include_directories(tWatermarkPluginUiTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/watermark/src)
target_link_libraries(tWatermarkPluginUiTests PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test janus::janus-ui Qt6::Widgets janus::janus-plugin-sdk)
add_dependencies(tWatermarkPluginUiTests watermark)
add_test(NAME WatermarkPluginUi COMMAND tWatermarkPluginUiTests --suite WatermarkPluginUi)
janus_configure_test_env(WatermarkPluginUi OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME WatermarkDialog COMMAND tWatermarkPluginUiTests --suite WatermarkDialog)
janus_configure_test_env(WatermarkDialog OFFSCREEN LABELS QtWidgetsHost)
endif()

# ---- tMosaicEngineSuite (2 suites) ----
add_executable(tMosaicEngineSuite
    MosaicEngineTest.cpp
    MosaicModelTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicEngine.h
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicModel.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicModel.h
)
janus_add_suite_dispatch(tMosaicEngineSuite ENTRIES MosaicEngine MosaicModel)
target_include_directories(tMosaicEngineSuite PRIVATE ${CMAKE_SOURCE_DIR}/plugins/mosaic/src)
target_link_libraries(tMosaicEngineSuite PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test janus::janus-plugin-sdk)
add_test(NAME MosaicEngine COMMAND tMosaicEngineSuite --suite MosaicEngine)
janus_configure_test_env(MosaicEngine OFFSCREEN LABELS CoreEngine)
add_test(NAME MosaicModel COMMAND tMosaicEngineSuite --suite MosaicModel)
janus_configure_test_env(MosaicModel OFFSCREEN LABELS CoreEngine)

if(NOT JANUS_HEADLESS_CORE_ONLY AND NOT JANUS_PLUGINS_HEADLESS)
# ---- tMosaicPluginUiTests (2 suites) ----
add_executable(tMosaicPluginUiTests
    MosaicDialogTest.cpp
    MosaicPluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicEngine.h
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicModel.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicModel.h
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicDialog.h
)
janus_add_suite_dispatch(tMosaicPluginUiTests ENTRIES MosaicDialog MosaicPluginUi)
target_include_directories(tMosaicPluginUiTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/mosaic/src ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include)
target_link_libraries(tMosaicPluginUiTests PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test Qt6::Widgets Qt6::Svg janus::janus-ui janus::janus-plugin-sdk)
add_dependencies(tMosaicPluginUiTests mosaic)
add_test(NAME MosaicPluginUi COMMAND tMosaicPluginUiTests --suite MosaicPluginUi)
janus_configure_test_env(MosaicPluginUi OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME MosaicDialog COMMAND tMosaicPluginUiTests --suite MosaicDialog)
janus_configure_test_env(MosaicDialog OFFSCREEN LABELS QtWidgetsHost)
endif()

# ---- tAnnotationEngineSuite (1 suite) ----
add_executable(tAnnotationEngineSuite
    AnnotationDocTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/annotation/src/AnnotationDoc.cpp
    ${CMAKE_SOURCE_DIR}/plugins/annotation/src/AnnotationDoc.h
)
janus_add_suite_dispatch(tAnnotationEngineSuite ENTRIES AnnotationDoc)
target_include_directories(tAnnotationEngineSuite PRIVATE ${CMAKE_SOURCE_DIR}/plugins/annotation/src)
target_link_libraries(tAnnotationEngineSuite PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test janus::janus-plugin-sdk)
add_test(NAME AnnotationDoc COMMAND tAnnotationEngineSuite --suite AnnotationDoc)
janus_configure_test_env(AnnotationDoc OFFSCREEN LABELS CoreEngine)

if(NOT JANUS_HEADLESS_CORE_ONLY AND NOT JANUS_PLUGINS_HEADLESS)
# ---- tAnnotationPluginUiTests (3 suites) ----
add_executable(tAnnotationPluginUiTests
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
janus_add_suite_dispatch(tAnnotationPluginUiTests ENTRIES AnnotationCanvas AnnotationDialog AnnotationPluginUi)
target_include_directories(tAnnotationPluginUiTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/annotation/src ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include)
target_link_libraries(tAnnotationPluginUiTests PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test Qt6::Widgets Qt6::Svg janus::janus-ui janus::janus-ui-kit janus::janus-plugin-sdk)
add_dependencies(tAnnotationPluginUiTests annotation)
add_test(NAME AnnotationPluginUi COMMAND tAnnotationPluginUiTests --suite AnnotationPluginUi)
janus_configure_test_env(AnnotationPluginUi OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME AnnotationDialog COMMAND tAnnotationPluginUiTests --suite AnnotationDialog)
janus_configure_test_env(AnnotationDialog OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME AnnotationCanvas COMMAND tAnnotationPluginUiTests --suite AnnotationCanvas)
janus_configure_test_env(AnnotationCanvas OFFSCREEN LABELS QtWidgetsHost)
endif()

# ---- tFrameEngineSuite (1 suite) ----
add_executable(tFrameEngineSuite
    FrameEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/frame/src/FrameEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/frame/src/FrameEngine.h
)
janus_add_suite_dispatch(tFrameEngineSuite ENTRIES FrameEngine)
target_include_directories(tFrameEngineSuite PRIVATE ${CMAKE_SOURCE_DIR}/plugins/frame/src)
target_link_libraries(tFrameEngineSuite PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test janus::janus-plugin-sdk)
add_test(NAME FrameEngine COMMAND tFrameEngineSuite --suite FrameEngine)
janus_configure_test_env(FrameEngine OFFSCREEN LABELS CoreEngine)

if(NOT JANUS_HEADLESS_CORE_ONLY AND NOT JANUS_PLUGINS_HEADLESS)
# ---- tFramePluginUiTests (1 suite) ----
add_executable(tFramePluginUiTests
    FramePluginUiTest.cpp
)
janus_add_suite_dispatch(tFramePluginUiTests ENTRIES FramePluginUi)
target_include_directories(tFramePluginUiTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/frame/src)
target_link_libraries(tFramePluginUiTests PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test janus::janus-ui janus::janus-plugin-sdk Qt6::Widgets)
add_dependencies(tFramePluginUiTests frame)
add_test(NAME FramePluginUi COMMAND tFramePluginUiTests --suite FramePluginUi)
janus_configure_test_env(FramePluginUi OFFSCREEN LABELS QtWidgetsHost)
endif()

# ---- tAutoEnhanceEngineSuite (1 suite) ----
add_executable(tAutoEnhanceEngineSuite
    AutoEnhanceEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/auto-enhance/src/AutoEnhanceEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/auto-enhance/src/AutoEnhanceEngine.h
)
janus_add_suite_dispatch(tAutoEnhanceEngineSuite ENTRIES AutoEnhanceEngine)
target_include_directories(tAutoEnhanceEngineSuite PRIVATE ${CMAKE_SOURCE_DIR}/plugins/auto-enhance/src)
target_link_libraries(tAutoEnhanceEngineSuite PRIVATE janus::imgkernel Qt6::Gui Qt6::Test janus::janus-core janus::janus-base janus::janus-plugin-sdk)
add_test(NAME AutoEnhanceEngine COMMAND tAutoEnhanceEngineSuite --suite AutoEnhanceEngine)
janus_configure_test_env(AutoEnhanceEngine OFFSCREEN LABELS CoreEngine)

if(NOT JANUS_HEADLESS_CORE_ONLY AND NOT JANUS_PLUGINS_HEADLESS)
# ---- tAutoEnhancePluginUiTests (1 suite) ----
add_executable(tAutoEnhancePluginUiTests
    AutoEnhancePluginUiTest.cpp
)
janus_add_suite_dispatch(tAutoEnhancePluginUiTests ENTRIES AutoEnhancePluginUi)
target_include_directories(tAutoEnhancePluginUiTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/auto-enhance/src)
target_link_libraries(tAutoEnhancePluginUiTests PRIVATE Qt6::Gui Qt6::Test janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Widgets)
add_dependencies(tAutoEnhancePluginUiTests auto-enhance)
add_test(NAME AutoEnhancePluginUi COMMAND tAutoEnhancePluginUiTests --suite AutoEnhancePluginUi)
janus_configure_test_env(AutoEnhancePluginUi OFFSCREEN LABELS QtWidgetsHost)
endif()

# ---- tRedEyeEngineSuite (1 suite) ----
add_executable(tRedEyeEngineSuite
    RedEyeEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/redeye/src/RedEyeEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/redeye/src/RedEyeEngine.h
)
janus_add_suite_dispatch(tRedEyeEngineSuite ENTRIES RedEyeEngine)
target_include_directories(tRedEyeEngineSuite PRIVATE ${CMAKE_SOURCE_DIR}/plugins/redeye/src)
target_link_libraries(tRedEyeEngineSuite PRIVATE Qt6::Gui Qt6::Test janus::janus-core janus::janus-base janus::janus-plugin-sdk)
add_test(NAME RedEyeEngine COMMAND tRedEyeEngineSuite --suite RedEyeEngine)
janus_configure_test_env(RedEyeEngine OFFSCREEN LABELS CoreEngine)

if(NOT JANUS_HEADLESS_CORE_ONLY AND NOT JANUS_PLUGINS_HEADLESS)
# ---- tRedEyePluginUiTests (1 suite) ----
add_executable(tRedEyePluginUiTests
    RedEyePluginUiTest.cpp
)
janus_add_suite_dispatch(tRedEyePluginUiTests ENTRIES RedEyePluginUi)
target_include_directories(tRedEyePluginUiTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/redeye/src)
target_link_libraries(tRedEyePluginUiTests PRIVATE Qt6::Gui Qt6::Test janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Widgets)
add_dependencies(tRedEyePluginUiTests redeye)
add_test(NAME RedEyePluginUi COMMAND tRedEyePluginUiTests --suite RedEyePluginUi)
janus_configure_test_env(RedEyePluginUi OFFSCREEN LABELS QtWidgetsHost)
endif()

# ---- tMagnifierEngineSuite (1 suite) ----
add_executable(tMagnifierEngineSuite
    MagnifierEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/magnifier/src/MagnifierEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/magnifier/src/MagnifierEngine.h
)
janus_add_suite_dispatch(tMagnifierEngineSuite ENTRIES MagnifierEngine)
target_include_directories(tMagnifierEngineSuite PRIVATE ${CMAKE_SOURCE_DIR}/plugins/magnifier/src)
target_link_libraries(tMagnifierEngineSuite PRIVATE Qt6::Gui Qt6::Test janus::janus-core janus::janus-base janus::janus-plugin-sdk)
add_test(NAME MagnifierEngine COMMAND tMagnifierEngineSuite --suite MagnifierEngine)
janus_configure_test_env(MagnifierEngine OFFSCREEN LABELS CoreEngine)

if(NOT JANUS_HEADLESS_CORE_ONLY AND NOT JANUS_PLUGINS_HEADLESS)
# ---- tMagnifierPluginUiTests (2 suites) ----
add_executable(tMagnifierPluginUiTests
    MagnifierWidgetTest.cpp
    MagnifierPluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/magnifier/src/MagnifierEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/magnifier/src/MagnifierEngine.h
    ${CMAKE_SOURCE_DIR}/plugins/magnifier/src/MagnifierWidget.cpp
    ${CMAKE_SOURCE_DIR}/plugins/magnifier/src/MagnifierWidget.h
)
janus_add_suite_dispatch(tMagnifierPluginUiTests ENTRIES MagnifierWidget MagnifierPluginUi)
target_include_directories(tMagnifierPluginUiTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/magnifier/src)
target_link_libraries(tMagnifierPluginUiTests PRIVATE Qt6::Gui Qt6::Test Qt6::Widgets janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk)
add_dependencies(tMagnifierPluginUiTests magnifier)
add_test(NAME MagnifierWidget COMMAND tMagnifierPluginUiTests --suite MagnifierWidget)
janus_configure_test_env(MagnifierWidget OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME MagnifierPluginUi COMMAND tMagnifierPluginUiTests --suite MagnifierPluginUi)
janus_configure_test_env(MagnifierPluginUi OFFSCREEN LABELS QtWidgetsHost)
endif()

# ---- tLensEngineSuite (1 suite) ----
add_executable(tLensEngineSuite
    LensCorrectionTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/lens-correction/src/LensDatabase.cpp
    ${CMAKE_SOURCE_DIR}/plugins/lens-correction/src/LensCorrection.cpp
)
janus_add_suite_dispatch(tLensEngineSuite ENTRIES LensCorrection)
target_include_directories(tLensEngineSuite PRIVATE ${CMAKE_SOURCE_DIR}/plugins/lens-correction/src)
target_compile_definitions(tLensEngineSuite PRIVATE JANUS_LENSFUN_DIR="${CMAKE_SOURCE_DIR}/plugins/lens-correction/data/lensfun")
target_link_libraries(tLensEngineSuite PRIVATE Qt6::Gui Qt6::Concurrent Qt6::Test janus::janus-core janus::janus-base janus::janus-plugin-sdk)
qt_add_resources(tLensEngineSuite "test_lensfun_db" PREFIX "/lensfun"
    BASE "${CMAKE_SOURCE_DIR}/plugins/lens-correction/data/lensfun"
    FILES ${_test_lensfun_xml})
add_test(NAME LensCorrection COMMAND tLensEngineSuite --suite LensCorrection)
janus_configure_test_env(LensCorrection OFFSCREEN LABELS CoreEngine)

if(NOT JANUS_HEADLESS_CORE_ONLY AND NOT JANUS_PLUGINS_HEADLESS)
# ---- tLensPluginUiTests (2 suites) ----
add_executable(tLensPluginUiTests
    LensDialogTest.cpp
    LensPluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/lens-correction/src/LensDatabase.cpp
    ${CMAKE_SOURCE_DIR}/plugins/lens-correction/src/LensCorrection.cpp
    ${CMAKE_SOURCE_DIR}/plugins/lens-correction/src/LensOperation.cpp
    ${CMAKE_SOURCE_DIR}/plugins/lens-correction/src/LensDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/lens-correction/src/LensDialog.h
)
janus_add_suite_dispatch(tLensPluginUiTests ENTRIES LensDialog LensPluginUi)
target_include_directories(tLensPluginUiTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/lens-correction/src)
target_compile_definitions(tLensPluginUiTests PRIVATE JANUS_LENSFUN_DIR="${CMAKE_SOURCE_DIR}/plugins/lens-correction/data/lensfun")
target_link_libraries(tLensPluginUiTests PRIVATE Qt6::Gui Qt6::Concurrent Qt6::Test janus::janus-ui Qt6::Widgets janus::janus-core janus::janus-base janus::janus-plugin-sdk)
add_dependencies(tLensPluginUiTests lens-correction)
qt_add_resources(tLensPluginUiTests "test_lensfun_db_ui" PREFIX "/lensfun"
    BASE "${CMAKE_SOURCE_DIR}/plugins/lens-correction/data/lensfun"
    FILES ${_test_lensfun_xml})
add_test(NAME LensDialog COMMAND tLensPluginUiTests --suite LensDialog)
janus_configure_test_env(LensDialog OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME LensPluginUi COMMAND tLensPluginUiTests --suite LensPluginUi)
janus_configure_test_env(LensPluginUi OFFSCREEN LABELS QtWidgetsHost)
endif()

# ---- tConvertEngineSuite (1 suite) ----
add_executable(tConvertEngineSuite
    ConvertEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/convert/src/ConvertEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/convert/src/ConvertEngine.h
)
janus_add_suite_dispatch(tConvertEngineSuite ENTRIES ConvertEngine)
target_include_directories(tConvertEngineSuite PRIVATE ${CMAKE_SOURCE_DIR}/plugins/convert/src)
target_link_libraries(tConvertEngineSuite PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test janus::janus-plugin-sdk)
add_test(NAME ConvertEngine COMMAND tConvertEngineSuite --suite ConvertEngine)
janus_configure_test_env(ConvertEngine OFFSCREEN LABELS CoreEngine)

if(NOT JANUS_HEADLESS_CORE_ONLY AND NOT JANUS_PLUGINS_HEADLESS)
# ---- tConvertPluginUiTests (1 suite) ----
add_executable(tConvertPluginUiTests
    ConvertPluginUiTest.cpp
)
janus_add_suite_dispatch(tConvertPluginUiTests ENTRIES ConvertPluginUi)
target_include_directories(tConvertPluginUiTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/convert/src)
target_link_libraries(tConvertPluginUiTests PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test janus::janus-ui janus::janus-plugin-sdk Qt6::Widgets)
add_dependencies(tConvertPluginUiTests convert)
add_test(NAME ConvertPluginUi COMMAND tConvertPluginUiTests --suite ConvertPluginUi)
janus_configure_test_env(ConvertPluginUi OFFSCREEN TIMEOUT 900 LABELS QtWidgetsHost)
endif()

# ---- tBatchEngineSuite (1 suite) ----
add_executable(tBatchEngineSuite
    BatchEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/batch/src/BatchEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/batch/src/BatchEngine.h
)
janus_add_suite_dispatch(tBatchEngineSuite ENTRIES BatchEngine)
target_include_directories(tBatchEngineSuite PRIVATE ${CMAKE_SOURCE_DIR}/plugins/batch/src ${CMAKE_SOURCE_DIR}/plugin-sdk/include)
target_link_libraries(tBatchEngineSuite PRIVATE janus::janus-core Qt6::Gui Qt6::Test janus::janus-base janus::janus-plugin-sdk)
add_test(NAME BatchEngine COMMAND tBatchEngineSuite --suite BatchEngine)
janus_configure_test_env(BatchEngine OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS CoreEngine)

if(NOT JANUS_HEADLESS_CORE_ONLY AND NOT JANUS_PLUGINS_HEADLESS)
# ---- tBatchPluginUiTests (1 suite) ----
add_executable(tBatchPluginUiTests
    BatchPluginUiTest.cpp
)
janus_add_suite_dispatch(tBatchPluginUiTests ENTRIES BatchPluginUi)
target_include_directories(tBatchPluginUiTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/batch/src ${CMAKE_SOURCE_DIR}/plugin-sdk/include)
target_link_libraries(tBatchPluginUiTests PRIVATE janus::janus-core Qt6::Gui Qt6::Test janus::janus-ui janus::janus-base janus::janus-plugin-sdk Qt6::Widgets)
if(JANUS_ENABLE_GPL_PLUGINS)
    add_dependencies(tBatchPluginUiTests batch resize filters watermark frame auto-enhance)
else()
    add_dependencies(tBatchPluginUiTests batch filters watermark frame auto-enhance)
endif()
add_test(NAME BatchPluginUi COMMAND tBatchPluginUiTests --suite BatchPluginUi)
janus_configure_test_env(BatchPluginUi OFFSCREEN LABELS QtWidgetsHost)
endif()

# ---- tPaletteEngineSuite (1 suite) ----
add_executable(tPaletteEngineSuite
    PaletteEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/palette/src/PaletteEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/palette/src/PaletteEngine.h
)
janus_add_suite_dispatch(tPaletteEngineSuite ENTRIES PaletteEngine)
target_include_directories(tPaletteEngineSuite PRIVATE ${CMAKE_SOURCE_DIR}/plugins/palette/src)
target_link_libraries(tPaletteEngineSuite PRIVATE janus::imgkernel Qt6::Gui Qt6::Test janus::janus-core janus::janus-base janus::janus-plugin-sdk)
add_test(NAME PaletteEngine COMMAND tPaletteEngineSuite --suite PaletteEngine)
janus_configure_test_env(PaletteEngine OFFSCREEN LABELS CoreEngine)

if(NOT JANUS_HEADLESS_CORE_ONLY AND NOT JANUS_PLUGINS_HEADLESS)
# ---- tPalettePluginUiTests (1 suite) ----
add_executable(tPalettePluginUiTests
    PalettePluginUiTest.cpp
)
janus_add_suite_dispatch(tPalettePluginUiTests ENTRIES PalettePluginUi)
target_include_directories(tPalettePluginUiTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/palette/src)
target_link_libraries(tPalettePluginUiTests PRIVATE Qt6::Gui Qt6::Test janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Widgets)
add_dependencies(tPalettePluginUiTests palette)
add_test(NAME PalettePluginUi COMMAND tPalettePluginUiTests --suite PalettePluginUi)
janus_configure_test_env(PalettePluginUi OFFSCREEN LABELS QtWidgetsHost)
endif()

# ---- tImageToPdfEngineSuite (1 suite) ----
add_executable(tImageToPdfEngineSuite
    PdfBuilderTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/image-to-pdf/src/PdfBuilder.cpp
    ${CMAKE_SOURCE_DIR}/plugins/image-to-pdf/src/PdfBuilder.h
)
janus_add_suite_dispatch(tImageToPdfEngineSuite ENTRIES PdfBuilder)
target_include_directories(tImageToPdfEngineSuite PRIVATE ${CMAKE_SOURCE_DIR}/plugins/image-to-pdf/src)
target_link_libraries(tImageToPdfEngineSuite PRIVATE Qt6::Gui Qt6::Test janus::janus-core janus::janus-base janus::janus-plugin-sdk)
add_test(NAME PdfBuilder COMMAND tImageToPdfEngineSuite --suite PdfBuilder)
janus_configure_test_env(PdfBuilder OFFSCREEN LABELS CoreEngine)

if(NOT JANUS_HEADLESS_CORE_ONLY AND NOT JANUS_PLUGINS_HEADLESS)
# ---- tImageToPdfPluginUiTests (2 suites) ----
add_executable(tImageToPdfPluginUiTests
    ImageToPdfDialogTest.cpp
    ImageToPdfPluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/image-to-pdf/src/PdfBuilder.cpp
    ${CMAKE_SOURCE_DIR}/plugins/image-to-pdf/src/PdfBuilder.h
    ${CMAKE_SOURCE_DIR}/plugins/image-to-pdf/src/ImageToPdfDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/image-to-pdf/src/ImageToPdfDialog.h
)
janus_add_suite_dispatch(tImageToPdfPluginUiTests ENTRIES ImageToPdfDialog ImageToPdfPluginUi)
target_include_directories(tImageToPdfPluginUiTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/image-to-pdf/src)
target_link_libraries(tImageToPdfPluginUiTests PRIVATE Qt6::Gui Qt6::Test janus::janus-ui janus::janus-core Qt6::Widgets Qt6::Concurrent janus::janus-base janus::janus-plugin-sdk)
add_dependencies(tImageToPdfPluginUiTests image-to-pdf)
add_test(NAME ImageToPdfDialog COMMAND tImageToPdfPluginUiTests --suite ImageToPdfDialog)
janus_configure_test_env(ImageToPdfDialog OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME ImageToPdfPluginUi COMMAND tImageToPdfPluginUiTests --suite ImageToPdfPluginUi)
janus_configure_test_env(ImageToPdfPluginUi OFFSCREEN LABELS QtWidgetsHost)
endif()

# ---- tLongImageSplitEngineSuite (1 suite) ----
add_executable(tLongImageSplitEngineSuite
    SliceEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/long-image-split/src/SliceEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/long-image-split/src/SliceEngine.h
)
janus_add_suite_dispatch(tLongImageSplitEngineSuite ENTRIES SliceEngine)
target_include_directories(tLongImageSplitEngineSuite PRIVATE ${CMAKE_SOURCE_DIR}/plugins/long-image-split/src)
target_link_libraries(tLongImageSplitEngineSuite PRIVATE Qt6::Gui Qt6::Test janus::janus-core janus::janus-base janus::janus-plugin-sdk)
add_test(NAME SliceEngine COMMAND tLongImageSplitEngineSuite --suite SliceEngine)
janus_configure_test_env(SliceEngine OFFSCREEN LABELS CoreEngine)

if(NOT JANUS_HEADLESS_CORE_ONLY AND NOT JANUS_PLUGINS_HEADLESS)
# ---- tLongImageSplitPluginUiTests (2 suites) ----
add_executable(tLongImageSplitPluginUiTests
    LongImageSplitDialogTest.cpp
    LongImageSplitPluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/long-image-split/src/SliceEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/long-image-split/src/SliceEngine.h
    ${CMAKE_SOURCE_DIR}/plugins/long-image-split/src/LongImageSplitDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/long-image-split/src/LongImageSplitDialog.h
)
janus_add_suite_dispatch(tLongImageSplitPluginUiTests ENTRIES LongImageSplitDialog LongImageSplitPluginUi)
target_include_directories(tLongImageSplitPluginUiTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/long-image-split/src)
target_link_libraries(tLongImageSplitPluginUiTests PRIVATE Qt6::Gui Qt6::Test janus::janus-ui janus::janus-core Qt6::Widgets janus::janus-base janus::janus-plugin-sdk)
add_dependencies(tLongImageSplitPluginUiTests long-image-split)
add_test(NAME LongImageSplitDialog COMMAND tLongImageSplitPluginUiTests --suite LongImageSplitDialog)
janus_configure_test_env(LongImageSplitDialog OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME LongImageSplitPluginUi COMMAND tLongImageSplitPluginUiTests --suite LongImageSplitPluginUi)
janus_configure_test_env(LongImageSplitPluginUi OFFSCREEN LABELS QtWidgetsHost)
endif()

# ---- tCollageEngineSuite (1 suite) ----
add_executable(tCollageEngineSuite
    CollageEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/collage/src/CollageEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/collage/src/CollageEngine.h
)
janus_add_suite_dispatch(tCollageEngineSuite ENTRIES CollageEngine)
target_include_directories(tCollageEngineSuite PRIVATE ${CMAKE_SOURCE_DIR}/plugins/collage/src)
target_link_libraries(tCollageEngineSuite PRIVATE Qt6::Gui Qt6::Test janus::janus-core janus::janus-base janus::janus-plugin-sdk)
add_test(NAME CollageEngine COMMAND tCollageEngineSuite --suite CollageEngine)
janus_configure_test_env(CollageEngine OFFSCREEN LABELS CoreEngine)

if(NOT JANUS_HEADLESS_CORE_ONLY AND NOT JANUS_PLUGINS_HEADLESS)
# ---- tCollagePluginUiTests (2 suites) ----
add_executable(tCollagePluginUiTests
    CollageDialogTest.cpp
    CollagePluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/collage/src/CollageEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/collage/src/CollageEngine.h
    ${CMAKE_SOURCE_DIR}/plugins/collage/src/CollageDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/collage/src/CollageDialog.h
)
janus_add_suite_dispatch(tCollagePluginUiTests ENTRIES CollageDialog CollagePluginUi)
target_include_directories(tCollagePluginUiTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/collage/src)
target_link_libraries(tCollagePluginUiTests PRIVATE Qt6::Gui Qt6::Test janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Concurrent janus::janus-plugin-sdk)
add_dependencies(tCollagePluginUiTests collage)
add_test(NAME CollageDialog COMMAND tCollagePluginUiTests --suite CollageDialog)
janus_configure_test_env(CollageDialog OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME CollagePluginUi COMMAND tCollagePluginUiTests --suite CollagePluginUi)
janus_configure_test_env(CollagePluginUi OFFSCREEN LABELS QtWidgetsHost)
endif()

if(JANUS_ENABLE_GPL_PLUGINS)
# ---- tKeybindingsEngineSuite (1 suite) ----
add_executable(tKeybindingsEngineSuite
    KeybindingsStoreTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/keybindings/src/KeybindingsStore.cpp
    ${CMAKE_SOURCE_DIR}/plugins/keybindings/src/KeybindingsStore.h
    ${CMAKE_SOURCE_DIR}/plugins/keybindings/src/ShortcutBinding.cpp
    ${CMAKE_SOURCE_DIR}/plugins/keybindings/src/ShortcutBinding.h
)
janus_add_suite_dispatch(tKeybindingsEngineSuite ENTRIES KeybindingsStore)
target_include_directories(tKeybindingsEngineSuite PRIVATE ${CMAKE_SOURCE_DIR}/plugins/keybindings/src)
target_link_libraries(tKeybindingsEngineSuite PRIVATE janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Test Qt6::Core)
add_test(NAME KeybindingsStore COMMAND tKeybindingsEngineSuite --suite KeybindingsStore)
janus_configure_test_env(KeybindingsStore OFFSCREEN LABELS CoreEngine)

if(NOT JANUS_HEADLESS_CORE_ONLY AND NOT JANUS_PLUGINS_HEADLESS)
# ---- tKeybindingsPluginUiTests (3 suites) ----
add_executable(tKeybindingsPluginUiTests
    KeybindingsCoreTest.cpp
    ShortcutUpdateDialogTest.cpp
    KeybindingsPluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/keybindings/src/KeybindingsStore.cpp
    ${CMAKE_SOURCE_DIR}/plugins/keybindings/src/KeybindingsStore.h
    ${CMAKE_SOURCE_DIR}/plugins/keybindings/src/ShortcutBinding.cpp
    ${CMAKE_SOURCE_DIR}/plugins/keybindings/src/ShortcutBinding.h
    ${CMAKE_SOURCE_DIR}/plugins/keybindings/src/ShortcutUpdateDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/keybindings/src/ShortcutUpdateDialog.h
)
janus_add_suite_dispatch(tKeybindingsPluginUiTests ENTRIES KeybindingsCore ShortcutUpdateDialog KeybindingsPluginUi)
target_include_directories(tKeybindingsPluginUiTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/keybindings/src)
target_link_libraries(tKeybindingsPluginUiTests PRIVATE janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Widgets Qt6::Test Qt6::Core)
add_dependencies(tKeybindingsPluginUiTests keybindings favorites)
add_test(NAME ShortcutUpdateDialog COMMAND tKeybindingsPluginUiTests --suite ShortcutUpdateDialog)
janus_configure_test_env(ShortcutUpdateDialog OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME KeybindingsCore COMMAND tKeybindingsPluginUiTests --suite KeybindingsCore)
janus_configure_test_env(KeybindingsCore OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME KeybindingsPluginUi COMMAND tKeybindingsPluginUiTests --suite KeybindingsPluginUi)
janus_configure_test_env(KeybindingsPluginUi OFFSCREEN LABELS QtWidgetsHost)
endif()
endif()

# ---- tFavoritesEngineSuite (1 suite) ----
add_executable(tFavoritesEngineSuite
    FavoritesStoreTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/favorites/src/FavoritesStore.cpp
    ${CMAKE_SOURCE_DIR}/plugins/favorites/src/FavoritesStore.h
)
janus_add_suite_dispatch(tFavoritesEngineSuite ENTRIES FavoritesStore)
target_include_directories(tFavoritesEngineSuite PRIVATE ${CMAKE_SOURCE_DIR}/plugins/favorites/src)
target_link_libraries(tFavoritesEngineSuite PRIVATE Qt6::Core Qt6::Gui Qt6::Sql Qt6::Test janus::janus-core janus::janus-base janus::janus-plugin-sdk)
add_test(NAME FavoritesStore COMMAND tFavoritesEngineSuite --suite FavoritesStore)
janus_configure_test_env(FavoritesStore OFFSCREEN LABELS CoreEngine)

if(NOT JANUS_HEADLESS_CORE_ONLY AND NOT JANUS_PLUGINS_HEADLESS)
# ---- tFavoritesPluginUiTests (1 suite) ----
add_executable(tFavoritesPluginUiTests
    FavoritesPluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/favorites/src/FavoritesStore.cpp
    ${CMAKE_SOURCE_DIR}/plugins/favorites/src/FavoritesStore.h
)
janus_add_suite_dispatch(tFavoritesPluginUiTests ENTRIES FavoritesPluginUi)
target_include_directories(tFavoritesPluginUiTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/favorites/src)
target_link_libraries(tFavoritesPluginUiTests PRIVATE Qt6::Core Qt6::Sql Qt6::Test janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Widgets)
add_dependencies(tFavoritesPluginUiTests favorites)
add_test(NAME FavoritesPluginUi COMMAND tFavoritesPluginUiTests --suite FavoritesPluginUi)
janus_configure_test_env(FavoritesPluginUi OFFSCREEN LABELS QtWidgetsHost)
endif()

# ---- tQrCodeEngineSuite (1 suite) ----
add_executable(tQrCodeEngineSuite
    QrCodeEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/src/QrCodeEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/src/QrCodeEngine.h
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc/quirc.c
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc/decode.c
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc/identify.c
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc/version_db.c
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/qrcodegen/qrcodegen.cpp
)
janus_add_suite_dispatch(tQrCodeEngineSuite ENTRIES QrCodeEngine)
target_include_directories(tQrCodeEngineSuite PRIVATE ${CMAKE_SOURCE_DIR}/plugins/qrcode/src ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/qrcodegen)
target_link_libraries(tQrCodeEngineSuite PRIVATE Qt6::Core Qt6::Gui Qt6::Test janus::janus-core janus::janus-base janus::janus-plugin-sdk)
if(MSVC)
    set_source_files_properties(
        ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc/quirc.c
        ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc/decode.c
        ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc/identify.c
        ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc/version_db.c
        PROPERTIES COMPILE_OPTIONS "/W0")
endif()
add_test(NAME QrCodeEngine COMMAND tQrCodeEngineSuite --suite QrCodeEngine)
janus_configure_test_env(QrCodeEngine OFFSCREEN LABELS CoreEngine)

if(NOT JANUS_HEADLESS_CORE_ONLY AND NOT JANUS_PLUGINS_HEADLESS)
# ---- tQrCodePluginUiTests (1 suite) ----
add_executable(tQrCodePluginUiTests
    QrCodePluginUiTest.cpp
)
janus_add_suite_dispatch(tQrCodePluginUiTests ENTRIES QrCodePluginUi)
target_include_directories(tQrCodePluginUiTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/qrcode/src)
target_link_libraries(tQrCodePluginUiTests PRIVATE Qt6::Core Qt6::Gui Qt6::Test janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Widgets)
add_dependencies(tQrCodePluginUiTests qrcode)
add_test(NAME QrCodePluginUi COMMAND tQrCodePluginUiTests --suite QrCodePluginUi)
janus_configure_test_env(QrCodePluginUi OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
endif()

if(WIN32)
    set(_janus_test_ocr_backend_src ${CMAKE_SOURCE_DIR}/plugins/ocr/src/platform/win/OcrEngine_win.cpp)
elseif(APPLE)
    set(_janus_test_ocr_backend_src ${CMAKE_SOURCE_DIR}/plugins/ocr/src/platform/macos/OcrEngine_mac.mm)
elseif(JANUS_PLATFORM_HARMONY)
    set(_janus_test_ocr_backend_src ${CMAKE_SOURCE_DIR}/plugins/ocr/src/platform/harmony/OcrEngine_ohos.cpp)
else()
    set(_janus_test_ocr_backend_src ${CMAKE_SOURCE_DIR}/plugins/ocr/src/platform/linux/OcrEngine_linux.cpp)
endif()

# ---- tOcrEngineSuite (2 suites) ----
add_executable(tOcrEngineSuite
    OcrEngineTest.cpp
    OcrBackendTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/ocr/src/OcrEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/ocr/src/OcrEngine.h
    ${CMAKE_SOURCE_DIR}/plugins/ocr/src/OcrEngineBackend.h
    ${_janus_test_ocr_backend_src}
)
janus_add_suite_dispatch(tOcrEngineSuite ENTRIES OcrEngine OcrBackend)
target_include_directories(tOcrEngineSuite PRIVATE ${CMAKE_SOURCE_DIR}/plugins/ocr/src)
target_link_libraries(tOcrEngineSuite PRIVATE Qt6::Core Qt6::Gui Qt6::Concurrent Qt6::Test janus::janus-core janus::janus-plugin-sdk janus::janus-base janus::ai)
if(WIN32)
    target_link_libraries(tOcrEngineSuite PRIVATE windowsapp)
elseif(APPLE)
    target_link_libraries(tOcrEngineSuite PRIVATE "-framework Vision" "-framework CoreGraphics" "-framework CoreFoundation" "-framework Foundation")
endif()
add_test(NAME OcrEngine COMMAND tOcrEngineSuite --suite OcrEngine)
janus_configure_test_env(OcrEngine OFFSCREEN LABELS "CoreEngine")
add_test(NAME OcrBackend COMMAND tOcrEngineSuite --suite OcrBackend)
janus_configure_test_env(OcrBackend OFFSCREEN LABELS "CoreEngine")

if(NOT JANUS_HEADLESS_CORE_ONLY AND NOT JANUS_PLUGINS_HEADLESS)
    # ---- tOcrPluginUiTests (4 suites) ----
    add_executable(tOcrPluginUiTests
        OcrDialogTest.cpp
        OcrOnnxBackendTest.cpp
        OcrPluginUiTest.cpp
        TableOcrTest.cpp
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/OcrEngine.cpp
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/OcrEngine.h
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/OcrEngineBackend.h
        ${_janus_test_ocr_backend_src}
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/OcrDialog.cpp
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/OcrDialog.h
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/OcrSelectDialog.cpp
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/OcrSelectDialog.h
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/TableOcrClient.cpp
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/TableOcrClient.h
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/TableOcrDialog.cpp
        ${CMAKE_SOURCE_DIR}/plugins/ocr/src/TableOcrDialog.h
    )
    janus_add_suite_dispatch(tOcrPluginUiTests ENTRIES OcrDialog OcrOnnxBackend OcrPluginUi TableOcr)
    target_include_directories(tOcrPluginUiTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/ocr/src)
    target_link_libraries(tOcrPluginUiTests PRIVATE Qt6::Core Qt6::Gui Qt6::Concurrent Qt6::Test janus::janus-ui janus::janus-core janus::janus-plugin-sdk janus::janus-base janus::ai Qt6::Widgets Qt6::Network)
    if(WIN32)
        target_link_libraries(tOcrPluginUiTests PRIVATE windowsapp)
    elseif(APPLE)
        target_link_libraries(tOcrPluginUiTests PRIVATE "-framework Vision" "-framework CoreGraphics" "-framework CoreFoundation" "-framework Foundation")
    endif()
    add_dependencies(tOcrPluginUiTests JanusAiWorker ocr)
    add_test(NAME OcrDialog COMMAND tOcrPluginUiTests --suite OcrDialog)
    janus_configure_test_env(OcrDialog OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-base> $<TARGET_FILE_DIR:janus-core> $<TARGET_FILE_DIR:janus-ui> LABELS "QtWidgetsHost")
    add_test(NAME OcrOnnxBackend COMMAND tOcrPluginUiTests --suite OcrOnnxBackend)
    janus_configure_test_env(OcrOnnxBackend OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-base> $<TARGET_FILE_DIR:janus-core> $<TARGET_FILE_DIR:janus-ui> LABELS "QtWidgetsHost")
    add_test(NAME OcrPluginUi COMMAND tOcrPluginUiTests --suite OcrPluginUi)
    janus_configure_test_env(OcrPluginUi OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS "QtWidgetsHost")
    add_test(NAME TableOcr COMMAND tOcrPluginUiTests --suite TableOcr)
    janus_configure_test_env(TableOcr OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-base> LABELS "QtWidgetsHost")
endif()

# ---- tMattingEngineSuite (2 suites) ----
add_executable(tMattingEngineSuite
    MattingEngineTest.cpp
    MattingModelEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/matting/src/MattingEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/matting/src/MattingEngine.h
    ${CMAKE_SOURCE_DIR}/plugins/matting/src/MattingModelEngine.cpp
)
janus_add_suite_dispatch(tMattingEngineSuite ENTRIES MattingEngine MattingModelEngine)
target_include_directories(tMattingEngineSuite PRIVATE ${CMAKE_SOURCE_DIR}/plugins/matting/src ${CMAKE_SOURCE_DIR}/plugin-sdk/include)
target_link_libraries(tMattingEngineSuite PRIVATE Qt6::Gui Qt6::Test janus::ai janus::janus-core janus::janus-base janus::janus-plugin-sdk)
add_dependencies(tMattingEngineSuite JanusAiWorker)
add_test(NAME MattingEngine COMMAND tMattingEngineSuite --suite MattingEngine)
janus_configure_test_env(MattingEngine OFFSCREEN LABELS CoreEngine)
add_test(NAME MattingModelEngine COMMAND tMattingEngineSuite --suite MattingModelEngine)
janus_configure_test_env(MattingModelEngine OFFSCREEN STDERR_LOGGING LABELS CoreEngine)

if(NOT JANUS_HEADLESS_CORE_ONLY AND NOT JANUS_PLUGINS_HEADLESS)
# ---- tMattingPluginUiTests (2 suites) ----
add_executable(tMattingPluginUiTests
    MattingModelUiTest.cpp
    MattingPluginUiTest.cpp
)
janus_add_suite_dispatch(tMattingPluginUiTests ENTRIES MattingModelUi MattingPluginUi)
target_include_directories(tMattingPluginUiTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/matting/src ${CMAKE_SOURCE_DIR}/plugin-sdk/include)
target_link_libraries(tMattingPluginUiTests PRIVATE Qt6::Gui Qt6::Test janus::ai janus::janus-core janus::janus-ui janus::janus-base janus::janus-plugin-sdk Qt6::Widgets)
add_dependencies(tMattingPluginUiTests JanusAiWorker ai-matting)
add_test(NAME MattingPluginUi COMMAND tMattingPluginUiTests --suite MattingPluginUi)
janus_configure_test_env(MattingPluginUi OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME MattingModelUi COMMAND tMattingPluginUiTests --suite MattingModelUi)
janus_configure_test_env(MattingModelUi OFFSCREEN STDERR_LOGGING TIMEOUT 120 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
endif()

# ---- tUpscaleEngineSuite (1 suite) ----
add_executable(tUpscaleEngineSuite
    UpscaleEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/ai-upscale/src/UpscaleEngine.cpp
)
janus_add_suite_dispatch(tUpscaleEngineSuite ENTRIES UpscaleEngine)
target_include_directories(tUpscaleEngineSuite PRIVATE ${CMAKE_SOURCE_DIR}/plugins/ai-upscale/src)
target_link_libraries(tUpscaleEngineSuite PRIVATE janus::ai janus::janus-core Qt6::Gui Qt6::Test janus::janus-base janus::janus-plugin-sdk)
add_dependencies(tUpscaleEngineSuite JanusAiWorker)
add_test(NAME UpscaleEngine COMMAND tUpscaleEngineSuite --suite UpscaleEngine)
janus_configure_test_env(UpscaleEngine OFFSCREEN STDERR_LOGGING LABELS CoreEngine)

if(NOT JANUS_HEADLESS_CORE_ONLY AND NOT JANUS_PLUGINS_HEADLESS)
# ---- tUpscalePluginUiTests (2 suites) ----
add_executable(tUpscalePluginUiTests
    UpscalePrecheckDialogTest.cpp
    UpscalePluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/ai-upscale/src/UpscaleEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/ai-upscale/src/UpscalePrecheckDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/ai-upscale/src/UpscalePrecheckDialog.h
)
janus_add_suite_dispatch(tUpscalePluginUiTests ENTRIES UpscalePrecheckDialog UpscalePluginUi)
target_include_directories(tUpscalePluginUiTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/ai-upscale/src)
target_link_libraries(tUpscalePluginUiTests PRIVATE janus::ai janus::janus-core Qt6::Test Qt6::Widgets janus::janus-ui janus::janus-base janus::janus-plugin-sdk)
add_dependencies(tUpscalePluginUiTests JanusAiWorker ai-upscale)
add_test(NAME UpscalePrecheckDialog COMMAND tUpscalePluginUiTests --suite UpscalePrecheckDialog)
janus_configure_test_env(UpscalePrecheckDialog OFFSCREEN STDERR_LOGGING LABELS QtWidgetsHost)
add_test(NAME UpscalePluginUi COMMAND tUpscalePluginUiTests --suite UpscalePluginUi)
janus_configure_test_env(UpscalePluginUi OFFSCREEN STDERR_LOGGING TIMEOUT 180 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
endif()

# ---- tInpaintEngineSuite (1 suite) ----
add_executable(tInpaintEngineSuite
    InpaintEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/ai-inpaint/src/InpaintEngine.cpp
)
janus_add_suite_dispatch(tInpaintEngineSuite ENTRIES InpaintEngine)
target_include_directories(tInpaintEngineSuite PRIVATE ${CMAKE_SOURCE_DIR}/plugins/ai-inpaint/src)
target_link_libraries(tInpaintEngineSuite PRIVATE janus::ai janus::janus-core Qt6::Gui Qt6::Test janus::janus-base janus::janus-plugin-sdk)
add_dependencies(tInpaintEngineSuite JanusAiWorker)
add_test(NAME InpaintEngine COMMAND tInpaintEngineSuite --suite InpaintEngine)
janus_configure_test_env(InpaintEngine OFFSCREEN STDERR_LOGGING LABELS CoreEngine)

if(NOT JANUS_HEADLESS_CORE_ONLY AND NOT JANUS_PLUGINS_HEADLESS)
# ---- tInpaintPluginUiTests (2 suites) ----
add_executable(tInpaintPluginUiTests
    InpaintMaskTest.cpp
    InpaintPluginUiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/ai-inpaint/src/InpaintEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/ai-inpaint/src/InpaintMask.cpp
    ${CMAKE_SOURCE_DIR}/plugins/ai-inpaint/src/InpaintCanvas.cpp
)
janus_add_suite_dispatch(tInpaintPluginUiTests ENTRIES InpaintMask InpaintPluginUi)
target_include_directories(tInpaintPluginUiTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/ai-inpaint/src)
target_link_libraries(tInpaintPluginUiTests PRIVATE janus::ai janus::janus-core Qt6::Test Qt6::Widgets janus::janus-ui janus::janus-base janus::janus-plugin-sdk)
add_dependencies(tInpaintPluginUiTests JanusAiWorker ai-inpaint)
add_test(NAME InpaintMask COMMAND tInpaintPluginUiTests --suite InpaintMask)
janus_configure_test_env(InpaintMask OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME InpaintPluginUi COMMAND tInpaintPluginUiTests --suite InpaintPluginUi)
janus_configure_test_env(InpaintPluginUi OFFSCREEN STDERR_LOGGING TIMEOUT 240 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)

# ---- tScreenshotPluginTests (1 suite) ----
add_executable(tScreenshotPluginTests
    ScreenshotPluginTest.cpp
)
janus_add_suite_dispatch(tScreenshotPluginTests ENTRIES ScreenshotPlugin)
target_include_directories(tScreenshotPluginTests PRIVATE ${CMAKE_SOURCE_DIR}/plugins/screenshot/src)
target_link_libraries(tScreenshotPluginTests PRIVATE Qt6::Core Qt6::Concurrent Qt6::Gui Qt6::Widgets Qt6::Test janus::janus-base janus::janus-plugin-sdk janus::janus-core janus::janus-ui-kit janus::imgkernel)
add_dependencies(tScreenshotPluginTests screenshot)
add_test(NAME ScreenshotPlugin COMMAND tScreenshotPluginTests --suite ScreenshotPlugin)
janus_configure_test_env(ScreenshotPlugin OFFSCREEN STDERR_LOGGING TIMEOUT 60 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)

# ---- tScreenshotM2Tests (2 suites: VectorAnnotationJson + PinWindow) ----
add_executable(tScreenshotM2Tests
    VectorAnnotationJsonTest.cpp
    PinWindowTest.cpp
)
janus_add_suite_dispatch(tScreenshotM2Tests ENTRIES VectorAnnotationJson PinWindow)
target_include_directories(tScreenshotM2Tests PRIVATE ${CMAKE_SOURCE_DIR}/ui-kit/src)
target_link_libraries(tScreenshotM2Tests PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Test janus::janus-base janus::janus-plugin-sdk janus::janus-core janus::janus-ui-kit janus::janus-ui)
add_dependencies(tScreenshotM2Tests annotation screenshot)
add_test(NAME VectorAnnotationJson COMMAND tScreenshotM2Tests --suite VectorAnnotationJson)
janus_configure_test_env(VectorAnnotationJson OFFSCREEN STDERR_LOGGING TIMEOUT 60 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-base> $<TARGET_FILE_DIR:janus-core> $<TARGET_FILE_DIR:janus-ui-kit> $<TARGET_FILE_DIR:janus-ui> LABELS QtWidgetsHost)
add_test(NAME PinWindow COMMAND tScreenshotM2Tests --suite PinWindow)
janus_configure_test_env(PinWindow OFFSCREEN STDERR_LOGGING TIMEOUT 60 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-base> $<TARGET_FILE_DIR:janus-core> $<TARGET_FILE_DIR:janus-ui-kit> $<TARGET_FILE_DIR:janus-ui> LABELS QtWidgetsHost)

# ---- tScreenshotM3Tests (3 suites: ScrollStitchMatcher + ScreenshotOcrSearch + ScreenshotCloudSync) ----
add_executable(tScreenshotM3Tests
    ScrollStitchMatcherTest.cpp
    ScreenshotOcrSearchTest.cpp
    ScreenshotCloudSyncTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/src/QrCodeEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/src/QrCodeEngine.h
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc/quirc.c
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc/decode.c
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc/identify.c
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc/version_db.c
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/qrcodegen/qrcodegen.cpp
)
janus_add_suite_dispatch(tScreenshotM3Tests ENTRIES ScrollStitchMatcher ScreenshotOcrSearch ScreenshotCloudSync)
target_include_directories(tScreenshotM3Tests PRIVATE
    ${CMAKE_SOURCE_DIR}/ui-kit/src
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/src
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc
    ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/qrcodegen
)
target_link_libraries(tScreenshotM3Tests PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Test janus::janus-base janus::janus-plugin-sdk janus::janus-core janus::janus-ui-kit janus::janus-ui janus::imgkernel)
if(NOT MSVC)
    set_source_files_properties(
        ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc/quirc.c
        ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc/decode.c
        ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc/identify.c
        ${CMAKE_SOURCE_DIR}/plugins/qrcode/third_party/quirc/version_db.c
        PROPERTIES COMPILE_OPTIONS "-w")
endif()
add_dependencies(tScreenshotM3Tests ocr qrcode screenshot)
add_test(NAME ScrollStitchMatcher COMMAND tScreenshotM3Tests --suite ScrollStitchMatcher)
janus_configure_test_env(ScrollStitchMatcher OFFSCREEN STDERR_LOGGING TIMEOUT 60 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-base> $<TARGET_FILE_DIR:janus-core> $<TARGET_FILE_DIR:janus-ui-kit> $<TARGET_FILE_DIR:janus-ui> LABELS QtWidgetsHost)
add_test(NAME ScreenshotOcrSearch COMMAND tScreenshotM3Tests --suite ScreenshotOcrSearch)
janus_configure_test_env(ScreenshotOcrSearch OFFSCREEN STDERR_LOGGING TIMEOUT 60 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-base> $<TARGET_FILE_DIR:janus-core> $<TARGET_FILE_DIR:janus-ui-kit> $<TARGET_FILE_DIR:janus-ui> LABELS QtWidgetsHost)
add_test(NAME ScreenshotCloudSync COMMAND tScreenshotM3Tests --suite ScreenshotCloudSync)
janus_configure_test_env(ScreenshotCloudSync OFFSCREEN STDERR_LOGGING TIMEOUT 60 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-base> $<TARGET_FILE_DIR:janus-core> $<TARGET_FILE_DIR:janus-ui-kit> $<TARGET_FILE_DIR:janus-ui> LABELS QtWidgetsHost)
endif()

if(NOT JANUS_HEADLESS_CORE_ONLY)
# ---- tMainWindowSuite (51 suites) ----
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
    ScreenshotLibraryWindowTest.cpp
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
    WindowsShellActionsTest.cpp
    WindowsLockScreenControllerTest.cpp
    PixelResidencyControllerTest.cpp
    GpuCanvasTest.cpp
    TestDng.h
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/WindowsOpenWithController.h
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/WindowsFileExplorerController.h
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/WindowsLockScreenController.h
)
janus_add_suite_dispatch(tMainWindowSuite ENTRIES MainWindowThumb MainWindowSession MainWindowUndo MainWindowAnimation MainWindowApng MainWindowGesture MainWindowTray MainWindowFileOps MainWindowEnsureFull MainWindowOutputSource MainWindowLoading MainWindowClipboard MainWindowDrop MainWindowNavArrows MainWindowWheel MainWindowUrlOpen MainWindowStatusBar MainWindowFindBar MainWindowMenuBar MainWindowFullScreen MainWindowDock MainWindowChrome MainWindowFontScale MainWindowDailyMode MainWindowUnsaved MainWindowUsageMode MainWindowEditorSession MainWindowEditRecord MainWindowPyramid MainWindowTabs QuickSaveE2E SlideshowRequestE2E DeletePipelineE2E AerialOverlayE2E MagnifierPanelE2E FileWatcherE2E DuplicateCleanerWindow ScreenshotLibraryWindow MetadataPrivacyDialog ProFormatPreview DisplayColor LibraryIndex ThemeService EditorAccent ThemeToggleE2E ThemeFonts WindowGeometryPolicy ImageViewGesture WindowsShellActions WindowsLockScreenController PixelResidencyController GpuCanvas)
target_include_directories(tMainWindowSuite PRIVATE ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/src ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include)
target_link_libraries(tMainWindowSuite PRIVATE janus::janus-ui janus::janus-core janus::janus-base janus::imgkernel Qt6::Widgets Qt6::Test janus::janus-plugin-sdk Qt6::Concurrent Qt6::Sql Qt6::Gui Qt6::OpenGLWidgets)
if(JANUS_HAS_LIBRAW)
    target_compile_definitions(tMainWindowSuite PRIVATE JANUS_TEST_HAS_LIBRAW=1)
endif()
if(WIN32)
    target_link_libraries(tMainWindowSuite PRIVATE dwmapi user32)
endif()
add_test(NAME WindowsShellActions COMMAND tMainWindowSuite --suite WindowsShellActions)
janus_configure_test_env(WindowsShellActions OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-ui> LABELS QtWidgetsHost)
add_test(NAME WindowsLockScreenController COMMAND tMainWindowSuite --suite WindowsLockScreenController)
janus_configure_test_env(WindowsLockScreenController OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-ui> LABELS QtWidgetsHost)
add_test(NAME DuplicateCleanerWindow COMMAND tMainWindowSuite --suite DuplicateCleanerWindow)
janus_configure_test_env(DuplicateCleanerWindow OFFSCREEN STDERR_LOGGING EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-base> $<TARGET_FILE_DIR:janus-core> $<TARGET_FILE_DIR:janus-ui> LABELS QtWidgetsHost)
add_test(NAME ScreenshotLibraryWindow COMMAND tMainWindowSuite --suite ScreenshotLibraryWindow)
janus_configure_test_env(ScreenshotLibraryWindow OFFSCREEN STDERR_LOGGING EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-base> $<TARGET_FILE_DIR:janus-core> $<TARGET_FILE_DIR:janus-ui-kit> $<TARGET_FILE_DIR:janus-ui> LABELS QtWidgetsHost)
add_test(NAME MetadataPrivacyDialog COMMAND tMainWindowSuite --suite MetadataPrivacyDialog)
janus_configure_test_env(MetadataPrivacyDialog OFFSCREEN STDERR_LOGGING EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-base> $<TARGET_FILE_DIR:janus-core> $<TARGET_FILE_DIR:janus-ui> LABELS QtWidgetsHost)
add_test(NAME ProFormatPreview COMMAND tMainWindowSuite --suite ProFormatPreview)
janus_configure_test_env(ProFormatPreview OFFSCREEN STDERR_LOGGING EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-base> $<TARGET_FILE_DIR:janus-core> $<TARGET_FILE_DIR:janus-ui> LABELS QtWidgetsHost)
add_test(NAME DisplayColor COMMAND tMainWindowSuite --suite DisplayColor)
janus_configure_test_env(DisplayColor OFFSCREEN STDERR_LOGGING EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-base> $<TARGET_FILE_DIR:janus-core> $<TARGET_FILE_DIR:janus-ui> LABELS QtWidgetsHost)
add_test(NAME QuickSaveE2E COMMAND tMainWindowSuite --suite QuickSaveE2E)
janus_configure_test_env(QuickSaveE2E OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME MainWindowThumb COMMAND tMainWindowSuite --suite MainWindowThumb)
janus_configure_test_env(MainWindowThumb OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME MainWindowSession COMMAND tMainWindowSuite --suite MainWindowSession)
janus_configure_test_env(MainWindowSession OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME WindowGeometryPolicy COMMAND tMainWindowSuite --suite WindowGeometryPolicy)
janus_configure_test_env(WindowGeometryPolicy OFFSCREEN STDERR_LOGGING TIMEOUT 30 LABELS QtWidgetsHost)
add_test(NAME MainWindowEditRecord COMMAND tMainWindowSuite --suite MainWindowEditRecord)
janus_configure_test_env(MainWindowEditRecord OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME MainWindowEditorSession COMMAND tMainWindowSuite --suite MainWindowEditorSession)
janus_configure_test_env(MainWindowEditorSession OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME MainWindowDailyMode COMMAND tMainWindowSuite --suite MainWindowDailyMode)
janus_configure_test_env(MainWindowDailyMode OFFSCREEN STDERR_LOGGING TIMEOUT 120 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME MainWindowUnsaved COMMAND tMainWindowSuite --suite MainWindowUnsaved)
janus_configure_test_env(MainWindowUnsaved OFFSCREEN STDERR_LOGGING TIMEOUT 120 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME MainWindowUsageMode COMMAND tMainWindowSuite --suite MainWindowUsageMode)
janus_configure_test_env(MainWindowUsageMode OFFSCREEN STDERR_LOGGING TIMEOUT 120 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME MainWindowUndo COMMAND tMainWindowSuite --suite MainWindowUndo)
janus_configure_test_env(MainWindowUndo OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME MainWindowAnimation COMMAND tMainWindowSuite --suite MainWindowAnimation)
janus_configure_test_env(MainWindowAnimation OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME MainWindowApng COMMAND tMainWindowSuite --suite MainWindowApng)
janus_configure_test_env(MainWindowApng OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME ImageViewGesture COMMAND tMainWindowSuite --suite ImageViewGesture)
janus_configure_test_env(ImageViewGesture OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME MainWindowGesture COMMAND tMainWindowSuite --suite MainWindowGesture)
janus_configure_test_env(MainWindowGesture OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME MainWindowTray COMMAND tMainWindowSuite --suite MainWindowTray)
janus_configure_test_env(MainWindowTray OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME MainWindowFileOps COMMAND tMainWindowSuite --suite MainWindowFileOps)
janus_configure_test_env(MainWindowFileOps OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME MainWindowEnsureFull COMMAND tMainWindowSuite --suite MainWindowEnsureFull)
janus_configure_test_env(MainWindowEnsureFull OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME MainWindowOutputSource COMMAND tMainWindowSuite --suite MainWindowOutputSource)
janus_configure_test_env(MainWindowOutputSource OFFSCREEN TIMEOUT 90 LABELS QtWidgetsHost)
add_test(NAME MainWindowLoading COMMAND tMainWindowSuite --suite MainWindowLoading)
janus_configure_test_env(MainWindowLoading OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME MainWindowClipboard COMMAND tMainWindowSuite --suite MainWindowClipboard)
janus_configure_test_env(MainWindowClipboard OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME MainWindowDrop COMMAND tMainWindowSuite --suite MainWindowDrop)
janus_configure_test_env(MainWindowDrop OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME MainWindowNavArrows COMMAND tMainWindowSuite --suite MainWindowNavArrows)
janus_configure_test_env(MainWindowNavArrows OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME MainWindowWheel COMMAND tMainWindowSuite --suite MainWindowWheel)
janus_configure_test_env(MainWindowWheel OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME MainWindowUrlOpen COMMAND tMainWindowSuite --suite MainWindowUrlOpen)
janus_configure_test_env(MainWindowUrlOpen OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME SlideshowRequestE2E COMMAND tMainWindowSuite --suite SlideshowRequestE2E)
janus_configure_test_env(SlideshowRequestE2E OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME DeletePipelineE2E COMMAND tMainWindowSuite --suite DeletePipelineE2E)
janus_configure_test_env(DeletePipelineE2E OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME MainWindowStatusBar COMMAND tMainWindowSuite --suite MainWindowStatusBar)
janus_configure_test_env(MainWindowStatusBar OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME MainWindowFindBar COMMAND tMainWindowSuite --suite MainWindowFindBar)
janus_configure_test_env(MainWindowFindBar OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME MainWindowMenuBar COMMAND tMainWindowSuite --suite MainWindowMenuBar)
janus_configure_test_env(MainWindowMenuBar OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME MainWindowFullScreen COMMAND tMainWindowSuite --suite MainWindowFullScreen)
janus_configure_test_env(MainWindowFullScreen OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME MainWindowDock COMMAND tMainWindowSuite --suite MainWindowDock)
janus_configure_test_env(MainWindowDock OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME MainWindowChrome COMMAND tMainWindowSuite --suite MainWindowChrome)
janus_configure_test_env(MainWindowChrome OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME MainWindowFontScale COMMAND tMainWindowSuite --suite MainWindowFontScale)
janus_configure_test_env(MainWindowFontScale OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME AerialOverlayE2E COMMAND tMainWindowSuite --suite AerialOverlayE2E)
janus_configure_test_env(AerialOverlayE2E OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME MagnifierPanelE2E COMMAND tMainWindowSuite --suite MagnifierPanelE2E)
janus_configure_test_env(MagnifierPanelE2E OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME FileWatcherE2E COMMAND tMainWindowSuite --suite FileWatcherE2E)
janus_configure_test_env(FileWatcherE2E OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME ThemeService COMMAND tMainWindowSuite --suite ThemeService)
janus_configure_test_env(ThemeService OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME EditorAccent COMMAND tMainWindowSuite --suite EditorAccent)
janus_configure_test_env(EditorAccent OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME ThemeToggleE2E COMMAND tMainWindowSuite --suite ThemeToggleE2E)
janus_configure_test_env(ThemeToggleE2E OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME ThemeFonts COMMAND tMainWindowSuite --suite ThemeFonts)
janus_configure_test_env(ThemeFonts OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME LibraryIndex COMMAND tMainWindowSuite --suite LibraryIndex)
janus_configure_test_env(LibraryIndex OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-ui> $<TARGET_FILE_DIR:janus-core> $<TARGET_FILE_DIR:janus-base> LABELS QtWidgetsHost)
add_test(NAME GpuCanvas COMMAND tMainWindowSuite --suite GpuCanvas)
janus_configure_test_env(GpuCanvas OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME PixelResidencyController COMMAND tMainWindowSuite --suite PixelResidencyController)
janus_configure_test_env(PixelResidencyController OFFSCREEN STDERR_LOGGING TIMEOUT 180 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME MainWindowPyramid COMMAND tMainWindowSuite --suite MainWindowPyramid)
janus_configure_test_env(MainWindowPyramid OFFSCREEN STDERR_LOGGING TIMEOUT 180 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME MainWindowTabs COMMAND tMainWindowSuite --suite MainWindowTabs)
janus_configure_test_env(MainWindowTabs OFFSCREEN STDERR_LOGGING TIMEOUT 90 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)

# ---- tMainWindowRhiSuite (5 suites) ----
set(_janus_main_window_rhi_sources
    GpuProbeTest.cpp
    MainWindowPixelStorageTest.cpp
    MainWindowRhiCanvasTest.cpp
    ImageViewBackingTest.cpp
)
set(_janus_main_window_rhi_entries
    GpuProbe MainWindowPixelStorage MainWindowRhiCanvas ImageViewBacking
)
if(JANUS_ENABLE_QRHI_WIDGET)
    list(APPEND _janus_main_window_rhi_sources RhiResidencyWidgetTest.cpp)
    list(APPEND _janus_main_window_rhi_entries RhiResidencyWidget)
endif()
add_executable(tMainWindowRhiSuite ${_janus_main_window_rhi_sources})
janus_add_suite_dispatch(tMainWindowRhiSuite ENTRIES ${_janus_main_window_rhi_entries})
target_include_directories(tMainWindowRhiSuite PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tMainWindowRhiSuite PRIVATE janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Test Qt6::Widgets)
if(WIN32)
    target_link_libraries(tMainWindowRhiSuite PRIVATE user32 gdi32)
endif()
add_test(NAME GpuProbe COMMAND tMainWindowRhiSuite --suite GpuProbe)
janus_configure_test_env(GpuProbe OFFSCREEN STDERR_LOGGING EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
add_test(NAME MainWindowPixelStorage COMMAND tMainWindowRhiSuite --suite MainWindowPixelStorage)
janus_configure_test_env(MainWindowPixelStorage OFFSCREEN TIMEOUT 120 LABELS QtWidgetsHost)
if(WIN32 AND JANUS_ENABLE_QRHI_WIDGET)
    add_test(NAME MainWindowPixelStorageD3D11 COMMAND tMainWindowRhiSuite --suite MainWindowPixelStorage nativeAutomaticResidencyRestoresOutputsAndReusesUndoBacking nativeResidencyResumesAfterCropModalCompareAndShow nativeWindowDestructionCancelsQueuedResidency)
    janus_configure_test_env(MainWindowPixelStorageD3D11 WIN32_NATIVE_QPA NATIVE_RHI STDERR_LOGGING RUN_SERIAL TIMEOUT 180 LABELS "QtWidgetsHost;Win32Only;D3D11")
endif()
add_test(NAME MainWindowRhiCanvas COMMAND tMainWindowRhiSuite --suite MainWindowRhiCanvas)
janus_configure_test_env(MainWindowRhiCanvas OFFSCREEN STDERR_LOGGING TIMEOUT 60 LABELS QtWidgetsHost)
if(WIN32 AND JANUS_ENABLE_QRHI_WIDGET)
    add_test(NAME MainWindowRhiCanvasD3D11 COMMAND tMainWindowRhiSuite --suite MainWindowRhiCanvas nativeStaticPixelsAndInteractions nativeTransparentCheckerMatchesRaster nativeUnsupportedSourcesAndFailureReturnToRaster nativePyramidTilesTransformsAndFallback nativeHugeProviderAndLowResolutionPromotion nativeTiledCopyUsesAuthoritativeEdit)
    janus_configure_test_env(MainWindowRhiCanvasD3D11 WIN32_NATIVE_QPA NATIVE_RHI STDERR_LOGGING RUN_SERIAL TIMEOUT 120 LABELS "QtWidgetsHost;Win32Only;D3D11")
endif()
add_test(NAME ImageViewBacking COMMAND tMainWindowRhiSuite --suite ImageViewBacking)
janus_configure_test_env(ImageViewBacking OFFSCREEN STDERR_LOGGING TIMEOUT 120 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
if(WIN32 AND JANUS_ENABLE_QRHI_WIDGET)
    add_test(NAME ImageViewBackingD3D11 COMMAND tMainWindowRhiSuite --suite ImageViewBacking nativeStaticRhiReplacementUsesSubmittedFrameAndReleasesCpuTile nativeBackendFailureFallsBackBeforeAcknowledgement)
    janus_configure_test_env(ImageViewBackingD3D11 WIN32_NATIVE_QPA NATIVE_RHI STDERR_LOGGING RUN_SERIAL TIMEOUT 120 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS "QtWidgetsHost;Win32Only;D3D11")
endif()
if(JANUS_ENABLE_QRHI_WIDGET)
    add_test(NAME RhiResidencyWidget COMMAND tMainWindowRhiSuite --suite RhiResidencyWidget)
    janus_configure_test_env(RhiResidencyWidget OFFSCREEN STDERR_LOGGING TIMEOUT 60 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
    if(WIN32)
        add_test(NAME RhiResidencyWidgetD3D11 COMMAND tMainWindowRhiSuite --suite RhiResidencyWidget nullResourceLifecycleLocksBackend d3d11RendersImageAndResizes d3d11TransparentEdgeHasNoHalo d3d11AsyncReadbackPreservesSource d3d11CancelReplaceAndDestroy d3d11HiddenRequestTimesOut d3d11SourceTransformAndFrames d3d11CanvasBackgroundAndOverlay d3d11PyramidBudgetPanAndReplacement d3d11PyramidHalosRotationAndDpr umaBridgeRejectsUnalignedQImageAndFallsBackCleanly umaZeroCopySurvivesConcurrentCpuQImageMutationViaCow highDepthSourceAdmissionAndToneBlacksParity)
        janus_configure_test_env(RhiResidencyWidgetD3D11 WIN32_NATIVE_QPA NATIVE_RHI STDERR_LOGGING RUN_SERIAL TIMEOUT 90 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS "QtWidgetsHost;Win32Only;D3D11")
    endif()
endif()
endif()

# ---- tBaseSuite (13 suites) ----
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
    PathSemanticsTest.cpp
    ${CMAKE_SOURCE_DIR}/app/src/CommandLine.cpp
    ${CMAKE_SOURCE_DIR}/app/src/CommandLine.h
)
janus_add_suite_dispatch(tBaseSuite ENTRIES Logger SingleInstanceGuard ConfigStore NetworkProxyPolicy TempSessionCleanup FutureResult AutostartManager GlobalHotkeyManager ThreadPoolTuning CrashHandler CommandLine ByteSizeFormat PathSemantics)
target_include_directories(tBaseSuite PRIVATE ${CMAKE_SOURCE_DIR}/app/src)
target_link_libraries(tBaseSuite PRIVATE janus::janus-base Qt6::Test Qt6::Network Qt6::Concurrent Qt6::Gui Qt6::Core)
if(WIN32)
    target_link_libraries(tBaseSuite PRIVATE user32)
endif()
add_test(NAME Logger COMMAND tBaseSuite --suite Logger)
janus_configure_test_env(Logger OFFSCREEN LABELS CoreEngine)
add_test(NAME SingleInstanceGuard COMMAND tBaseSuite --suite SingleInstanceGuard)
janus_configure_test_env(SingleInstanceGuard OFFSCREEN LABELS CoreEngine)
add_test(NAME ConfigStore COMMAND tBaseSuite --suite ConfigStore)
janus_configure_test_env(ConfigStore OFFSCREEN TIMEOUT 60 LABELS CoreEngine)
add_test(NAME NetworkProxyPolicy COMMAND tBaseSuite --suite NetworkProxyPolicy)
janus_configure_test_env(NetworkProxyPolicy OFFSCREEN STDERR_LOGGING TIMEOUT 60 LABELS CoreEngine)
add_test(NAME TempSessionCleanup COMMAND tBaseSuite --suite TempSessionCleanup)
janus_configure_test_env(TempSessionCleanup OFFSCREEN TIMEOUT 60 LABELS CoreEngine)
add_test(NAME FutureResult COMMAND tBaseSuite --suite FutureResult)
janus_configure_test_env(FutureResult OFFSCREEN TIMEOUT 60 LABELS CoreEngine)
add_test(NAME AutostartManager COMMAND tBaseSuite --suite AutostartManager)
janus_configure_test_env(AutostartManager OFFSCREEN LABELS CoreEngine)
add_test(NAME GlobalHotkeyManager COMMAND tBaseSuite --suite GlobalHotkeyManager)
janus_configure_test_env(GlobalHotkeyManager OFFSCREEN LABELS CoreEngine)
add_test(NAME ThreadPoolTuning COMMAND tBaseSuite --suite ThreadPoolTuning)
janus_configure_test_env(ThreadPoolTuning OFFSCREEN LABELS CoreEngine)
add_test(NAME CrashHandler COMMAND tBaseSuite --suite CrashHandler)
janus_configure_test_env(CrashHandler OFFSCREEN LABELS CoreEngine)
add_test(NAME CommandLine COMMAND tBaseSuite --suite CommandLine)
janus_configure_test_env(CommandLine OFFSCREEN LABELS CoreEngine)
add_test(NAME ByteSizeFormat COMMAND tBaseSuite --suite ByteSizeFormat)
janus_configure_test_env(ByteSizeFormat OFFSCREEN LABELS CoreEngine)
add_test(NAME PathSemantics COMMAND tBaseSuite --suite PathSemantics)
janus_configure_test_env(PathSemantics OFFSCREEN LABELS CoreEngine)

# ---- tPluginSdkSuite (11 suites) ----
add_executable(tPluginSdkSuite
    EventBusThreadTest.cpp
    CommandRegistryTest.cpp
    ServiceLocatorTest.cpp
    ThemeTypesTest.cpp
    MarketSignatureTest.cpp
    MarketSignaturePosixTest.cpp
    PluginMarketplaceTest.cpp
    PluginMarketplacePosixTest.cpp
    ScopedPluginContextTest.cpp
    PluginManagerTest.cpp
    ParamSchemaTest.cpp
)
janus_add_suite_dispatch(tPluginSdkSuite ENTRIES EventBusThread CommandRegistry ServiceLocator ThemeTypes MarketSignature MarketSignaturePosix PluginMarketplace PluginMarketplacePosix ScopedPluginContext PluginManager ParamSchema)
target_include_directories(tPluginSdkSuite PRIVATE ${CMAKE_SOURCE_DIR}/plugin-sdk/src ${CMAKE_SOURCE_DIR}/core/src)
target_compile_definitions(tPluginSdkSuite PRIVATE JANUS_HOST_PLATFORM="${JANUS_HOST_PLATFORM}")
target_link_libraries(tPluginSdkSuite PRIVATE janus::janus-plugin-sdk janus::janus-base Qt6::Test Qt6::Core Qt6::Gui janus::janus-core)
add_dependencies(tPluginSdkSuite tPluginManagerFixtures)
add_test(NAME PluginManager COMMAND tPluginSdkSuite --suite PluginManager)
janus_configure_test_env(PluginManager OFFSCREEN LABELS CoreEngine)
add_test(NAME ScopedPluginContext COMMAND tPluginSdkSuite --suite ScopedPluginContext)
janus_configure_test_env(ScopedPluginContext OFFSCREEN LABELS CoreEngine)
add_test(NAME EventBusThread COMMAND tPluginSdkSuite --suite EventBusThread)
janus_configure_test_env(EventBusThread OFFSCREEN LABELS CoreEngine)
add_test(NAME CommandRegistry COMMAND tPluginSdkSuite --suite CommandRegistry)
janus_configure_test_env(CommandRegistry OFFSCREEN LABELS CoreEngine)
add_test(NAME ServiceLocator COMMAND tPluginSdkSuite --suite ServiceLocator)
janus_configure_test_env(ServiceLocator OFFSCREEN LABELS CoreEngine)
add_test(NAME ThemeTypes COMMAND tPluginSdkSuite --suite ThemeTypes)
janus_configure_test_env(ThemeTypes OFFSCREEN LABELS CoreEngine)
add_test(NAME MarketSignature COMMAND tPluginSdkSuite --suite MarketSignature)
janus_configure_test_env(MarketSignature OFFSCREEN STDERR_LOGGING TIMEOUT 120 LABELS CoreEngine)
add_test(NAME MarketSignaturePosix COMMAND tPluginSdkSuite --suite MarketSignaturePosix)
janus_configure_test_env(MarketSignaturePosix OFFSCREEN STDERR_LOGGING TIMEOUT 120 LABELS CoreEngine)
add_test(NAME PluginMarketplace COMMAND tPluginSdkSuite --suite PluginMarketplace)
janus_configure_test_env(PluginMarketplace OFFSCREEN STDERR_LOGGING TIMEOUT 120 LABELS CoreEngine)
add_test(NAME PluginMarketplacePosix COMMAND tPluginSdkSuite --suite PluginMarketplacePosix)
janus_configure_test_env(PluginMarketplacePosix OFFSCREEN STDERR_LOGGING TIMEOUT 120 LABELS CoreEngine)
add_test(NAME ParamSchema COMMAND tPluginSdkSuite --suite ParamSchema)
janus_configure_test_env(ParamSchema OFFSCREEN LABELS CoreEngine)

# ---- tCoreSuite (34 suites) ----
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
    FloatNormalizeTest.cpp
    SafeSaverPixelMetadataTest.cpp
    QuickSaverTest.cpp
    EditUndoStackTest.cpp
    EditorSessionTest.cpp
    EditRecordTest.cpp
    RawDevelopTest.cpp
    ApngDecoderTest.cpp
    PrecisionTest.cpp
    DeepColorSourceTest.cpp
    ExactImageBackingTest.cpp
    ExactImageBackingStoreTest.cpp
    ExactImageBackingProofTest.cpp
    ExactImagePyramidTest.cpp
    ImagePyramidTest.cpp
    DocumentSessionPyramidTest.cpp
    ImageAttributesTest.cpp
    ImgKernelTest.cpp
    SimdDispatchTest.cpp
    CoreFacadeTest.cpp
    JxlLosslessRoundtripTest.cpp
    ScreenshotLibraryStoreTest.cpp
    PerfBenchmarkWaitTest.cpp
    PerfBenchmarkWait.h
    TestDng.h
)
janus_add_suite_dispatch(tCoreSuite ENTRIES DirectoryNavigator RecentFiles ImageSourceRegistry DecodePolicy SystemThumbnailer QtImageSource FrameCache DocumentSession DocumentPixelStorage FrameCacheStorage SvgImageSource TextureFormat DuplicateFinder MetadataPrivacy FloatNormalize SafeSaverPixelMetadata QuickSaver EditUndoStack EditorSession EditRecord RawDevelop ApngDecoder Precision DeepColorSource ExactImageBacking ExactImageBackingStore ExactImageBackingProof ExactImagePyramid ImagePyramid DocumentSessionPyramid ImageAttributes ImgKernel SimdDispatch CoreFacade JxlLosslessRoundtrip ScreenshotLibraryStore PerfBenchmarkWait)
target_include_directories(tCoreSuite PRIVATE ${CMAKE_SOURCE_DIR}/core/src ${CMAKE_SOURCE_DIR}/libs/imgkernel/src)
target_compile_definitions(tCoreSuite PRIVATE JANUS_TEST_FIXTURES="${CMAKE_SOURCE_DIR}/tests/fixtures")
target_link_libraries(tCoreSuite PRIVATE janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Test Qt6::Gui janus::imgkernel)
if(JANUS_HAS_ZLIB)
    target_compile_definitions(tCoreSuite PRIVATE JANUS_SVG_HAS_ZLIB=1)
    target_link_libraries(tCoreSuite PRIVATE janus::zlib)
endif()
if(JANUS_HAS_LIBRAW)
    target_compile_definitions(tCoreSuite PRIVATE JANUS_TEST_HAS_LIBRAW=1)
endif()
add_test(NAME DirectoryNavigator COMMAND tCoreSuite --suite DirectoryNavigator)
janus_configure_test_env(DirectoryNavigator OFFSCREEN LABELS CoreEngine)
add_test(NAME RecentFiles COMMAND tCoreSuite --suite RecentFiles)
janus_configure_test_env(RecentFiles OFFSCREEN LABELS CoreEngine)
add_test(NAME ImageSourceRegistry COMMAND tCoreSuite --suite ImageSourceRegistry)
janus_configure_test_env(ImageSourceRegistry OFFSCREEN LABELS CoreEngine)
add_test(NAME DecodePolicy COMMAND tCoreSuite --suite DecodePolicy)
janus_configure_test_env(DecodePolicy OFFSCREEN LABELS CoreEngine)
add_test(NAME SystemThumbnailer COMMAND tCoreSuite --suite SystemThumbnailer)
janus_configure_test_env(SystemThumbnailer OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS CoreEngine)
add_test(NAME QtImageSource COMMAND tCoreSuite --suite QtImageSource)
janus_configure_test_env(QtImageSource OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS CoreEngine)
add_test(NAME FrameCache COMMAND tCoreSuite --suite FrameCache)
janus_configure_test_env(FrameCache OFFSCREEN LABELS CoreEngine)
add_test(NAME DocumentSession COMMAND tCoreSuite --suite DocumentSession)
janus_configure_test_env(DocumentSession OFFSCREEN LABELS CoreEngine)
add_test(NAME DocumentPixelStorage COMMAND tCoreSuite --suite DocumentPixelStorage)
janus_configure_test_env(DocumentPixelStorage OFFSCREEN TIMEOUT 120 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS CoreEngine)
add_test(NAME FrameCacheStorage COMMAND tCoreSuite --suite FrameCacheStorage)
janus_configure_test_env(FrameCacheStorage OFFSCREEN TIMEOUT 60 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS CoreEngine)
add_test(NAME SvgImageSource COMMAND tCoreSuite --suite SvgImageSource)
janus_configure_test_env(SvgImageSource OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS CoreEngine)
add_test(NAME TextureFormat COMMAND tCoreSuite --suite TextureFormat)
janus_configure_test_env(TextureFormat OFFSCREEN LABELS CoreEngine)
add_test(NAME DuplicateFinder COMMAND tCoreSuite --suite DuplicateFinder)
janus_configure_test_env(DuplicateFinder OFFSCREEN LABELS CoreEngine)
add_test(NAME MetadataPrivacy COMMAND tCoreSuite --suite MetadataPrivacy)
janus_configure_test_env(MetadataPrivacy OFFSCREEN LABELS CoreEngine)
add_test(NAME FloatNormalize COMMAND tCoreSuite --suite FloatNormalize)
janus_configure_test_env(FloatNormalize OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS CoreEngine)
add_test(NAME SafeSaverPixelMetadata COMMAND tCoreSuite --suite SafeSaverPixelMetadata)
janus_configure_test_env(SafeSaverPixelMetadata OFFSCREEN STDERR_LOGGING TIMEOUT 60 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS CoreEngine)
add_test(NAME QuickSaver COMMAND tCoreSuite --suite QuickSaver)
janus_configure_test_env(QuickSaver OFFSCREEN LABELS CoreEngine)
add_test(NAME EditUndoStack COMMAND tCoreSuite --suite EditUndoStack)
janus_configure_test_env(EditUndoStack OFFSCREEN LABELS CoreEngine)
add_test(NAME EditorSession COMMAND tCoreSuite --suite EditorSession)
janus_configure_test_env(EditorSession OFFSCREEN LABELS CoreEngine)
add_test(NAME EditRecord COMMAND tCoreSuite --suite EditRecord)
janus_configure_test_env(EditRecord OFFSCREEN LABELS CoreEngine)
add_test(NAME RawDevelop COMMAND tCoreSuite --suite RawDevelop)
janus_configure_test_env(RawDevelop OFFSCREEN LABELS CoreEngine)
add_test(NAME ImgKernel COMMAND tCoreSuite --suite ImgKernel)
janus_configure_test_env(ImgKernel OFFSCREEN LABELS CoreEngine)
add_test(NAME SimdDispatch COMMAND tCoreSuite --suite SimdDispatch)
janus_configure_test_env(SimdDispatch OFFSCREEN LABELS CoreEngine)
add_test(NAME ApngDecoder COMMAND tCoreSuite --suite ApngDecoder)
janus_configure_test_env(ApngDecoder OFFSCREEN LABELS CoreEngine)
add_test(NAME Precision COMMAND tCoreSuite --suite Precision)
janus_configure_test_env(Precision OFFSCREEN LABELS CoreEngine)
add_test(NAME DeepColorSource COMMAND tCoreSuite --suite DeepColorSource)
janus_configure_test_env(DeepColorSource OFFSCREEN LABELS CoreEngine)
add_test(NAME ExactImageBacking COMMAND tCoreSuite --suite ExactImageBacking)
janus_configure_test_env(ExactImageBacking OFFSCREEN STDERR_LOGGING TIMEOUT 120 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS CoreEngine)
add_test(NAME ExactImageBackingStore COMMAND tCoreSuite --suite ExactImageBackingStore)
janus_configure_test_env(ExactImageBackingStore OFFSCREEN STDERR_LOGGING TIMEOUT 180 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS CoreEngine)
add_test(NAME ExactImageBackingProof COMMAND tCoreSuite --suite ExactImageBackingProof)
janus_configure_test_env(ExactImageBackingProof OFFSCREEN STDERR_LOGGING TIMEOUT 180 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS CoreEngine)
add_test(NAME ExactImagePyramid COMMAND tCoreSuite --suite ExactImagePyramid)
janus_configure_test_env(ExactImagePyramid OFFSCREEN STDERR_LOGGING TIMEOUT 180 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS CoreEngine)
add_test(NAME ImagePyramid COMMAND tCoreSuite --suite ImagePyramid)
janus_configure_test_env(ImagePyramid OFFSCREEN STDERR_LOGGING TIMEOUT 180 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS CoreEngine)
add_test(NAME DocumentSessionPyramid COMMAND tCoreSuite --suite DocumentSessionPyramid)
janus_configure_test_env(DocumentSessionPyramid OFFSCREEN STDERR_LOGGING TIMEOUT 180 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS CoreEngine)
add_test(NAME ImageAttributes COMMAND tCoreSuite --suite ImageAttributes)
janus_configure_test_env(ImageAttributes OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS CoreEngine)
add_test(NAME CoreFacade COMMAND tCoreSuite --suite CoreFacade)
janus_configure_test_env(CoreFacade OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS CoreEngine)
add_test(NAME JxlLosslessRoundtrip COMMAND tCoreSuite --suite JxlLosslessRoundtrip)
janus_configure_test_env(JxlLosslessRoundtrip OFFSCREEN STDERR_LOGGING EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS CoreEngine)
add_test(NAME ScreenshotLibraryStore COMMAND tCoreSuite --suite ScreenshotLibraryStore)
janus_configure_test_env(ScreenshotLibraryStore OFFSCREEN STDERR_LOGGING EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS CoreEngine)
add_test(NAME PerfBenchmarkWait COMMAND tCoreSuite --suite PerfBenchmarkWait)
janus_configure_test_env(PerfBenchmarkWait OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS CoreEngine)

# ---- tHarmonyNapiSuite (1 suite) ----
add_executable(tHarmonyNapiSuite
    HarmonyNapiHostTest.cpp
    ${CMAKE_SOURCE_DIR}/harmony/entry/src/main/cpp/NapiCoreHost.cpp
    ${CMAKE_SOURCE_DIR}/harmony/entry/src/main/cpp/NapiCanvasRenderer.cpp
)
janus_add_suite_dispatch(tHarmonyNapiSuite ENTRIES HarmonyNapiHost)
target_include_directories(tHarmonyNapiSuite PRIVATE
    ${CMAKE_SOURCE_DIR}/scripts/tests/harmony_stubs
    ${CMAKE_SOURCE_DIR}/harmony/entry/src/main/cpp
    ${CMAKE_SOURCE_DIR}/core/include
    ${CMAKE_SOURCE_DIR}/plugin-sdk/include
    ${CMAKE_SOURCE_DIR}/base/include)
target_link_libraries(tHarmonyNapiSuite PRIVATE janus::janus-core janus::janus-plugin-sdk janus::janus-base Qt6::Core Qt6::Gui Qt6::Test)
add_test(NAME HarmonyNapiHost COMMAND tHarmonyNapiSuite --suite HarmonyNapiHost)
janus_configure_test_env(HarmonyNapiHost OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS CoreEngine)

if(NOT JANUS_HEADLESS_CORE_ONLY)
# ---- tUiKitSuite (5 suites) ----
add_executable(tUiKitSuite
    OklchColorTest.cpp
    ThemeTokensTest.cpp
    ThemeStyleSheetTest.cpp
    ScreenshotCaptureTest.cpp
    ScreenshotOverlayUiAutomationTest.cpp
)
janus_add_suite_dispatch(tUiKitSuite ENTRIES OklchColor ThemeTokens ThemeStyleSheet ScreenshotCapture ScreenshotOverlayUiAutomation)
target_include_directories(tUiKitSuite PRIVATE ${CMAKE_SOURCE_DIR}/ui-kit/src)
target_link_libraries(tUiKitSuite PRIVATE janus::janus-ui-kit janus::janus-plugin-sdk janus::janus-base Qt6::Widgets Qt6::Test)
if(WIN32)
    target_link_libraries(tUiKitSuite PRIVATE user32 gdi32 dwmapi)
endif()
add_test(NAME OklchColor COMMAND tUiKitSuite --suite OklchColor)
janus_configure_test_env(OklchColor OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME ThemeTokens COMMAND tUiKitSuite --suite ThemeTokens)
janus_configure_test_env(ThemeTokens OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME ThemeStyleSheet COMMAND tUiKitSuite --suite ThemeStyleSheet)
janus_configure_test_env(ThemeStyleSheet OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME ScreenshotCapture COMMAND tUiKitSuite --suite ScreenshotCapture)
janus_configure_test_env(ScreenshotCapture OFFSCREEN RUN_SERIAL LABELS QtWidgetsHost)
add_test(NAME ScreenshotOverlayUiAutomation COMMAND tUiKitSuite --suite ScreenshotOverlayUiAutomation)
janus_configure_test_env(ScreenshotOverlayUiAutomation OFFSCREEN RUN_SERIAL LABELS QtWidgetsHost)
# Same suite with a fractional overlay DPR (Per-Monitor-V2 mixed-DPI desktop modelled on offscreen).
add_test(NAME ScreenshotOverlayUiAutomationHiDPI COMMAND tUiKitSuite --suite ScreenshotOverlayUiAutomation)
janus_configure_test_env(ScreenshotOverlayUiAutomationHiDPI OFFSCREEN RUN_SERIAL LABELS QtWidgetsHost)
set_property(TEST ScreenshotOverlayUiAutomationHiDPI APPEND PROPERTY ENVIRONMENT_MODIFICATION "QT_SCALE_FACTOR=set:1.75")
endif()

if(WIN32)
    # ---- tCoreWin32Suite (3 suites) ----
    add_executable(tCoreWin32Suite
        WicRuntimeTest.cpp
        WicImageSourceTest.cpp
        WicRegistryE2ETest.cpp
    )
    janus_add_suite_dispatch(tCoreWin32Suite ENTRIES WicRuntime WicImageSource WicRegistryE2E)
    target_include_directories(tCoreWin32Suite PRIVATE ${CMAKE_SOURCE_DIR}/core/src/platform/win ${CMAKE_SOURCE_DIR}/core/src)
    target_link_libraries(tCoreWin32Suite PRIVATE janus::janus-core janus::janus-base Qt6::Test Qt6::Gui windowscodecs ole32)
    add_test(NAME WicRuntime COMMAND tCoreWin32Suite --suite WicRuntime)
    janus_configure_test_env(WicRuntime OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS Win32Only)
    add_test(NAME WicImageSource COMMAND tCoreWin32Suite --suite WicImageSource)
    janus_configure_test_env(WicImageSource OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS Win32Only)
    add_test(NAME WicRegistryE2E COMMAND tCoreWin32Suite --suite WicRegistryE2E)
    janus_configure_test_env(WicRegistryE2E OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS Win32Only)
endif()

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
set(_janus_ai_runtime_hint "")
if(WIN32)
    set(_janus_ort_win "${CMAKE_SOURCE_DIR}/3rdparty/ai-assets/onnxruntime-win-x64-1.31.0/lib/onnxruntime.dll")
    if(EXISTS "${_janus_ort_win}")
        set(_janus_ai_runtime_hint "${_janus_ort_win}")
    endif()
elseif(APPLE)
    file(GLOB _janus_ort_apple "${CMAKE_SOURCE_DIR}/3rdparty/ai-assets/onnxruntime-osx-*/lib/libonnxruntime.dylib")
    if(_janus_ort_apple)
        list(GET _janus_ort_apple 0 _janus_ai_runtime_hint)
    endif()
elseif(UNIX)
    file(GLOB _janus_ort_linux "${CMAKE_SOURCE_DIR}/3rdparty/ai-assets/onnxruntime-linux-*/lib/libonnxruntime.so")
    if(_janus_ort_linux)
        list(GET _janus_ort_linux 0 _janus_ai_runtime_hint)
    endif()
endif()
target_compile_definitions(tAiSuite PRIVATE
    JANUS_TEST_FIXTURES="${CMAKE_SOURCE_DIR}/tests/fixtures"
    JANUS_TEST_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
    JANUS_AI_RUNTIME_HINT="${_janus_ai_runtime_hint}")
target_link_libraries(tAiSuite PRIVATE Qt6::Core Qt6::Gui Qt6::Test janus::ai Qt6::Concurrent janus::janus-base)
add_dependencies(tAiSuite JanusAiWorker)
add_test(NAME AiInpaintSessionProfile COMMAND tAiSuite --suite AiInpaintSessionProfile)
janus_configure_test_env(AiInpaintSessionProfile OFFSCREEN TIMEOUT 60 LABELS CoreEngine)
add_test(NAME WorkerStartupProbe COMMAND tAiSuite --suite WorkerStartupProbe)
janus_configure_test_env(WorkerStartupProbe OFFSCREEN STDERR_LOGGING TIMEOUT 60 LABELS CoreEngine)
add_test(NAME AiUpscalePostprocess COMMAND tAiSuite --suite AiUpscalePostprocess)
janus_configure_test_env(AiUpscalePostprocess OFFSCREEN TIMEOUT 60 LABELS CoreEngine)
add_test(NAME AiPerfImageIo COMMAND tAiSuite --suite AiPerfImageIo)
janus_configure_test_env(AiPerfImageIo OFFSCREEN LABELS CoreEngine)
add_test(NAME AiWorker COMMAND tAiSuite --suite AiWorker)
janus_configure_test_env(AiWorker OFFSCREEN STDERR_LOGGING TIMEOUT 120 LABELS CoreEngine)
add_test(NAME AiModelStore COMMAND tAiSuite --suite AiModelStore)
janus_configure_test_env(AiModelStore OFFSCREEN STDERR_LOGGING LABELS CoreEngine)
add_test(NAME SuperResolution COMMAND tAiSuite --suite SuperResolution)
janus_configure_test_env(SuperResolution OFFSCREEN STDERR_LOGGING TIMEOUT 180 LABELS CoreEngine)
add_test(NAME Inpainting COMMAND tAiSuite --suite Inpainting)
janus_configure_test_env(Inpainting OFFSCREEN STDERR_LOGGING TIMEOUT 180 LABELS CoreEngine)
add_test(NAME AiWorkerClient COMMAND tAiSuite --suite AiWorkerClient)
janus_configure_test_env(AiWorkerClient OFFSCREEN STDERR_LOGGING TIMEOUT 120 LABELS CoreEngine)

if(JANUS_HAS_TIFF)
    # ---- tTiffSuite (3 suites) ----
    add_executable(tTiffSuite
        TiffImageSourceTest.cpp
        TiffFloatE2ETest.cpp
        TiffPyramidTest.cpp
    )
    janus_add_suite_dispatch(tTiffSuite ENTRIES TiffImageSource TiffFloatE2E TiffPyramid)
    target_include_directories(tTiffSuite PRIVATE ${CMAKE_SOURCE_DIR}/core/src)
    target_link_libraries(tTiffSuite PRIVATE janus::janus-core janus::janus-base TIFF::tiff Qt6::Test)
    add_test(NAME TiffImageSource COMMAND tTiffSuite --suite TiffImageSource)
    janus_configure_test_env(TiffImageSource OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS "CoreEngine;ThirdParty")
    add_test(NAME TiffFloatE2E COMMAND tTiffSuite --suite TiffFloatE2E)
    janus_configure_test_env(TiffFloatE2E OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS "CoreEngine;ThirdParty")
    add_test(NAME TiffPyramid COMMAND tTiffSuite --suite TiffPyramid)
    janus_configure_test_env(TiffPyramid OFFSCREEN STDERR_LOGGING TIMEOUT 240 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS "CoreEngine;ThirdParty")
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
    janus_configure_test_env(ImageMetadata OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS "CoreEngine;ThirdParty")
    add_test(NAME SafeSaver COMMAND tExifSuite --suite SafeSaver)
    janus_configure_test_env(SafeSaver OFFSCREEN LABELS "CoreEngine;ThirdParty")
endif()

if(JANUS_HAS_LIBARCHIVE)
    # ---- tArchiveCoreSuite (4 suites) ----
    add_executable(tArchiveCoreSuite
        ArchiveSmokeTest.cpp
        ArchiveExtractorTest.cpp
        ArchiveNavigatorTest.cpp
        ArchiveBrowseSessionTest.cpp
    )
    janus_add_suite_dispatch(tArchiveCoreSuite ENTRIES ArchiveSmoke ArchiveExtractor ArchiveNavigator ArchiveBrowseSession)
    target_include_directories(tArchiveCoreSuite PRIVATE ${CMAKE_SOURCE_DIR}/core/src)
    target_compile_definitions(tArchiveCoreSuite PRIVATE JANUS_HAS_LIBARCHIVE=1)
    target_link_libraries(tArchiveCoreSuite PRIVATE janus::libarchive Qt6::Test Qt6::Core janus::janus-core janus::janus-base janus::janus-plugin-sdk)
    add_test(NAME ArchiveSmoke COMMAND tArchiveCoreSuite --suite ArchiveSmoke)
    janus_configure_test_env(ArchiveSmoke OFFSCREEN EXTRA_PATH_DIRS ${_janus_libarchive_extra_paths} LABELS "CoreEngine;ThirdParty")
    add_test(NAME ArchiveExtractor COMMAND tArchiveCoreSuite --suite ArchiveExtractor)
    janus_configure_test_env(ArchiveExtractor OFFSCREEN EXTRA_PATH_DIRS ${_janus_libarchive_extra_paths} LABELS "CoreEngine;ThirdParty")
    add_test(NAME ArchiveNavigator COMMAND tArchiveCoreSuite --suite ArchiveNavigator)
    janus_configure_test_env(ArchiveNavigator OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> ${_janus_libarchive_extra_paths} LABELS "CoreEngine;ThirdParty")
    add_test(NAME ArchiveBrowseSession COMMAND tArchiveCoreSuite --suite ArchiveBrowseSession)
    janus_configure_test_env(ArchiveBrowseSession OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> ${_janus_libarchive_extra_paths} LABELS "CoreEngine;ThirdParty")
endif()

# ---- Intentional Standalone Targets ----
if(NOT JANUS_HEADLESS_CORE_ONLY AND NOT JANUS_PLUGINS_HEADLESS)
add_executable(tSortingPluginUi SortingPluginUiTest.cpp)
target_link_libraries(tSortingPluginUi PRIVATE janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Widgets Qt6::Test)
add_dependencies(tSortingPluginUi sorting)
add_test(NAME SortingPluginUi COMMAND tSortingPluginUi)
janus_configure_test_env(SortingPluginUi OFFSCREEN LABELS QtWidgetsHost)

add_executable(tAiModelsDialog AiModelsDialogTest.cpp ${CMAKE_SOURCE_DIR}/plugins/ai-models/src/AiModelsDialog.cpp ${CMAKE_SOURCE_DIR}/plugins/ai-models/src/AiModelsDialog.h ${CMAKE_SOURCE_DIR}/plugins/ai-models/src/AiDeviceDialog.cpp ${CMAKE_SOURCE_DIR}/plugins/ai-models/src/AiDeviceDialog.h ${CMAKE_SOURCE_DIR}/plugins/ai-models/src/AiDialogParts.cpp)
target_include_directories(tAiModelsDialog PRIVATE ${CMAKE_SOURCE_DIR}/plugins/ai-models/src)
target_link_libraries(tAiModelsDialog PRIVATE janus::ai janus::janus-plugin-sdk Qt6::Widgets Qt6::Concurrent Qt6::Test)
add_test(NAME AiModelsDialog COMMAND tAiModelsDialog)
janus_configure_test_env(AiModelsDialog OFFSCREEN STDERR_LOGGING LABELS QtWidgetsHost)
endif()

if(NOT JANUS_HEADLESS_CORE_ONLY)
if(WIN32)
    add_executable(tDailyToolbarNativeDrag DailyToolbarNativeDragTest.cpp ${CMAKE_SOURCE_DIR}/ui/src/DailyToolbarLayoutDialog.cpp ${CMAKE_SOURCE_DIR}/ui/src/DailyToolbarLayoutDialog.h ${CMAKE_SOURCE_DIR}/ui/resources/janus_brand.qrc ${CMAKE_SOURCE_DIR}/ui/src/BrandDialog.cpp ${CMAKE_SOURCE_DIR}/ui/src/BrandDialog.h ${CMAKE_SOURCE_DIR}/ui/src/DialogTitleBar.cpp ${CMAKE_SOURCE_DIR}/ui/src/DialogTitleBar.h ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.cpp ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.h ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.cpp ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.h)
    target_include_directories(tDailyToolbarNativeDrag PRIVATE ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_BINARY_DIR}/ui/include)
    target_compile_definitions(tDailyToolbarNativeDrag PRIVATE JANUS_UI_API_STATIC_DEFINE)
    target_link_libraries(tDailyToolbarNativeDrag PRIVATE janus::janus-core janus::janus-ui-kit janus::janus-base Qt6::Widgets Qt6::Svg Qt6::Test user32)
    add_test(NAME DailyToolbarNativeDrag COMMAND tDailyToolbarNativeDrag -o -,txt)
    janus_configure_test_env(DailyToolbarNativeDrag WIN32_NATIVE_QPA RUN_SERIAL TIMEOUT 30 SKIP_RETURN_CODE 77 LABELS "QtWidgetsHost;Win32Only")
endif()

# ---- Layer 1: native Cocoa QPA UI automation (physical Mac / GUI CI runner) ----
# Runs with QT_QPA_PLATFORM=cocoa; exits 77 (CTest Skipped) when no Aqua
# WindowServer console session is available. Never runs under offscreen.
if(APPLE AND NOT JANUS_HEADLESS_CORE_ONLY)
    add_executable(tMacCocoaUiAutomation MacCocoaUiAutomationTest.mm
        ${CMAKE_SOURCE_DIR}/ui/resources/janus_brand.qrc
        ${CMAKE_SOURCE_DIR}/ui/src/BrandDialog.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/BrandDialog.h
        ${CMAKE_SOURCE_DIR}/ui/src/AboutDialog.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/AboutDialog.h
        ${CMAKE_SOURCE_DIR}/ui/src/UpdateDialog.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/UpdateDialog.h
        ${CMAKE_SOURCE_DIR}/ui/src/DialogTitleBar.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/DialogTitleBar.h
        ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/BrandBadge.h
        ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/MetalBar.h
        ${CMAKE_SOURCE_DIR}/ui/src/BrandLogo.cpp
        ${CMAKE_SOURCE_DIR}/ui/src/BrandLogo.h
    )
    target_include_directories(tMacCocoaUiAutomation PRIVATE
        ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui/include
        ${CMAKE_SOURCE_DIR}/core/src ${CMAKE_SOURCE_DIR}/core/include
        ${CMAKE_SOURCE_DIR}/ui-kit/src ${CMAKE_BINARY_DIR}/ui/include)
    target_link_libraries(tMacCocoaUiAutomation PRIVATE
        janus::janus-ui janus::janus-ui-kit janus::janus-core janus::janus-base
        janus::janus-plugin-sdk janus::imgkernel
        Qt6::Widgets Qt6::Test Qt6::Concurrent Qt6::Sql Qt6::Gui Qt6::OpenGLWidgets Qt6::Svg
        "-framework AppKit" "-framework ApplicationServices")
    add_test(NAME MacCocoaUiAutomation COMMAND tMacCocoaUiAutomation)
    janus_configure_test_env(MacCocoaUiAutomation MACOS_NATIVE_QPA RUN_SERIAL TIMEOUT 300 SKIP_RETURN_CODE 77 LABELS "QtWidgetsHost;MacNativeUi")
endif()

if(WIN32)
    add_executable(tMainWindowSnapLayout MainWindowSnapLayoutTest.cpp)
    target_link_libraries(tMainWindowSnapLayout PRIVATE janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
    add_test(NAME MainWindowSnapLayout COMMAND tMainWindowSnapLayout)
    janus_configure_test_env(MainWindowSnapLayout WIN32_NATIVE_QPA RUN_SERIAL TIMEOUT 60 LABELS "QtWidgetsHost;Win32Only")
endif()

if(NOT JANUS_PLUGINS_HEADLESS)
add_executable(tMainWindowDailyEditChain MainWindowDailyEditChainTest.cpp)
target_link_libraries(tMainWindowDailyEditChain PRIVATE janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Widgets Qt6::Test)
add_dependencies(tMainWindowDailyEditChain geometry annotation mosaic)
add_test(NAME MainWindowDailyEditChain COMMAND tMainWindowDailyEditChain)
janus_configure_test_env(MainWindowDailyEditChain OFFSCREEN STDERR_LOGGING TIMEOUT 60 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
endif()

if(JANUS_HAS_TIFF)
    add_executable(tMainWindowPaging MainWindowPagingTest.cpp)
    target_link_libraries(tMainWindowPaging PRIVATE janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk TIFF::tiff Qt6::Widgets Qt6::Test)
    add_test(NAME MainWindowPaging COMMAND tMainWindowPaging)
    janus_configure_test_env(MainWindowPaging OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS "QtWidgetsHost;ThirdParty")
endif()

if(JANUS_HAS_LIBARCHIVE)
    add_executable(tArchiveMainWindowE2E ArchiveMainWindowE2ETest.cpp)
    target_link_libraries(tArchiveMainWindowE2E PRIVATE janus::janus-ui janus::janus-core janus::janus-base janus::libarchive Qt6::Widgets Qt6::Test)
    add_test(NAME ArchiveMainWindowE2E COMMAND tArchiveMainWindowE2E)
    janus_configure_test_env(ArchiveMainWindowE2E OFFSCREEN EXTRA_PATH_DIRS ${_janus_libarchive_extra_paths} LABELS "QtWidgetsHost;ThirdParty")
endif()
endif()

if(JANUS_HAS_LIBHEIF)
    add_executable(tHeifImageSource HeifImageSourceTest.cpp)
    target_include_directories(tHeifImageSource PRIVATE ${CMAKE_SOURCE_DIR}/core/src)
    target_compile_definitions(tHeifImageSource PRIVATE JANUS_TEST_FIXTURES="${CMAKE_SOURCE_DIR}/tests/fixtures/heif")
    target_link_libraries(tHeifImageSource PRIVATE janus::janus-core janus::janus-base Qt6::Test)
    add_test(NAME HeifImageSource COMMAND tHeifImageSource)
    janus_configure_test_env(HeifImageSource OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> ${_janus_libheif_extra_paths} LABELS "CoreEngine;ThirdParty")
endif()

if(JANUS_HAS_LIBJXL)
    if(MSVC)
        add_executable(tJxlImageSource "$<$<CONFIG:Debug>:${CMAKE_CURRENT_SOURCE_DIR}/JxlImageSourceDebugUnavailableTest.cpp>" "$<$<NOT:$<CONFIG:Debug>>:${CMAKE_CURRENT_SOURCE_DIR}/JxlImageSourceTest.cpp>")
        target_link_libraries(tJxlImageSource PRIVATE janus::janus-core janus::janus-base "$<$<NOT:$<CONFIG:Debug>>:janus::libjxl>" Qt6::Test)
    else()
        add_executable(tJxlImageSource JxlImageSourceTest.cpp)
        target_link_libraries(tJxlImageSource PRIVATE janus::janus-core janus::janus-base janus::libjxl Qt6::Test)
    endif()
    target_include_directories(tJxlImageSource PRIVATE ${CMAKE_SOURCE_DIR}/core/src)
    target_compile_definitions(tJxlImageSource PRIVATE JANUS_TEST_FIXTURES="${CMAKE_SOURCE_DIR}/tests/fixtures/jxl")
    add_test(NAME JxlImageSource COMMAND tJxlImageSource)
    janus_configure_test_env(JxlImageSource OFFSCREEN SKIP_RETURN_CODE 77 EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS "CoreEngine;ThirdParty")
endif()

if(JANUS_HAS_LIBRAW)
    add_executable(tRawImageSource RawImageSourceTest.cpp)
    target_link_libraries(tRawImageSource PRIVATE janus::janus-core janus::janus-base Qt6::Test)
    add_test(NAME RawImageSource COMMAND tRawImageSource)
    janus_configure_test_env(RawImageSource OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS "CoreEngine;ThirdParty")
endif()

add_executable(tTranslationManager TranslationManagerTest.cpp)
target_link_libraries(tTranslationManager PRIVATE janus::janus-base Qt6::Test)
add_test(NAME TranslationManager COMMAND tTranslationManager)
janus_configure_test_env(TranslationManager OFFSCREEN LABELS CoreEngine)

add_executable(tPerfTrace PerfTraceTest.cpp)
target_include_directories(tPerfTrace PRIVATE ${CMAKE_SOURCE_DIR}/base/src)
target_compile_definitions(tPerfTrace PRIVATE JANUS_PERF_STATIC)
target_link_libraries(tPerfTrace PRIVATE janus::perf janus-perf-core Qt6::Core Qt6::Test)
add_test(NAME PerfTrace COMMAND tPerfTrace)
janus_configure_test_env(PerfTrace OFFSCREEN LABELS CoreEngine)

add_executable(tPerfBenchmark PerfBenchmarkTest.cpp BenchUtil.h PerfBenchmarkWait.h ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/ColorAdjustEngine.cpp ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/ColorAdjustEngine.h ${CMAKE_SOURCE_DIR}/plugins/convert/src/ConvertEngine.cpp ${CMAKE_SOURCE_DIR}/plugins/convert/src/ConvertEngine.h ${CMAKE_SOURCE_DIR}/plugins/filters/src/Lut3D.cpp ${CMAKE_SOURCE_DIR}/plugins/filters/src/Lut3D.h ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicEngine.cpp ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicEngine.h)
target_include_directories(tPerfBenchmark PRIVATE ${CMAKE_SOURCE_DIR}/core/src ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src ${CMAKE_SOURCE_DIR}/plugins/convert/src ${CMAKE_SOURCE_DIR}/plugins/filters/src ${CMAKE_SOURCE_DIR}/plugins/mosaic/src)
target_link_libraries(tPerfBenchmark PRIVATE janus::janus-core janus::janus-base janus::imgkernel Qt6::Gui Qt6::Test)
if(WIN32)
    target_link_libraries(tPerfBenchmark PRIVATE Psapi)
endif()

if(NOT JANUS_HEADLESS_CORE_ONLY)
add_executable(tGuiPerfBenchmark GuiPerfBenchmark.cpp)
target_include_directories(tGuiPerfBenchmark PRIVATE ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/src)
target_link_libraries(tGuiPerfBenchmark PRIVATE janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
if(WIN32)
    target_link_libraries(tGuiPerfBenchmark PRIVATE Psapi)
endif()
endif()

add_executable(tAiPerfBenchmark AiPerfBenchmark.cpp)
target_link_libraries(tAiPerfBenchmark PRIVATE janus::ai janus::janus-base Qt6::Gui)
add_dependencies(tAiPerfBenchmark JanusAiWorker)

if(JANUS_HAS_TIFF)
    add_executable(tTiffPerfBenchmark TiffPerfBenchmark.cpp)
    target_link_libraries(tTiffPerfBenchmark PRIVATE janus::janus-core janus::janus-base TIFF::tiff Qt6::Gui)
endif()

if(NOT JANUS_HEADLESS_CORE_ONLY AND JANUS_BUILD_QT_PAINT_DIAGNOSTICS)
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

if(NOT JANUS_HEADLESS_CORE_ONLY AND JANUS_BUILD_QT_PAINT_DIAGNOSTICS)
    add_executable(tQtPaintProbeTest QtPaintProbeTest.cpp GuiWindowStackProbe.h ${_janus_compare_window_sources})
    target_include_directories(tQtPaintProbeTest PRIVATE ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include)
    target_compile_definitions(tQtPaintProbeTest PRIVATE JANUS_PERF_QT_PRIVATE_DIAGNOSTICS=1 JANUS_UI_API_STATIC_DEFINE)
    target_link_libraries(tQtPaintProbeTest PRIVATE janus::janus-core janus::janus-ui-kit janus::janus-base Qt6::WidgetsPrivate Qt6::Concurrent Qt6::Svg Qt6::Test)
    if(WIN32)
        target_link_libraries(tQtPaintProbeTest PRIVATE Psapi user32 dwmapi)
    elseif(APPLE)
        find_library(JANUS_CUPS_LIBRARY cups REQUIRED)
        target_link_libraries(tQtPaintProbeTest PRIVATE
            "-framework AppKit" "-framework Cocoa" "-framework CoreServices"
            "-framework ApplicationServices" "-framework Security" "${JANUS_CUPS_LIBRARY}")
    elseif(UNIX AND NOT JANUS_PLATFORM_HARMONY)
        find_library(JANUS_CUPS_LIBRARY cups REQUIRED)
        target_link_libraries(tQtPaintProbeTest PRIVATE "${JANUS_CUPS_LIBRARY}")
        find_package(Qt6 ${_janus_qt_min_version} QUIET COMPONENTS DBus)
        if(TARGET Qt6::DBus)
            target_link_libraries(tQtPaintProbeTest PRIVATE Qt6::DBus)
            target_compile_definitions(tQtPaintProbeTest PRIVATE JANUS_HAS_QT_DBUS=1)
        endif()
    endif()
    add_test(NAME QtPaintProbe COMMAND tQtPaintProbeTest)
    janus_configure_test_env(QtPaintProbe OFFSCREEN EXTRA_PATH_DIRS $<TARGET_FILE_DIR:janus-core> LABELS QtWidgetsHost)
endif()

if(NOT JANUS_HEADLESS_CORE_ONLY)
add_executable(tMacPlatformSpi
    MacPlatformSpiTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/keybindings/src/ShortcutBinding.cpp
    ${CMAKE_SOURCE_DIR}/plugins/keybindings/src/ShortcutBinding.h
)
target_include_directories(tMacPlatformSpi PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/plugins/keybindings/src
)
target_link_libraries(tMacPlatformSpi PRIVATE
    janus::janus-ui
    janus::janus-ui-kit
    janus::janus-core
    janus::janus-base
    janus::janus-plugin-sdk
    Qt6::Widgets
    Qt6::Test
)
add_test(NAME MacPlatformSpi COMMAND tMacPlatformSpi)
janus_configure_test_env(MacPlatformSpi OFFSCREEN LABELS QtWidgetsHost)

if(UNIX AND NOT APPLE AND NOT JANUS_PLATFORM_HARMONY)
add_executable(tLinuxPlatformSpi
    LinuxPlatformSpiTest.cpp
)
target_include_directories(tLinuxPlatformSpi PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src
)
target_link_libraries(tLinuxPlatformSpi PRIVATE
    janus::janus-ui
    janus::janus-ui-kit
    janus::janus-core
    janus::janus-base
    janus::janus-plugin-sdk
    Qt6::Widgets
    Qt6::Test
)
add_test(NAME LinuxPlatformSpi COMMAND tLinuxPlatformSpi)
janus_configure_test_env(LinuxPlatformSpi OFFSCREEN LABELS QtWidgetsHost)
add_test(NAME LinuxPlatformSpiFileReveal COMMAND tLinuxPlatformSpi fileRevealMissingAndDbusPayload)
janus_configure_test_env(LinuxPlatformSpiFileReveal OFFSCREEN LABELS QtWidgetsHost)
endif()

# ---- M3: Headless Multi-Process App Launcher E2E ----
add_executable(tAppLauncherE2E AppLauncherE2ETest.cpp)
target_compile_definitions(tAppLauncherE2E PRIVATE
    JANUS_APP_EXECUTABLE="$<TARGET_FILE:JanusPic>"
    JANUS_QT_PLUGIN_DIR="${_janus_qt_plugins_dir}")
target_link_libraries(tAppLauncherE2E PRIVATE Qt6::Core Qt6::Gui Qt6::Test)
add_dependencies(tAppLauncherE2E JanusPic)
if(TARGET JanusPicMacBundle)
    add_dependencies(tAppLauncherE2E JanusPicMacBundle)
endif()
add_test(NAME AppLauncherE2E COMMAND tAppLauncherE2E)
janus_configure_test_env(AppLauncherE2E OFFSCREEN STDERR_LOGGING RUN_SERIAL TIMEOUT 120 LABELS QtWidgetsHost)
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
            ${CMAKE_SOURCE_DIR}/ui/src/UmaImageAllocator.cpp
            ${CMAKE_SOURCE_DIR}/ui/src/UmaImageAllocator.h
            ${CMAKE_SOURCE_DIR}/ui/src/GpuProbe.cpp)
        if(WIN32)
            target_sources(${_canvas_target} PRIVATE
                ${CMAKE_SOURCE_DIR}/ui/src/platform/win/D3d11UmaProbe_win.cpp)
        elseif(APPLE)
            target_sources(${_canvas_target} PRIVATE
                ${CMAKE_SOURCE_DIR}/ui/src/platform/macos/MetalUmaTextureBridge_mac.mm)
            target_link_libraries(${_canvas_target} PRIVATE "-framework Metal")
        endif()
        if(JANUS_ENABLE_QRHI_WIDGET)
            target_compile_definitions(${_canvas_target} PRIVATE JANUS_ENABLE_QRHI_WIDGET=1)
            target_link_libraries(${_canvas_target} PRIVATE Qt6::GuiPrivate)
            qt_add_shaders(${_canvas_target} ${_canvas_target}_residency_shaders
                PREFIX "/janus/shaders" BASE "${CMAKE_SOURCE_DIR}/ui/resources/shaders"
                GLSL "300 es,330"
                HLSL "50"
                MSL "12"
                FILES "${CMAKE_SOURCE_DIR}/ui/resources/shaders/residency.vert"
                      "${CMAKE_SOURCE_DIR}/ui/resources/shaders/residency.frag")
        endif()
    endif()
endforeach()

if(WIN32)
    if(NOT JANUS_HEADLESS_CORE_ONLY)
        find_program(JANUS_POWERSHELL_EXECUTABLE NAMES pwsh powershell REQUIRED)
        add_test(NAME WindowsExecutableResources
            COMMAND "${JANUS_POWERSHELL_EXECUTABLE}" -NoProfile -ExecutionPolicy Bypass
                    -File "${CMAKE_SOURCE_DIR}/scripts/tests/test-windows-executable-resources.ps1"
                    -Executable "$<TARGET_FILE:JanusPic>"
                    -ExpectedVersion "${PROJECT_VERSION}")
        set_tests_properties(WindowsExecutableResources PROPERTIES TIMEOUT 60 LABELS "Win32Only")
    endif()
    get_property(_janus_test_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    foreach(_janus_test_target IN LISTS _janus_test_targets)
        get_target_property(_janus_test_type ${_janus_test_target} TYPE)
        if(_janus_test_type STREQUAL "EXECUTABLE")
            target_sources(${_janus_test_target} PRIVATE
                ${CMAKE_SOURCE_DIR}/app/resources/JanusPic.rc)
        endif()
    endforeach()
endif()
