# Qt Test 鍗曞厓娴嬭瘯銆傛祴璇?exe 杈撳嚭鍒?bin/<config>锛屼笌 windeployqt 閮ㄧ讲鐨?Qt DLL
# 鍙?janus-*.dll 鍚岀洰褰曪紝鏁呭叏閲忔瀯寤哄悗鍙洿鎺?ctest銆?
add_executable(tDirectoryNavigator DirectoryNavigatorTest.cpp)
target_link_libraries(tDirectoryNavigator PRIVATE
    janus::janus-core janus::janus-base Qt6::Test)
add_test(NAME DirectoryNavigator COMMAND tDirectoryNavigator)

add_executable(tRecentFiles RecentFilesTest.cpp)
target_link_libraries(tRecentFiles PRIVATE
    janus::janus-core janus::janus-base Qt6::Test)
add_test(NAME RecentFiles COMMAND tRecentFiles)

add_executable(tSingleInstanceGuard SingleInstanceGuardTest.cpp)
target_link_libraries(tSingleInstanceGuard PRIVATE
    janus::janus-base Qt6::Test Qt6::Network)   # Network:娴嬭瘯鐢ㄥ師濮?QLocalSocket 鐩磋繛
add_test(NAME SingleInstanceGuard COMMAND tSingleInstanceGuard)

function(janus_add_test_plugin target source)
    add_library(${target} MODULE "${source}")
    set_target_properties(${target} PROPERTIES
        PREFIX ""
        DEBUG_POSTFIX "")
    target_link_libraries(${target} PRIVATE
        janus::janus-plugin-sdk janus::janus-core Qt6::Core)
endfunction()

janus_add_test_plugin(tPluginCompatible fixtures/plugins/CompatiblePlugin.cpp)
janus_add_test_plugin(tPluginBadAbi fixtures/plugins/BadAbiPlugin.cpp)
janus_add_test_plugin(tPluginMissingAbi fixtures/plugins/MissingAbiPlugin.cpp)
janus_add_test_plugin(tPluginDependencyProvider fixtures/plugins/DependencyProviderPlugin.cpp)
janus_add_test_plugin(tPluginDependencyConsumer fixtures/plugins/DependencyConsumerPlugin.cpp)
janus_add_test_plugin(tPluginLifecycle fixtures/plugins/LifecyclePlugin.cpp)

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
    VERBATIM)
add_dependencies(tPluginManagerFixtures
    tPluginCompatible
    tPluginBadAbi
    tPluginMissingAbi
    tPluginDependencyProvider
    tPluginDependencyConsumer
    tPluginLifecycle)
add_dependencies(tPluginManager tPluginManagerFixtures)
add_test(NAME PluginManager COMMAND tPluginManager)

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
    # 缂栧叆 OpenCvImageSource.cpp(绉佹湁绫?DLL 涓嶅鍑?:楂樹綅娣?matToImage 鐢ㄤ緥
    # 闇€鐩存帴瀹炰緥鍖栬婧?缁曞紑 registry 閲屽叾浠栨簮瀵?TIFF 鐨勬姠鍏?,鏍峰紶缁?cv::imwrite
    # 鐩村啓,鏁呮祴璇曡嚜韬篃閾?janus::opencv(Debug 涓嬪畯缂哄腑,鐢ㄤ緥 QSKIP)銆?
    add_executable(tOpenCvImageSource OpenCvImageSourceTest.cpp
        ${CMAKE_SOURCE_DIR}/core/src/OpenCvImageSource.cpp
        ${CMAKE_SOURCE_DIR}/core/src/OpenCvImageSource.h)
    target_include_directories(tOpenCvImageSource PRIVATE ${CMAKE_SOURCE_DIR}/core/src)
    target_link_libraries(tOpenCvImageSource PRIVATE
        janus::janus-core janus::janus-base janus::opencv Qt6::Test)
    # 璇ユ祴璇曢獙璇併€孫penCV 闆嗘垚瀛樺湪銆?Debug 閰嶇疆涓?OpenCV 琚棬鎺х鐢ㄣ€?
    # 澶氶厤缃敓鎴愬櫒浠?CONFIGURATIONS 闄愬畾;鍗曢厤缃敓鎴愬櫒 CONFIGURATIONS 涓嶈
    # CMAKE_BUILD_TYPE(瑁?ctest 浼氶潤榛樿繃婊ゆ垚鍋囬槾鎬?,鏁呮寜鏋勫缓绫诲瀷娉ㄥ唽銆?
    get_property(_janus_is_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
    if(_janus_is_multi_config)
        add_test(NAME OpenCvImageSource COMMAND tOpenCvImageSource
                 CONFIGURATIONS Release RelWithDebInfo MinSizeRel)
    elseif(NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
        add_test(NAME OpenCvImageSource COMMAND tOpenCvImageSource)
    endif()
endif()

if(JANUS_HAS_LIBEXIF)
    add_executable(tImageMetadata ImageMetadataTest.cpp)
    target_link_libraries(tImageMetadata PRIVATE
        janus::janus-core janus::janus-base janus::libexif Qt6::Test)
    add_test(NAME ImageMetadata COMMAND tImageMetadata)

    # P07 瀹夊叏鍙﹀瓨涓猴細鎿﹂櫎绛栫暐锛堟摝闄ゅ叏閮?淇濈暀鎷嶆憚鍙傛暟锛? 鍘熷瓙鍐欑洏澶辫触涓嶇鏃㈡湁鐩爣銆?
    add_executable(tSafeSaver SafeSaverTest.cpp)
    target_link_libraries(tSafeSaver PRIVATE
        janus::janus-core janus::janus-base janus::libexif Qt6::Gui Qt6::Test)
    add_test(NAME SafeSaver COMMAND tSafeSaver)
endif()

# P02 鏀惰棌瀛樺偍锛氭彃浠剁鏈夌被锛岀洿鎺ョ紪璇戝叾婧愭枃浠讹紙SQLite 璺緞+sha1 鍙?key锛夈€?
add_executable(tFavoritesStore
    FavoritesStoreTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/favorites/src/FavoritesStore.cpp
    ${CMAKE_SOURCE_DIR}/plugins/favorites/src/FavoritesStore.h
)
target_include_directories(tFavoritesStore PRIVATE ${CMAKE_SOURCE_DIR}/plugins/favorites/src)
target_link_libraries(tFavoritesStore PRIVATE Qt6::Core Qt6::Sql Qt6::Test)
add_test(NAME FavoritesStore COMMAND tFavoritesStore)

# RGB 鐩存柟鍥撅紙绾绠?+ 鎺т欢锛岀紪鍏ユ簮锛沷ffscreen锛夈€?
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

# 鎵撳嵃椤甸潰閫傞厤鍑犱綍锛堢函閫昏緫锛岀紪鍏ユ簮锛沷ffscreen锛夈€?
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

# P23 鎵撳嵃宸ヤ綔鍙帮細鐗堝紡/椤垫暟/杈硅窛鑱斿姩 + 椤电爜瀵艰埅 + PDF 瀵煎嚭锛堢紪鍏ユ簮锛?
# 渚濊禆 Qt6::PrintSupport锛沷ffscreen锛夈€?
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

# P10 蹇€熷彟瀛樹负锛氬厤鍐茬獊鍛藉悕瑙ｆ瀽 + png/jpg/webp/tif 鍥涚鏍煎紡瀹為檯鍐欑洏銆?
add_executable(tQuickSaver QuickSaverTest.cpp)
target_link_libraries(tQuickSaver PRIVATE
    janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)
add_test(NAME QuickSaver COMMAND tQuickSaver)

# P10 绔埌绔細MainWindow 蹇€熷彟瀛樹负瀛愯彍鍗曪紙鍏嶅璇濇銆佸啿绐佽浣嶃€佽嚜瀹氫箟杈撳嚭鐩綍銆佺鐢ㄦ€侊級銆?
add_executable(tQuickSaveE2E QuickSaveE2ETest.cpp)
target_link_libraries(tQuickSaveE2E PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME QuickSaveE2E COMMAND tQuickSaveE2E)

# 绔埌绔細鐪熷疄 MainWindow锛屽洖褰掆€滅缉鐣ュ浘鏉￠噸缃悗蹇呴』閲嶆帓骞舵樉绀衡€濄€?
add_executable(tMainWindowThumb MainWindowThumbTest.cpp)
target_link_libraries(tMainWindowThumb PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowThumb COMMAND tMainWindowThumb)

add_executable(tMainWindowSession MainWindowSessionTest.cpp)
target_link_libraries(tMainWindowSession PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowSession COMMAND tMainWindowSession)

# B2 璺ㄥ眰鏀炬槧閫氶亾:slideshow.requested 浜嬩欢 鈫?MainWindow 璧锋斁鏄犵獥銆?
add_executable(tSlideshowRequestE2E SlideshowRequestE2ETest.cpp)
target_link_libraries(tSlideshowRequestE2E PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_test(NAME SlideshowRequestE2E COMMAND tSlideshowRequestE2E)

# C2 鐩镐技鎺掑簭:dHash/姹夋槑/璐績鑱氭嫝绾嚱鏁?GUILESS)銆?
add_executable(tSimilaritySort
    SimilaritySortTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SimilaritySort.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SimilaritySort.h
)
target_include_directories(tSimilaritySort PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tSimilaritySort PRIVATE Qt6::Gui Qt6::Test)
add_test(NAME SimilaritySort COMMAND tSimilaritySort)

# A4 妫€鏌ユ洿鏂?file:// 娓呭崟妯℃嫙绔偣(鏇撮珮鐗堟湰/鍚屼綆鐗堟湰/鎹熷潖涓庣己澶?銆?
add_executable(tUpdateChecker
    UpdateCheckerTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/UpdateChecker.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/UpdateChecker.h
)
target_include_directories(tUpdateChecker PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tUpdateChecker PRIVATE
    Qt6::Widgets Qt6::Network Qt6::Test)
add_test(NAME UpdateChecker COMMAND tUpdateChecker)

# A5 鍒犻櫎绠＄嚎:姘镐箙鍒犻櫎璺緞鐨勫鑸烦閭?娓呯┖鍥炴杩庡睆/鏃犳枃妗ｇ鐢ㄣ€?
add_executable(tDeletePipelineE2E DeletePipelineE2ETest.cpp)
target_link_libraries(tDeletePipelineE2E PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME DeletePipelineE2E COMMAND tDeletePipelineE2E)

# 涓荤晫闈㈤泦鎴?瀹氬埗鐘舵€佹爮瑁呭叆 + 缂╂斁% 鎺ョ嚎(閾?janus-ui,缁?objectName/瀛愭爣绛炬柇瑷€)銆?
add_executable(tMainWindowStatusBar MainWindowStatusBarTest.cpp)
target_link_libraries(tMainWindowStatusBar PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowStatusBar COMMAND tMainWindowStatusBar)

# 涓荤晫闈㈤泦鎴?鏌ユ壘妯″紡鍒嗘鎺т欢(鏇挎崲涓嬫媺)+ 閰嶇疆鎸佷箙鍖?鎭㈠銆?
add_executable(tMainWindowFindBar MainWindowFindBarTest.cpp)
target_link_libraries(tMainWindowFindBar PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowFindBar COMMAND tMainWindowFindBar)

# 涓荤晫闈㈤泦鎴?缂╃暐鍥惧潪鎺у埗鏉″昂瀵告杩涘櫒,鍚姩鍚屾 + 椹卞姩鐪熷疄缂╃暐鍥剧綉鏍笺€?
add_executable(tMainWindowDock MainWindowDockTest.cpp)
target_link_libraries(tMainWindowDock PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowDock COMMAND tMainWindowDock)

# 涓荤晫闈㈤泦鎴?椤舵爮鍝佺墝寰芥爣(鑿滃崟鏍忓乏瑙?绛夊畾鍒跺澹炽€?
add_executable(tMainWindowChrome MainWindowChromeTest.cpp)
target_link_libraries(tMainWindowChrome PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME MainWindowChrome COMMAND tMainWindowChrome)

add_executable(tSortingPluginUi SortingPluginUiTest.cpp)
target_link_libraries(tSortingPluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tSortingPluginUi sorting)
add_test(NAME SortingPluginUi COMMAND tSortingPluginUi)

# P11 GeometryEngine锛氭彃浠剁鏈夌函鍑芥暟锛岀洿鎺ョ紪璇戞簮鏂囦欢锛汷penCV 鍙敤鏃跺惎鐢ㄤ换鎰忚鏃嬭浆銆?
add_executable(tGeometryEngine
    GeometryEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/GeometryEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/GeometryEngine.h
)
target_include_directories(tGeometryEngine PRIVATE ${CMAKE_SOURCE_DIR}/plugins/geometry/src)
target_link_libraries(tGeometryEngine PRIVATE Qt6::Gui Qt6::Test)
if(JANUS_HAS_OPENCV)
    target_link_libraries(tGeometryEngine PRIVATE janus::opencv)   # Debug 鑷姩绂佺敤
endif()
add_test(NAME GeometryEngine COMMAND tGeometryEngine)
if(JANUS_HAS_OPENCV)
    set_tests_properties(GeometryEngine PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/opencv/bin")
else()
    set_tests_properties(GeometryEngine PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
endif()

# 瑁佸壀/鏃嬭浆宸ヤ綔鍙扮函閫昏緫妯″瀷锛氱紪璇戞ā鍨?+ 寮曟搸婧愭枃浠讹紝OpenCV 鍙敤鏃跺惎鐢ㄤ换鎰忚鍚堟垚銆?
add_executable(tCropRotateModel
    CropRotateModelTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/CropRotateModel.cpp
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/CropRotateModel.h
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/GeometryEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/GeometryEngine.h
)
target_include_directories(tCropRotateModel PRIVATE ${CMAKE_SOURCE_DIR}/plugins/geometry/src)
target_link_libraries(tCropRotateModel PRIVATE Qt6::Gui Qt6::Test)
if(JANUS_HAS_OPENCV)
    target_link_libraries(tCropRotateModel PRIVATE janus::opencv)   # Debug 鑷姩绂佺敤
endif()
add_test(NAME CropRotateModel COMMAND tCropRotateModel)
if(JANUS_HAS_OPENCV)
    set_tests_properties(CropRotateModel PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/opencv/bin")
else()
    set_tests_properties(CropRotateModel PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
endif()

# 瑁佸壀/鏃嬭浆宸ヤ綔鍙拌鍥撅細瀵硅瘽妗?+ 鐢诲竷 + 妯″瀷 + 寮曟搸婧愮洿鎺ョ紪璇戯紱椹卞姩鎺т欢鏂█妯″瀷/缁撴灉銆?
add_executable(tCropRotateDialog
    CropRotateDialogTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/CropRotateDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/CropRotateDialog.h
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/CropRotateModel.cpp
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/CropRotateModel.h
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/GeometryEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/geometry/src/GeometryEngine.h
)
target_include_directories(tCropRotateDialog PRIVATE ${CMAKE_SOURCE_DIR}/plugins/geometry/src)
target_link_libraries(tCropRotateDialog PRIVATE Qt6::Widgets Qt6::Test)
if(JANUS_HAS_OPENCV)
    target_link_libraries(tCropRotateDialog PRIVATE janus::opencv)   # Debug 鑷姩绂佺敤
endif()
add_test(NAME CropRotateDialog COMMAND tCropRotateDialog)
if(JANUS_HAS_OPENCV)
    set_tests_properties(CropRotateDialog PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/opencv/bin")
else()
    set_tests_properties(CropRotateDialog PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
endif()

# P11 鍑犱綍鍙樻崲鎻掍欢绔埌绔細瑁呰浇鐪熷疄鎻掍欢 DLL锛屾棆杞?缈昏浆/鎾ら攢/閲嶅仛缁?
# IImageEditUiService 鍍忕礌绾ф柇瑷€銆?
add_executable(tGeometryPluginUi GeometryPluginUiTest.cpp)
target_link_libraries(tGeometryPluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tGeometryPluginUi geometry)
add_test(NAME GeometryPluginUi COMMAND tGeometryPluginUi)

# P12 ResizeEngine锛氭彃浠剁鏈夌函鍑芥暟锛岀洿鎺ョ紪璇戞簮鏂囦欢锛汷penCV 鎻愪緵鎻掑€兼牳銆?
add_executable(tResizeEngine
    ResizeEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/resize/src/ResizeEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/resize/src/ResizeEngine.h
)
target_include_directories(tResizeEngine PRIVATE ${CMAKE_SOURCE_DIR}/plugins/resize/src)
target_link_libraries(tResizeEngine PRIVATE Qt6::Gui Qt6::Test)
if(JANUS_HAS_OPENCV)
    target_link_libraries(tResizeEngine PRIVATE janus::opencv)   # Debug 鑷姩绂佺敤
endif()
add_test(NAME ResizeEngine COMMAND tResizeEngine)
if(JANUS_HAS_OPENCV)
    set_tests_properties(ResizeEngine PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/opencv/bin")
else()
    set_tests_properties(ResizeEngine PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
endif()

# P22 ConvertEngine锛氭牸寮忚浆鎹?RAW 鍐叉礂寮曟搸锛岀洿鎺ョ紪璇戞簮鏂囦欢锛堜笉甯?LibRaw锛?
# 瑕嗙洊 loadRawFullSize 闄嶇骇璺緞涓庢墿灞曞悕鍒ゅ畾锛汱ibRaw 鍏ㄥ昂瀵歌В鐮佹棤 RAW
# fixture 鍙敤锛屽睘鏈鐩栫敓浜ц矾寰勨€斺€旀敼鍔?LibRaw 璋冪敤鏃堕渶浜哄伐楠岃瘉锛夈€?
add_executable(tConvertEngine
    ConvertEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/convert/src/ConvertEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/convert/src/ConvertEngine.h
)
target_include_directories(tConvertEngine PRIVATE ${CMAKE_SOURCE_DIR}/plugins/convert/src)
# 16f:寮曟搸琛岀骇褰掍竴鍖栬鍐欎笌浣嶆繁鍒嗘淳鐢?janus::core 绮惧害宸ュ叿銆?
target_link_libraries(tConvertEngine PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)
add_test(NAME ConvertEngine COMMAND tConvertEngine)
set_tests_properties(ConvertEngine PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# P19 FilterLooks锛氳璁?22 娆鹃鏍艰〃/鍒嗙被鍏冩暟鎹?棰楃矑鏆楄锛岀洿鎺ョ紪璇戞簮鏂囦欢銆?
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

# P20 BatchEngine锛氭壒澶勭悊娴佹按绾?鍛藉悕妯℃澘/鍐茬獊绛栫暐/杈撳嚭缂栫爜锛岀洿鎺ョ紪璇戞簮鏂囦欢
# 锛堟湇鍔℃寚閽堝叏绌鸿蛋闄嶇骇璺緞锛涚湡鏈嶅姟閾捐矾缁忔彃浠?DLL 鍦?UI 娴嬭瘯瑕嗙洊锛夈€?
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

# P12 缂╂斁鎻掍欢绔埌绔細瑁呰浇鐪熷疄鎻掍欢 DLL锛孖ResizeService + 瀵硅瘽妗嗗楂樿仈鍔ㄧ缉鏀俱€?
add_executable(tResizePluginUi ResizePluginUiTest.cpp)
target_link_libraries(tResizePluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tResizePluginUi resize)
add_test(NAME ResizePluginUi COMMAND tResizePluginUi)

# P20 鎵瑰鐞嗘彃浠剁鍒扮锛氳杞藉叏閮ㄦ彃浠?DLL锛堟祦姘寸嚎鏈嶅姟鏉ヨ嚜鍏勫紵鎻掍欢锛夆啋
# 闃熷垪 鈫?榛樿娴佹按绾?鈫?澶勭悊 鈫?杈撳嚭钀界洏 + 瀹屾垚璁℃暟 + 鑷姩鏀瑰悕鍐茬獊銆?
add_executable(tBatchPluginUi BatchPluginUiTest.cpp)
target_link_libraries(tBatchPluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tBatchPluginUi batch resize filters watermark frame auto-enhance)
add_test(NAME BatchPluginUi COMMAND tBatchPluginUi)

# P22 鏍煎紡杞崲鎻掍欢绔埌绔細瑁呰浇鐪熷疄鎻掍欢 DLL锛岄璁?chip 鑱斿姩 鈫?浣嶆繁闅忔牸寮?
# 鏍℃ 鈫?鍐叉礂瀵煎嚭鍐欑洏 + 閰嶆柟 sidecar銆?
add_executable(tConvertPluginUi ConvertPluginUiTest.cpp)
target_link_libraries(tConvertPluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tConvertPluginUi convert)
add_test(NAME ConvertPluginUi COMMAND tConvertPluginUi)

# P13 璋冭壊鎻掍欢绔埌绔細瑁呰浇鐪熷疄鎻掍欢 DLL锛屾粦鏉?鈫?纭搴旂敤 鈫?澶嶄綅 no-op銆?
add_executable(tColorAdjustPluginUi ColorAdjustPluginUiTest.cpp)
target_link_libraries(tColorAdjustPluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tColorAdjustPluginUi color-adjust)
add_test(NAME ColorAdjustPluginUi COMMAND tColorAdjustPluginUi)

# P13 鍒囩墖 3锛欻istogramWidget 鏄剧ず鎺т欢锛坕n-process 缂栬瘧锛屽惈 moc锛夈€?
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

# P14 鑷姩澧炲己鎻掍欢绔埌绔細瑁呰浇鐪熷疄鎻掍欢 DLL锛孖AutoEnhanceService + 鐏颁笘鐣屼腑鍜屻€?
add_executable(tAutoEnhancePluginUi AutoEnhancePluginUiTest.cpp)
target_link_libraries(tAutoEnhancePluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tAutoEnhancePluginUi auto-enhance)
add_test(NAME AutoEnhancePluginUi COMMAND tAutoEnhancePluginUi)

# P15 椹禌鍏嬫彃浠剁鍒扮锛氳杞界湡瀹炴彃浠?DLL锛屾閫夐粦鍧?+ 鎾ら攢銆?
add_executable(tMosaicPluginUi MosaicPluginUiTest.cpp)
target_link_libraries(tMosaicPluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tMosaicPluginUi mosaic)
add_test(NAME MosaicPluginUi COMMAND tMosaicPluginUi)

# P16 姘村嵃鎻掍欢绔埌绔細瑁呰浇鐪熷疄鎻掍欢 DLL锛孖WatermarkService + 鏂囧瓧姘村嵃瀵硅瘽妗嗐€?
add_executable(tWatermarkPluginUi WatermarkPluginUiTest.cpp)
target_link_libraries(tWatermarkPluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tWatermarkPluginUi watermark)
add_test(NAME WatermarkPluginUi COMMAND tWatermarkPluginUi)

# P18 杈规鎻掍欢绔埌绔細瑁呰浇鐪熷疄鎻掍欢 DLL锛孖FrameService + 瀵硅瘽妗嗗洓杈瑰姞妗嗐€?
add_executable(tFramePluginUi FramePluginUiTest.cpp)
target_link_libraries(tFramePluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tFramePluginUi frame)
add_test(NAME FramePluginUi COMMAND tFramePluginUi)

# P19 婊ら暅鎻掍欢绔埌绔細瑁呰浇鐪熷疄鎻掍欢 DLL锛孖FilterService + 婊ら暅搴撳璇濇鐏板害鍖栥€?
add_executable(tFiltersPluginUi FiltersPluginUiTest.cpp)
target_link_libraries(tFiltersPluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tFiltersPluginUi filters)
add_test(NAME FiltersPluginUi COMMAND tFiltersPluginUi)

# P20 绾㈢溂鎻掍欢绔埌绔細瑁呰浇鐪熷疄鎻掍欢 DLL锛屾閫夊幓绾?+ 鎾ら攢銆?
add_executable(tRedEyePluginUi RedEyePluginUiTest.cpp)
target_link_libraries(tRedEyePluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tRedEyePluginUi redeye)
add_test(NAME RedEyePluginUi COMMAND tRedEyePluginUi)

# P21 MagnifierWidget锛氭诞绐楁覆鏌擄紙in-process 缂栬瘧锛屽惈 moc锛夈€?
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

# P21 鏀惧ぇ闀滄彃浠剁鍒扮锛氳杞界湡瀹炴彃浠?DLL锛屽紑鍏?+ 鎸変綇宸﹂敭寮规诞绐椼€?
add_executable(tMagnifierPluginUi MagnifierPluginUiTest.cpp)
target_link_libraries(tMagnifierPluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tMagnifierPluginUi magnifier)
add_test(NAME MagnifierPluginUi COMMAND tMagnifierPluginUi)

# P21 MagnifierEngine锛氭斁澶ч暅娓叉煋锛堥€嗗悜閲囨牱 + 鍦?鏂癸級锛屾彃浠剁鏈夛紝鐩存帴缂栬瘧婧愭枃浠躲€?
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

# P20 RedEyeEngine锛氱孩鐪间慨姝ｏ紙HSV 绾㈡娴?+ 鍦嗗舰鍖哄煙锛夛紝鎻掍欢绉佹湁锛岀洿鎺ョ紪璇戞簮鏂囦欢銆?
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

# P19 Lut3D锛氭护闀滃簱 3D LUT锛?cube 瑙ｆ瀽 + 涓夌嚎鎬ф彃鍊硷級锛屾彃浠剁鏈夛紝鐩存帴缂栬瘧婧愭枃浠躲€?
add_executable(tLut3D
    Lut3DTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/filters/src/Lut3D.cpp
    ${CMAKE_SOURCE_DIR}/plugins/filters/src/Lut3D.h
)
target_include_directories(tLut3D PRIVATE ${CMAKE_SOURCE_DIR}/plugins/filters/src)
# 16g:寮曟搸琛岀骇褰掍竴鍖栬鍐欑敤 janus::core 绮惧害宸ュ叿銆?
target_link_libraries(tLut3D PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)
add_test(NAME Lut3D COMMAND tLut3D)
set_tests_properties(Lut3D PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# P18 FrameEngine锛氭彃浠剁鏈夌函鍑芥暟锛岀洿鎺ョ紪璇戞簮鏂囦欢锛堝洓杈硅竟妗?娓愬彉/caption锛夈€?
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

# P17 鏍囨敞鎻掍欢绔埌绔細瑁呰浇鐪熷疄鎻掍欢 DLL锛屾閫夌煩褰㈡爣娉?+ 鎾ら攢銆?
add_executable(tAnnotationPluginUi AnnotationPluginUiTest.cpp)
target_link_libraries(tAnnotationPluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tAnnotationPluginUi annotation)
add_test(NAME AnnotationPluginUi COMMAND tAnnotationPluginUi)

# P17 鏍囨敞鏂囨。锛氭彃浠剁鏈夌煝閲忔ā鍨?+ 鎵佸钩鍖栨覆鏌擄紝鐩存帴缂栬瘧婧愭枃浠躲€?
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

# 鏍囨敞宸ヤ綔鍙拌鍥撅細瀵硅瘽妗?+ 鐢诲竷 + 鏂囨。婧愮洿鎺ョ紪璇戯紱椹卞姩鎺т欢鏂█鐢诲竷/鏂囨。/缁撴灉銆?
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

# 鏍囨敞鐢诲竷浜や簰锛氱紪璇戠敾甯?+ 鏂囨。婧愶紱椹卞姩榧犳爣鏂█鏂囨。鍐呭锛坥ffscreen锛夈€?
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

# P16 WatermarkEngine锛氭彃浠剁鏈夌函鍑芥暟锛岀洿鎺ョ紪璇戞簮鏂囦欢锛堜節瀹牸/涓嶉€忔槑搴?骞抽摵/鏂囧瓧锛夈€?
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

# P15 MosaicEngine锛氭彃浠剁鏈夌函鍑芥暟锛岀洿鎺ョ紪璇戞簮鏂囦欢锛堝儚绱犲潡/楂樻柉/榛戝潡锛夈€?
add_executable(tMosaicEngine
    MosaicEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicEngine.h
)
target_include_directories(tMosaicEngine PRIVATE ${CMAKE_SOURCE_DIR}/plugins/mosaic/src)
# 16g:寮曟搸浣嶆繁鍒嗘淳涓庤绾ф贩鍚堢敤 janus::core 绮惧害宸ュ叿銆?
target_link_libraries(tMosaicEngine PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)
add_test(NAME MosaicEngine COMMAND tMosaicEngine)
set_tests_properties(MosaicEngine PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 椹禌鍏嬪伐浣滃彴绾€昏緫妯″瀷锛氱紪璇戞ā鍨?+ 寮曟搸婧愭枃浠讹紙绾?Qt锛屼笉渚濊禆 OpenCV锛夈€?
add_executable(tMosaicModel
    MosaicModelTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicModel.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicModel.h
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicEngine.h
)
target_include_directories(tMosaicModel PRIVATE ${CMAKE_SOURCE_DIR}/plugins/mosaic/src)
target_link_libraries(tMosaicModel PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)   # 16g:寮曟搸渚濊禆 core 绮惧害宸ュ叿
add_test(NAME MosaicModel COMMAND tMosaicModel)
set_tests_properties(MosaicModel PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 椹禌鍏嬪伐浣滃彴瑙嗗浘锛氬璇濇 + 鐢诲竷 + 妯″瀷 + 寮曟搸婧愮洿鎺ョ紪璇戯紱椹卞姩鎺т欢/榧犳爣鏂█妯″瀷/缁撴灉銆?
add_executable(tMosaicDialog
    MosaicDialogTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicDialog.h
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicModel.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicModel.h
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mosaic/src/MosaicEngine.h
)
target_include_directories(tMosaicDialog PRIVATE ${CMAKE_SOURCE_DIR}/plugins/mosaic/src)
target_link_libraries(tMosaicDialog PRIVATE janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)   # 16g:寮曟搸渚濊禆 core 绮惧害宸ュ叿
add_test(NAME MosaicDialog COMMAND tMosaicDialog)
set_tests_properties(MosaicDialog PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 鐗?0a ColorAdjustDialog 涓夋€佸姣?鎾ら攢閲嶅仛:鎻掍欢绉佹湁瀵硅瘽妗嗙洿鎺ョ紪璇戙€?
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
)
target_include_directories(tColorAdjustDialog PRIVATE ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src)
# 16e:寮曟搸/瀵硅瘽妗嗙敤 janus::core 绮惧害宸ュ叿(isDeepColor 鍒嗘淳/棰勮闄?8)銆?
target_link_libraries(tColorAdjustDialog PRIVATE janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME ColorAdjustDialog COMMAND tColorAdjustDialog)
set_tests_properties(ColorAdjustDialog PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 鐗? NavigationHistory 瀵艰埅鍘嗗彶鍙屾爤(绾ご鏂囦欢绫?銆?
add_executable(tNavigationHistory NavigationHistoryTest.cpp)
target_include_directories(tNavigationHistory PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tNavigationHistory PRIVATE Qt6::Core Qt6::Test)
add_test(NAME NavigationHistory COMMAND tNavigationHistory)
set_tests_properties(NavigationHistory PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 鐗? WatermarkDialog 鎷栨嫿寰皟(offset 鎹㈢畻/閿氱偣澶嶄綅):鎻掍欢绉佹湁瀵硅瘽妗嗙洿鎺ョ紪璇戙€?
add_executable(tWatermarkDialog
    WatermarkDialogTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/watermark/src/WatermarkDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/watermark/src/WatermarkDialog.h
    ${CMAKE_SOURCE_DIR}/plugins/watermark/src/WatermarkEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/watermark/src/WatermarkEngine.h
)
target_include_directories(tWatermarkDialog PRIVATE ${CMAKE_SOURCE_DIR}/plugins/watermark/src)
target_link_libraries(tWatermarkDialog PRIVATE janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)   # 16h
add_test(NAME WatermarkDialog COMMAND tWatermarkDialog)
set_tests_properties(WatermarkDialog PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 鐗? FilterDialog 搴曟爮(閲嶇疆鍏ㄩ儴/搴旂敤骞跺彟瀛樹负):鎻掍欢绉佹湁瀵硅瘽妗嗙洿鎺ョ紪璇戙€?
add_executable(tFilterDialog
    FilterDialogTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/filters/src/FilterDialog.cpp
    ${CMAKE_SOURCE_DIR}/plugins/filters/src/FilterDialog.h
    ${CMAKE_SOURCE_DIR}/plugins/filters/src/FilterPresets.cpp
    ${CMAKE_SOURCE_DIR}/plugins/filters/src/FilterPresets.h
)
target_include_directories(tFilterDialog PRIVATE ${CMAKE_SOURCE_DIR}/plugins/filters/src)
target_link_libraries(tFilterDialog PRIVATE Qt6::Widgets Qt6::Test)
add_test(NAME FilterDialog COMMAND tFilterDialog)
set_tests_properties(FilterDialog PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# P14 AutoEnhanceEngine锛氭彃浠剁鏈夌函鍑芥暟锛岀洿鎺ョ紪璇戞簮鏂囦欢锛堢伆涓栫晫/Retinex/CLAHE锛夈€?
add_executable(tAutoEnhanceEngine
    AutoEnhanceEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/auto-enhance/src/AutoEnhanceEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/auto-enhance/src/AutoEnhanceEngine.h
)
target_include_directories(tAutoEnhanceEngine PRIVATE ${CMAKE_SOURCE_DIR}/plugins/auto-enhance/src)
target_link_libraries(tAutoEnhanceEngine PRIVATE Qt6::Gui Qt6::Test)
if(JANUS_HAS_OPENCV)
    target_link_libraries(tAutoEnhanceEngine PRIVATE janus::opencv)   # Debug 鑷姩绂佺敤
endif()
add_test(NAME AutoEnhanceEngine COMMAND tAutoEnhanceEngine)
if(JANUS_HAS_OPENCV)
    set_tests_properties(AutoEnhanceEngine PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/opencv/bin")
else()
    set_tests_properties(AutoEnhanceEngine PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
endif()

# P13 鍒囩墖 3锛欻istogram 鍒嗛€氶亾鐩存柟鍥撅紙绾嚱鏁帮級銆?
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

# P13 ColorAdjustEngine锛氭彃浠剁鏈夌函鍑芥暟锛岀洿鎺ョ紪璇戞簮鏂囦欢锛圠UT 璋冭壊绠＄嚎锛夈€?
add_executable(tColorAdjustEngine
    ColorAdjustEngineTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/ColorAdjustEngine.cpp
    ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src/ColorAdjustEngine.h
)
target_include_directories(tColorAdjustEngine PRIVATE ${CMAKE_SOURCE_DIR}/plugins/color-adjust/src)
# 16e:寮曟搸 16-bit 鍒嗘淳鐢?janus::core 绮惧害宸ュ叿(isDeepColor/toWorkingFormat)銆?
target_link_libraries(tColorAdjustEngine PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)
add_test(NAME ColorAdjustEngine COMMAND tColorAdjustEngine)
set_tests_properties(ColorAdjustEngine PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# P08 KeybindingsStore锛氭彃浠剁鏈夌被锛岀洿鎺ョ紪璇戝叾婧愭枃浠讹紙瑕嗙洊/鍐茬獊/JSON/棰勮锛夈€?
add_executable(tKeybindingsStore
    KeybindingsStoreTest.cpp
    ${CMAKE_SOURCE_DIR}/plugins/keybindings/src/KeybindingsStore.cpp
    ${CMAKE_SOURCE_DIR}/plugins/keybindings/src/KeybindingsStore.h
)
target_include_directories(tKeybindingsStore PRIVATE ${CMAKE_SOURCE_DIR}/plugins/keybindings/src)
target_link_libraries(tKeybindingsStore PRIVATE
    janus::janus-plugin-sdk janus::janus-base Qt6::Core Qt6::Test)
add_test(NAME KeybindingsStore COMMAND tKeybindingsStore)
set_tests_properties(KeybindingsStore PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")

# 鍛戒护娉ㄥ唽琛?娉ㄩ攢閫氱煡濂戠害(UI 灞傛嵁姝ゆ竻鐞嗚彍鍗曢」,鎻掍欢鍗歌浇涓嶆畫鐣?銆?
add_executable(tCommandRegistry CommandRegistryTest.cpp)
target_link_libraries(tCommandRegistry PRIVATE
    janus::janus-plugin-sdk Qt6::Core Qt6::Test)
add_test(NAME CommandRegistry COMMAND tCommandRegistry)
set_tests_properties(CommandRegistry PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")

# P08 鍒囩墖 1锛氬懡浠ゅ揩鎹烽敭鐨勯厤缃鐩栦笌 keybindings.changed 鎬荤嚎閲嶇粦銆?
add_executable(tKeybindingsCore KeybindingsCoreTest.cpp)
target_link_libraries(tKeybindingsCore PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_test(NAME KeybindingsCore COMMAND tKeybindingsCore)

# P08 蹇嵎閿鐞嗗櫒绔埌绔細瑁呰浇鐪熷疄鎻掍欢 DLL锛岃鐩栨敼閿簲鐢ㄤ笌鍐茬獊鎷掔粷銆?
add_executable(tKeybindingsPluginUi KeybindingsPluginUiTest.cpp)
target_link_libraries(tKeybindingsPluginUi PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_dependencies(tKeybindingsPluginUi keybindings favorites)
add_test(NAME KeybindingsPluginUi COMMAND tKeybindingsPluginUi)

# P02 鏀惰棌鎻掍欢绔埌绔細瑁呰浇鐪熷疄鎻掍欢 DLL锛岃鐩?F 閿?toggle 涓庢敹钘忓す瀵硅瘽妗嗐€?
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

# AerialOverlay 鏄?ui/src 绉佹湁绫伙紝鍗曟祴鐩存帴缂栬瘧鍏舵簮鏂囦欢锛岄伩鍏嶅澶栨毚闇层€?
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

# ImageView 鍚屼负 ui/src 绉佹湁绫伙紝鍗曟祴鐩存帴缂栬瘧鍏舵簮鏂囦欢锛堣繛甯?AerialOverlay 渚濊禆锛夈€?
add_executable(tImageViewOrientation
    ImageViewOrientationTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.h
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.h
)
target_include_directories(tImageViewOrientation PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/core/include
    ${CMAKE_SOURCE_DIR}/plugin-sdk/include)
target_link_libraries(tImageViewOrientation PRIVATE janus::janus-core Qt6::Widgets Qt6::Test)
add_test(NAME ImageViewOrientation COMMAND tImageViewOrientation)

# A1 16-bit 绠＄嚎(16d)路 楂樹綅娣卞抚銆屾簮淇濈暀銆佹樉绀洪檷 8銆?璁捐 D5)銆?
add_executable(tImageViewDeepColor
    ImageViewDeepColorTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.h
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.h
)
target_include_directories(tImageViewDeepColor PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/core/include
    ${CMAKE_SOURCE_DIR}/plugin-sdk/include)
target_link_libraries(tImageViewDeepColor PRIVATE janus::janus-core Qt6::Widgets Qt6::Test)
add_test(NAME ImageViewDeepColor COMMAND tImageViewDeepColor)

# 鐢诲竷鑸炲彴搴曡壊闅忎富棰橈紙Stage 浠ょ墝锛夛紱鍋?IThemeService 娉ㄥ叆锛孏UILESS-ish銆?
add_executable(tImageViewTheme
    ImageViewThemeTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.h
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.h
)
target_include_directories(tImageViewTheme PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/core/include
    ${CMAKE_SOURCE_DIR}/plugin-sdk/include)
target_link_libraries(tImageViewTheme PRIVATE janus::janus-core Qt6::Widgets Qt6::Test)
add_test(NAME ImageViewTheme COMMAND tImageViewTheme)

# P05 棰滆壊鎷惧彇鍣細鍙栬壊妯″紡鍒囨崲銆佸儚绱犺鍙栥€佹棆杞?缈昏浆鍚庡潗鏍囬€嗗彉鎹€?
add_executable(tImageViewColorPicker
    ImageViewColorPickerTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.h
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.h
)
target_include_directories(tImageViewColorPicker PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/core/include
    ${CMAKE_SOURCE_DIR}/plugin-sdk/include)
target_link_libraries(tImageViewColorPicker PRIVATE janus::janus-core Qt6::Widgets Qt6::Test)
add_test(NAME ImageViewColorPicker COMMAND tImageViewColorPicker)

# 鍔ㄧ敾 GIF/WebP锛歴etMovie() 鎺ョ QMovie锛屽抚鏇存柊缁忔湞鍚戝彉鎹㈠悗鍒锋柊 pixmap銆?
add_executable(tImageViewAnimation
    ImageViewAnimationTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.h
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.h
)
target_include_directories(tImageViewAnimation PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/core/include
    ${CMAKE_SOURCE_DIR}/plugin-sdk/include)
target_link_libraries(tImageViewAnimation PRIVATE janus::janus-core Qt6::Widgets Qt6::Test)
add_test(NAME ImageViewAnimation COMMAND tImageViewAnimation)

# P11 鍒囩墖 3锛欼mageView 浜や簰寮忚鍓湀閫夛紙鎷栨嫿鐭╁舰/姣斾緥閿佸畾/Esc 鍙栨秷/鏃嬭浆閫嗘槧灏勶級銆?
add_executable(tImageViewCrop
    ImageViewCropTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.h
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.h
)
target_include_directories(tImageViewCrop PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/core/include
    ${CMAKE_SOURCE_DIR}/plugin-sdk/include)
target_link_libraries(tImageViewCrop PRIVATE janus::janus-core Qt6::Widgets Qt6::Test)
add_test(NAME ImageViewCrop COMMAND tImageViewCrop)

# P13 瑙嗗浘閿佸畾锛氬垏鍥句繚鎸佺缉鏀?骞崇Щ锛堥攣瀹氱缉鏀俱€佷繚鎸佸钩绉汇€侀鍥鹃粯璁ょ瓥鐣ャ€佸姩鐢诲悓姝ワ級銆?
add_executable(tImageViewLock
    ImageViewLockTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageView.h
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.h
)
target_include_directories(tImageViewLock PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/core/include
    ${CMAKE_SOURCE_DIR}/plugin-sdk/include)
target_link_libraries(tImageViewLock PRIVATE janus::janus-core Qt6::Widgets Qt6::Test)
add_test(NAME ImageViewLock COMMAND tImageViewLock)

# 绔埌绔細MainWindow + ImageView 鐪熷疄璺緞锛屽洖褰掓诞灞傛樉闅?/ 鐐瑰嚮涓績鍖?/ 鍒囨崲 / 鎸佷箙鍖栥€?
add_executable(tAerialOverlayE2E AerialOverlayE2ETest.cpp)
target_link_libraries(tAerialOverlayE2E PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME AerialOverlayE2E COMMAND tAerialOverlayE2E)

# 绔埌绔細MainWindow 鐪熷疄 QFileSystemWatcher 璺緞锛岃鐩栧閮ㄥ鍒?褰撳墠鍒犻櫎鑷姩璺抽偦灞呫€?
add_executable(tFileWatcherE2E FileWatcherE2ETest.cpp)
target_link_libraries(tFileWatcherE2E PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME FileWatcherE2E COMMAND tFileWatcherE2E)

# UI 涓婚鍦板熀 路 oklch 鈫?sRGB 绾浆鎹€?
add_executable(tOklchColor OklchColorTest.cpp)
target_link_libraries(tOklchColor PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)
add_test(NAME OklchColor COMMAND tOklchColor)
set_tests_properties(OklchColor PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")

# A1 16-bit 绠＄嚎(16a)路 鍐呮牳绮惧害宸ュ叿:浣嶆繁鍒ゅ畾/宸ヤ綔鏍煎紡/琛岀骇褰掍竴鍖栬鍐欍€?
add_executable(tPrecision PrecisionTest.cpp)
target_link_libraries(tPrecision PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)
add_test(NAME Precision COMMAND tPrecision)
set_tests_properties(Precision PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")

# A1 16-bit 绠＄嚎(16c)路 楂樹綅娣辨簮鍥哄寲:PNG16 淇濅綅娣?+ 婧愪紭鍏堢骇(涓嶈惤 OpenCV 鍏滃簳闄?8)銆?
add_executable(tDeepColorSource DeepColorSourceTest.cpp)
target_link_libraries(tDeepColorSource PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)
add_test(NAME DeepColorSource COMMAND tDeepColorSource)
set_tests_properties(DeepColorSource PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")

# UI 涓婚鍦板熀 路 璺ㄦā鍧楁灇涓句笌鎺ュ彛璇嶆眹锛坔eader-only锛夈€?
add_executable(tThemeTypes ThemeTypesTest.cpp)
target_link_libraries(tThemeTypes PRIVATE janus::janus-plugin-sdk Qt6::Gui Qt6::Test)
add_test(NAME ThemeTypes COMMAND tThemeTypes)
set_tests_properties(ThemeTypes PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")

# UI 涓婚鍦板熀 路 璁捐 token 琛紙oklch 瀛楅潰閲?鈫?sRGB锛夈€?
add_executable(tThemeTokens ThemeTokensTest.cpp)
target_link_libraries(tThemeTokens PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)
add_test(NAME ThemeTokens COMMAND tThemeTokens)
set_tests_properties(ThemeTokens PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")

# Qt6Test(d).dll 涓嶉殢 app 鐨?windeployqt 閮ㄧ讲锛涙妸 Qt bin 鍔犺繘鍚勬祴璇?PATH锛屼娇 ctest 鑷寘鍚€?
set_tests_properties(DirectoryNavigator RecentFiles PluginManager CrashHandler FrameCache DocumentSession PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")

# QSQLITE 椹卞姩浠?QT_PLUGIN_PATH/sqldrivers 鍔犺浇銆?
set_tests_properties(FavoritesStore PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

if(JANUS_HAS_TIFF)
    set_tests_properties(TiffImageSource PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
endif()

if(JANUS_HAS_LIBRAW)
    set_tests_properties(RawImageSource PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
endif()

if(JANUS_HAS_OPENCV AND TEST OpenCvImageSource)   # 鍗曢厤缃?Debug 涓嬫湭娉ㄥ唽
    set_tests_properties(OpenCvImageSource PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/opencv/bin")
endif()

if(JANUS_HAS_LIBEXIF)
    set_tests_properties(ImageMetadata PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
    set_tests_properties(SafeSaver PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
endif()

# 鏋勯€?QApplication 鐨勬祴璇曠敤 offscreen 骞冲彴銆?
set_tests_properties(MainWindowThumb MainWindowSession MainWindowStatusBar MainWindowFindBar MainWindowDock MainWindowChrome SortingPluginUi FavoritesPluginUi KeybindingsCore KeybindingsPluginUi GeometryPluginUi ResizePluginUi ConvertPluginUi BatchPluginUi ColorAdjustPluginUi AutoEnhancePluginUi MosaicPluginUi WatermarkPluginUi AnnotationPluginUi FramePluginUi FiltersPluginUi RedEyePluginUi MagnifierPluginUi HistogramWidget MagnifierWidget AerialOverlay AerialOverlayE2E FileWatcherE2E ImageViewOrientation ImageViewAnimation ImageViewColorPicker ImageViewCrop ImageViewTheme QuickSaver QuickSaveE2E PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# UI 涓婚鍦板熀 路 QSS 鐢熸垚 + QPalette 鏋勫缓锛堟瀯閫?QApplication锛屾晠 offscreen锛夈€?
add_executable(tThemeStyleSheet ThemeStyleSheetTest.cpp)
target_link_libraries(tThemeStyleSheet PRIVATE
    janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME ThemeStyleSheet COMMAND tThemeStyleSheet)
set_tests_properties(ThemeStyleSheet PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# UI 涓婚鍦板熀 路 ThemeService 闆嗘垚锛堥摼鎺?janus-ui锛宱ffscreen QApplication锛夈€?
add_executable(tThemeService ThemeServiceTest.cpp)
target_link_libraries(tThemeService PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_test(NAME ThemeService COMMAND tThemeService)
set_tests_properties(ThemeService PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 鐗?銆屼竴浣撲袱闈€嵚?缂栬緫瀵硅瘽妗嗗彲瑙佹湡鍝佺孩 accent(adoptEditorDialog 闆嗘垚)銆?
add_executable(tEditorAccent EditorAccentTest.cpp)
target_link_libraries(tEditorAccent PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_test(NAME EditorAccent COMMAND tEditorAccent)
set_tests_properties(EditorAccent PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# UI 涓婚鍦板熀 路 澶栬鑿滃崟绔埌绔紙鐪熷疄 MainWindow 鍒囨繁鑹诧級銆?
add_executable(tThemeToggleE2E ThemeToggleE2ETest.cpp)
target_link_libraries(tThemeToggleE2E PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_test(NAME ThemeToggleE2E COMMAND tThemeToggleE2E)
set_tests_properties(ThemeToggleE2E PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# UI 涓婚鍦板熀 路 鍐呭祵璁捐瀛椾綋璧勬簮鍔犺浇锛坅ddApplicationFontFromData 鍦?offscreen 鍙敤锛夈€?
add_executable(tThemeFonts ThemeFontsTest.cpp)
target_link_libraries(tThemeFonts PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_test(NAME ThemeFonts COMMAND tThemeFonts)
set_tests_properties(ThemeFonts PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 鏂囦欢娴忚 路 ThumbnailGridView 铏氭嫙鍖栫綉鏍煎嚑浣曪紙缂栧叆婧?+ ThumbnailLoader/BrowseModel 鐩存帴缂栬瘧锛夈€?
add_executable(tThumbnailGridView
    ThumbnailGridViewTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailGridView.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailGridView.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrowseModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrowseModel.h
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailLoader.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailLoader.h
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
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/opencv/bin")

# 鏂囦欢娴忚 路 BrowseDetailsView 璇︽儏瑙嗗浘锛堢紪鍏ユ簮 + 澶嶇敤 BrowseModel锛夈€?
add_executable(tBrowseDetailsView
    BrowseDetailsViewTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrowseDetailsView.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrowseDetailsView.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrowseModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrowseModel.h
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
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/opencv/bin")

# 鏂囦欢娴忚 路 FileBrowserWindow E2E锛堢紪鍏ョ獥鍙?+ 鍏ㄩ儴娴忚閮ㄤ欢婧愶紱涓拰瀵煎嚭瀹?涓嶉摼 janus-ui锛夈€?
add_executable(tFileBrowserWindowE2E
    FileBrowserWindowE2ETest.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/FileBrowserWindow.h
    ${CMAKE_SOURCE_DIR}/ui/src/FileBrowserWindow.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailGridView.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailGridView.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrowseDetailsView.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrowseDetailsView.h
    ${CMAKE_SOURCE_DIR}/ui/src/BreadcrumbBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BreadcrumbBar.h
    ${CMAKE_SOURCE_DIR}/ui/src/FolderTreePanel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FolderTreePanel.h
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
)
target_compile_definitions(tFileBrowserWindowE2E PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_include_directories(tFileBrowserWindowE2E PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui/include
    ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_BINARY_DIR}/ui/include)
target_link_libraries(tFileBrowserWindowE2E PRIVATE
    janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Concurrent Qt6::Svg Qt6::Test)
add_test(NAME FileBrowserWindowE2E COMMAND tFileBrowserWindowE2E)
set_tests_properties(FileBrowserWindowE2E PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/opencv/bin")

# 鏂囦欢娴忚 路 BrowseModel 鏁版嵁寮曟搸锛堝唴閮?ui 绫伙紝缂栧叆娴嬭瘯 exe锛涢渶鍥惧儚婧?DLL 鍦?PATH锛夈€?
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
add_test(NAME BrowseModel COMMAND tBrowseModel)
set_tests_properties(BrowseModel PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/opencv/bin")

# 鏂囦欢娴忚 路 BreadcrumbBar 闈㈠寘灞戯紙鍐呴儴 ui 绫伙紝缂栧叆娴嬭瘯 exe锛夈€?
add_executable(tBreadcrumbBar
    BreadcrumbBarTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BreadcrumbBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BreadcrumbBar.h
)
target_include_directories(tBreadcrumbBar PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tBreadcrumbBar PRIVATE Qt6::Widgets Qt6::Test)
add_test(NAME BreadcrumbBar COMMAND tBreadcrumbBar)
set_tests_properties(BreadcrumbBar PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 鏂囦欢娴忚 路 FolderTreePanel 鏂囦欢澶归潰鏉匡紙鍐呴儴 ui 绫伙紝缂栧叆娴嬭瘯 exe锛夈€?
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

# 鏂囦欢娴忚 路 FileInfoPanel 淇℃伅闈㈡澘锛堝唴閮?ui 绫?+ BrowseModel锛涢渶鍥惧儚婧?DLL 鍦?PATH 鍙?EXIF锛夈€?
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
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/opencv/bin")

# 璁剧疆瀵硅瘽妗嗭紙缂栧叆婧?+ CoreContext + FakeThemeService锛沷ffscreen锛夈€?
add_executable(tSettingsDialog
    SettingsDialogTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SettingsDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SettingsDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/UpdateChecker.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/UpdateChecker.h
)
target_include_directories(tSettingsDialog PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/include)
target_link_libraries(tSettingsDialog PRIVATE
    janus::janus-core janus::janus-base Qt6::Widgets Qt6::Network Qt6::Test)
add_test(NAME SettingsDialog COMMAND tSettingsDialog)
set_tests_properties(SettingsDialog PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

# 鍛戒护闈㈡澘锛堢函閫昏緫 + 瑙嗗浘锛岀紪鍏ユ簮锛沷ffscreen锛夈€?
add_executable(tCommandPalette
    CommandPaletteTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CommandPaletteModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CommandPaletteModel.h
    ${CMAKE_SOURCE_DIR}/ui/src/CommandPalette.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CommandPalette.h
)
target_include_directories(tCommandPalette PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/include)
target_link_libraries(tCommandPalette PRIVATE
    janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME CommandPalette COMMAND tCommandPalette)
set_tests_properties(CommandPalette PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

# 鐘舵€佽鍥撅紙娆㈣繋/鍔犺浇/閿欒锛岀紪鍏ユ簮 + CoreContext + FakeThemeService锛沷ffscreen锛夈€?
add_executable(tStateView
    StateViewTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/StateView.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/StateView.h
)
target_include_directories(tStateView PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/include)
target_link_libraries(tStateView PRIVATE
    janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME StateView COMMAND tStateView)
set_tests_properties(StateView PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

# 鑷粯绐楀彛鎺у埗:缂栬瘧鎺т欢 + 鍥炬爣搴撴簮,鏂█淇″彿/鐘舵€?鍥炬爣/鑷€傚簲(offscreen)銆?
add_executable(tWindowControls
    WindowControlsTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/WindowControls.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/WindowControls.h
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h
)
target_include_directories(tWindowControls PRIVATE ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_BINARY_DIR}/ui/include)
target_compile_definitions(tWindowControls PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_link_libraries(tWindowControls PRIVATE Qt6::Widgets Qt6::Svg Qt6::Test)
add_test(NAME WindowControls COMMAND tWindowControls)
set_tests_properties(WindowControls PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 鐭㈤噺鍥炬爣搴?鐩存帴缂栬瘧婧愭枃浠?鏂█娓叉煋/鐫€鑹?鍦ㄥ唽(offscreen)銆?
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

# 绐楀彛鎮诞宸ュ叿鏍?鐩存帴缂栬瘧婧愭枃浠?鏂█鎸夐挳/淇″彿/鎷栨嫿閽冲埗/澶嶄綅/姣斾緥璁板繂/鑷€傚簲(offscreen)銆?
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

# 鍏ㄥ睆鎮诞鎺у埗鏉?鐩存帴缂栬瘧婧愭枃浠?鏂█鎸夐挳/鍥炬爣/椤电爜/淇″彿/鑷€傚簲(offscreen)銆?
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

# 鍝佺墝寰芥爣:鐩存帴缂栬瘧婧愭枃浠?鏂█瀛楁爣銆乴ogo 鑷€傚簲涓庡搧鐗屽浘娓叉煋(offscreen)銆?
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

# 缂╃暐鍥惧ぇ灏忔杩涘櫒:鐩存帴缂栬瘧婧愭枃浠?椹卞姩 API 鏂█閽冲埗/姝ヨ繘/淇″彿/杈圭晫/鑷€傚簲(offscreen)銆?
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

# 鍒嗘鎺т欢:鐩存帴缂栬瘧婧愭枃浠?椹卞姩 API 鏂█閫変腑/淇″彿/浜掓枼/鑷€傚簲(offscreen)銆?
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

# 瀹氬埗鐘舵€佹爮鎺т欢:鐩存帴缂栬瘧婧愭枃浠?椹卞姩 API 鏂█璇诲嚭鏍煎紡涓庤壊鏉胯嚜閫傚簲(offscreen)銆?
add_executable(tJanusStatusBar
    JanusStatusBarTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/JanusStatusBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/JanusStatusBar.h
)
target_include_directories(tJanusStatusBar PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tJanusStatusBar PRIVATE Qt6::Widgets Qt6::Test)
add_test(NAME JanusStatusBar COMMAND tJanusStatusBar)
set_tests_properties(JanusStatusBar PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")

# 骞荤伅鐗囨帶鍒跺櫒锛堢函閫昏緫锛岀紪鍏ユ簮锛沷ffscreen锛夈€?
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

# 骞荤伅鐗囩獥鍙ｏ紙鍛堢幇鍐掔儫锛岀紪鍏ユ簮 + 鎺у埗鍣?+ CoreContext builtin sources锛沷ffscreen锛夈€?
add_executable(tSlideshowWindow
    SlideshowWindowTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowWindow.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowWindow.h
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowController.h
    ${CMAKE_SOURCE_DIR}/ui/src/IconRepository.cpp
    ${CMAKE_SOURCE_DIR}/ui/include/janus/ui/IconRepository.h
)
target_compile_definitions(tSlideshowWindow PRIVATE JANUS_UI_API_STATIC_DEFINE)
target_include_directories(tSlideshowWindow PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui/include
    ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_BINARY_DIR}/ui/include)
target_link_libraries(tSlideshowWindow PRIVATE
    janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Svg Qt6::Test)
add_test(NAME SlideshowWindow COMMAND tSlideshowWindow)
set_tests_properties(SlideshowWindow PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/opencv/bin")

# 淇℃伅涓庣鐞?路 绾嚱鏁版ā鍨嬶紙灞炴€у垎缁?鍘嗗彶鍒嗘《/鎻掍欢鍒?tier锛涙棤 widget锛孏UILESS锛夈€?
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

# 淇℃伅涓庣鐞?路 缁熶竴瀵硅瘽妗嗭紙杞?+ 鍫嗗彔涓夐〉锛涚紪鍏ユ簮 + 妯″瀷 + 鐩存柟鍥撅紱offscreen锛夈€?
add_executable(tInfoManagerDialog
    InfoManagerDialogTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/InfoManagerDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/InfoManagerDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/InfoManagerModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/InfoManagerModel.h
    ${CMAKE_SOURCE_DIR}/ui/src/ImageHistogram.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageHistogram.h
)
target_include_directories(tInfoManagerDialog PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/include)
target_link_libraries(tInfoManagerDialog PRIVATE
    janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Widgets Qt6::Test)
add_test(NAME InfoManagerDialog COMMAND tInfoManagerDialog)
set_tests_properties(InfoManagerDialog PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")

# 瀵规瘮閫夌墖 路 鎺у埗鍣?+ 绐楁牸鍑犱綍锛堢函閫昏緫锛孏UILESS锛夈€?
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

# 瀵规瘮閫夌墖 路 绐楀彛鍐掔儫锛堢紪鍏ユ簮 + 鎺у埗鍣?+ ThumbnailModel/Loader + CoreContext builtin sources锛沷ffscreen锛夈€?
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
)
target_include_directories(tCompareWindow PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_SOURCE_DIR}/base/include)
target_link_libraries(tCompareWindow PRIVATE
    janus::janus-core janus::janus-base Qt6::Widgets Qt6::Concurrent Qt6::Test)
add_test(NAME CompareWindow COMMAND tCompareWindow)
set_tests_properties(CompareWindow PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/opencv/bin")

# 瀵规瘮閫夌墖 路 瑁佸喅瀛樺偍锛堟寔涔呭寲閫昏緫锛涚湡瀹?ConfigStore锛孏UILESS锛夈€?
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

# 瀵规瘮閫夌墖 路 鎵归噺鎿嶄綔锛堢函 planner 娉ㄥ叆 exists + 钖?executor 鐪熷疄 FS via QTemporaryDir锛汫UILESS锛夈€?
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

# 鎻掍欢涓績 路 绾嚱鏁版ā鍨嬶紙kind/鐘舵€?鎶曞奖/瑙嗗浘杩囨护/鎼滅储/tier 鍒嗙粍/缁熻锛汫UILESS锛夈€?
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

# 鍙岄〉妯″紡 路 鎺у埗鍣紙閰嶅/缈婚〉/鏂瑰悜绾€昏緫锛孏UILESS锛夈€?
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

# 鍙岄〉妯″紡 路 绐楀彛锛堢紪鍏ユ簮 + 鎺у埗鍣?+ CoreContext builtin sources锛沷ffscreen锛夈€?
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
    janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME DualPageWindow COMMAND tDualPageWindow)
set_tests_properties(DualPageWindow PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/opencv/bin")

# 鎻掍欢涓績 路 绐楀彛锛堢紪鍏ユ簮 + 妯″瀷锛汧akePluginManager 娉ㄥ叆锛沷ffscreen锛夈€?
add_executable(tPluginHubWindow
    PluginHubWindowTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PluginHubWindow.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PluginHubWindow.h
    ${CMAKE_SOURCE_DIR}/ui/src/PluginHubModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/PluginHubModel.h
)
target_include_directories(tPluginHubWindow PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/include ${CMAKE_SOURCE_DIR}/base/include)
target_link_libraries(tPluginHubWindow PRIVATE
    janus::janus-core janus::janus-base janus::janus-plugin-sdk Qt6::Widgets Qt6::Test)
add_test(NAME PluginHubWindow COMMAND tPluginHubWindow)
set_tests_properties(PluginHubWindow PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
