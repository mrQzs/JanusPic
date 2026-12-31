set(_public_headers
    include/janus/ui/ApplicationTray.h
    include/janus/ui/FileBrowserWindow.h
    include/janus/ui/GpuProbe.h
    include/janus/ui/MainWindow.h
    include/janus/ui/ScreenshotLibraryWindow.h
    include/janus/ui/ThemeService.h
    include/janus/ui/UiShellRegistry.h
)

set(_sources
    src/ApplicationTray.cpp
    src/AerialOverlay.cpp
    src/AerialOverlay.h
    src/AnimationProbe.cpp
    src/AnimationProbe.h
    src/FrameSequencePlayer.cpp
    src/FrameSequencePlayer.h
    src/AnimPlaybackController.cpp
    src/AnimPlaybackController.h
    src/WallpaperSetter.cpp
    src/WallpaperSetter.h
    src/JanusStatusBar.cpp
    src/JanusStatusBar.h
    src/SegmentedControl.cpp
    src/SegmentedControl.h
    src/ThumbSizeSelector.cpp
    src/ThumbSizeSelector.h
    src/AboutDialog.cpp
    src/AboutDialog.h
    src/BrandBadge.cpp
    src/BrandBadge.h
    src/BrandLogo.cpp
    src/BrandLogo.h
    src/BrandDialog.cpp
    src/BrandDialog.h
    src/UpdateDialog.cpp
    src/UpdateDialog.h
    src/DiagnosticsDialog.cpp
    src/DiagnosticsDialog.h
    src/DuplicateCleanerWindow.cpp
    src/DuplicateCleanerWindow.h
    src/ScreenshotLibraryWindow.cpp
    src/MetadataPrivacyDialog.cpp
    src/MetadataPrivacyDialog.h
    src/RawDevelopDialog.cpp
    src/RawDevelopDialog.h
    src/EditHistory.cpp
    src/EditHistory.h
    src/EditHistoryPanel.cpp
    src/EditHistoryPanel.h
    src/ConfirmDialog.cpp
    src/ConfirmDialog.h
    src/DialogTitleBar.cpp
    src/DialogTitleBar.h
    src/FileOpDialogs.cpp
    src/FileOpDialogs.h
    src/CanvasBanner.cpp
    src/CanvasBanner.h
    src/CanvasToast.cpp
    src/CanvasToast.h
    src/TaskCard.cpp
    src/TaskCard.h
    src/PagePill.cpp
    src/PagePill.h
    src/BookInfoCard.cpp
    src/BookInfoCard.h
    src/TitleBarHitTest.cpp
    src/TitleBarHitTest.h
    src/FindBar.cpp
    src/FindBar.h
    src/MenuBarMenu.cpp
    src/MenuBarMenu.h
    src/RatingStars.cpp
    src/RatingStars.h
    src/GpuProbe.cpp
    src/MetalBar.cpp
    src/MetalBar.h
    src/WindowControls.cpp
    src/WindowControls.h
    src/DockToggleHandle.cpp
    src/DockToggleHandle.h
    src/NavEdgeArrow.cpp
    src/NavEdgeArrow.h
    src/FullScreenBar.cpp
    src/FullScreenBar.h
    src/TrayFlyoutPanel.cpp
    src/TrayFlyoutPanel.h
    src/TrayController.cpp
    src/TrayController.h
    src/TrayLifecycleCoordinator.h
    src/GestureRecognizer.cpp
    src/GestureRecognizer.h
    src/GestureActions.cpp
    src/GestureActions.h
    src/GestureMap.cpp
    src/GestureMap.h
    src/GestureOverlay.cpp
    src/GestureOverlay.h
    src/GestureRecordDialog.cpp
    src/GestureRecordDialog.h
    src/VideoThumbQueue.cpp
    src/VideoThumbQueue.h
    src/FloatToolbar.cpp
    src/FloatToolbar.h
    src/ImageCompareRenderer.cpp
    src/ImageCompareRenderer.h
    src/ImageCropController.cpp
    src/ImageCropController.h
    src/ImageView.cpp
    src/DailyToolbarLayoutDialog.cpp
    src/DailyToolbarLayoutDialog.h
    src/PixelResidencyController.cpp
    src/PixelResidencyController.h
    src/PyramidRenderer.cpp
    src/PyramidRenderer.h
    src/ImageView.h
    src/MagnifierPanel.cpp
    src/MagnifierPanel.h
    src/ImageHistogram.cpp
    src/ImageHistogram.h
    src/InfoManagerModel.cpp
    src/InfoManagerModel.h
    src/InfoManagerDialog.cpp
    src/InfoManagerDialog.h
    src/CompareController.cpp
    src/CompareController.h
    src/CompareWindow.cpp
    src/CompareWindow.h
    src/PlaybackBar.cpp
    src/PlaybackBar.h
    src/CompareBar.cpp
    src/CompareBar.h
    src/CullStore.cpp
    src/CullStore.h
    src/CullActions.cpp
    src/CullActions.h
    src/CompareStripDelegate.cpp
    src/CompareStripDelegate.h
    src/PluginHubModel.cpp
    src/PluginHubModel.h
    src/PluginStatusPill.h
    src/PluginHubWindow.cpp
    src/PluginHubWindow.h
    src/PluginMarketWidget.cpp
    src/PluginMarketWidget.h
    src/DualPageController.cpp
    src/DualPageController.h
    src/DualPageContinuousLayout.cpp
    src/DualPageContinuousLayout.h
    src/DualPageWindow.cpp
    src/DualPageWindow.h
    src/PrintLayout.cpp
    src/PrintLayout.h
    src/PrintPreviewDialog.cpp
    src/PrintPreviewDialog.h
    src/PrintOptionsStore.cpp
    src/PrintOptionsStore.h
    src/ThumbnailLoader.cpp
    src/ThumbnailLoader.h
    src/ThumbnailModel.cpp
    src/ThumbnailModel.h
    src/SettingsDialog.cpp
    src/SettingsDialog.h
    src/ScreenshotHotkeyUtils.h
    src/SettingsForm.cpp
    src/SettingsForm.h
    src/ClipboardFileCache.cpp
    src/RhiResidencyWidget.cpp
    src/RhiResidencyWidget.h
    src/UmaImageAllocator.cpp
    src/UmaImageAllocator.h
    src/WindowGeometryPolicy.cpp
    ${PROJECT_SOURCE_DIR}/ui/include/janus/ui/ClipboardFileCache.h
    ${PROJECT_SOURCE_DIR}/ui/include/janus/ui/WindowGeometryPolicy.h
    src/WindowsOpenWithController.cpp
    ${PROJECT_SOURCE_DIR}/ui/include/janus/ui/WindowsOpenWithController.h
    src/WindowsFileExplorerController.cpp
    ${PROJECT_SOURCE_DIR}/ui/include/janus/ui/WindowsFileExplorerController.h
    src/WindowsLockScreenController.cpp
    ${PROJECT_SOURCE_DIR}/ui/include/janus/ui/WindowsLockScreenController.h
    src/WindowsShareController.cpp
    ${PROJECT_SOURCE_DIR}/ui/include/janus/ui/WindowsShareController.h
    ${PROJECT_SOURCE_DIR}/ui/include/janus/ui/DailyToolbarLayout.h
    ${PROJECT_SOURCE_DIR}/ui/include/janus/ui/UsageModes.h   # QT_TRID_NOOP 表:lupdate 只扫目标源列表
    src/FileAssociation.cpp
    src/FileAssociation.h
    src/CommandPalette.cpp
    src/CommandPalette.h
    src/CommandPaletteModel.cpp
    src/CommandPaletteModel.h
    src/StateView.cpp
    src/StateView.h
    src/SlideshowController.cpp
    src/SlideshowController.h
    src/SlideshowMusicController.cpp
    src/SlideshowMusicController.h
    src/SlideshowMusicQtBackend.cpp
    src/SlideshowWindow.cpp
    src/SlideshowWindow.h
    src/SlideshowImageLoader.cpp
    src/SlideshowImageLoader.h
    src/ImageLoadCoordinator.cpp
    src/ImageLoadCoordinator.h
    src/ViewerTabModel.cpp
    src/ViewerTabModel.h
    src/ViewerTabBar.cpp
    src/ViewerTabBar.h
    src/MainWindowImpl.h
    src/MainWindow.cpp
    src/MainWindowMenus.cpp
    src/MainWindowQuickBar.cpp
    src/MainWindowTabs.cpp
    src/MainWindowHostServices.cpp
    src/MainWindowDocument.cpp
    src/MainWindowOverlays.cpp
    src/MainWindowEditAndFileOps.cpp
    src/ThemeService.cpp
    src/BrowseModel.cpp
    src/BrowseModel.h
    src/ThumbnailGridView.cpp
    src/ThumbnailGridView.h
    src/BrowseDetailsView.cpp
    src/BrowseDetailsView.h
    src/BreadcrumbBar.cpp
    src/BreadcrumbBar.h
    src/ArchiveTreeNode.h
    src/ArchiveModeBar.cpp
    src/ArchiveModeBar.h
    src/ArchiveTreePanel.cpp
    src/ArchiveTreePanel.h
    src/FolderTreePanel.cpp
    src/FolderTreePanel.h
    src/LibraryLocationsPanel.cpp
    src/LibraryLocationsPanel.h
    src/LibraryKeywordsPanel.cpp
    src/LibraryKeywordsPanel.h
    src/LibraryFilterBar.cpp
    src/LibraryFilterBar.h
    src/FileInfoPanel.cpp
    src/FileInfoPanel.h
    src/FileBrowserWindow.cpp
    src/SimilaritySort.cpp
    src/SimilaritySort.h
    src/UpdateChecker.cpp
    src/UpdateChecker.h
    src/UpdateInstaller.cpp
    src/UpdateInstaller.h
    src/UrlImageFetcher.cpp
    src/UrlImageFetcher.h
    src/BrowseStatePage.cpp   # B5-03/05 文件浏览整页状态
    src/BrowseStatePage.h
    src/ProgressDialog.cpp    # B3-15 可取消的进度窗
    src/ProgressDialog.h
    src/UrlOpenDialog.cpp     # F11 片1:打开网络图片对话框
    src/UrlOpenDialog.h
    src/UiShellBackend.h
    src/UiShellRegistry.cpp
    src/UiShellRegistryInit.cpp
    resources/janus_theme.qrc
    resources/janus_brand.qrc
)

if(WIN32)
    list(APPEND _sources
        src/platform/win/Win32ApartmentSupport.h
        src/platform/win/D3d11UmaProbe_win.cpp
        src/platform/win/UiShellBackend_win.cpp
        src/platform/win/PaintDiagnostics_win.cpp
        src/platform/win/FileAssociation_win.cpp
        src/platform/win/HostShellService_win.cpp
        src/platform/win/ShareService_win.cpp
        src/platform/win/WallpaperService_win.cpp
        src/platform/win/WindowChromeBridge_win.cpp
        src/platform/win/TrayHostAdapter_win.cpp
        src/platform/win/AppUpdateService_win.cpp
        src/platform/win/PrinterStatusService_win.cpp
    )
elseif(APPLE)
    list(APPEND _sources
        src/platform/macos/MacHandleSupport.h
        src/platform/macos/MetalUmaTextureBridge_mac.mm
        src/platform/macos/UiShellBackend_mac.mm
        src/platform/macos/PaintDiagnostics_mac.mm
        src/platform/macos/MacWindowChrome.mm
        src/platform/macos/FileAssociation_mac.mm
        src/platform/macos/HostShellService_mac.mm
        src/platform/macos/ShareService_mac.mm
        src/platform/macos/WallpaperService_mac.mm
        src/platform/macos/TrayHostAdapter_mac.mm
        src/platform/macos/AppUpdateService_mac.mm
        src/platform/macos/PrinterStatusService_mac.mm
    )
elseif(JANUS_PLATFORM_HARMONY)
    list(APPEND _sources
        src/platform/harmony/UiShellBackend_harmony.cpp
        src/platform/harmony/PaintDiagnostics_harmony.cpp
        src/platform/harmony/UiShellStubs_harmony.cpp
    )
elseif(UNIX)
    list(APPEND _sources
        src/platform/linux/UiShellBackend_linux.cpp
        src/platform/linux/PaintDiagnostics_linux.cpp
        src/platform/linux/FileAssociation_linux.cpp
        src/platform/linux/HostShellService_linux.cpp
        src/platform/linux/ShareService_linux.cpp
        src/platform/linux/WallpaperService_linux.cpp
        src/platform/linux/WindowChromeBridge_linux.cpp
        src/platform/linux/TrayHostAdapter_linux.cpp
        src/platform/linux/AppUpdateService_linux.cpp
        src/platform/linux/PrinterStatusService_linux.cpp
    )
endif()

janus_add_module(janus-ui
    PUBLIC_HEADERS_DIR include
    SOURCES        ${_public_headers} ${_sources}
    PUBLIC_LINKS   Qt6::Widgets Qt6::Svg Qt6::Concurrent Qt6::PrintSupport janus::janus-core janus::janus-plugin-sdk janus::janus-base janus::janus-ui-kit
    PRIVATE_LINKS  Qt6::Network Qt6::OpenGLWidgets
    EXPORT_MACRO   JANUS_UI_API
    EXPORT_HEADER  janus/ui/janus_ui_export.h
)

target_compile_definitions(janus-ui PRIVATE JANUS_UI_BUILD)

if(JANUS_ENABLE_MULTIMEDIA)
    target_compile_definitions(janus-ui PRIVATE JANUS_ENABLE_MULTIMEDIA=1)
    target_link_libraries(janus-ui PRIVATE Qt6::Multimedia)
    if(MSVC)
        target_link_libraries(janus-ui PRIVATE delayimp)
        target_link_options(janus-ui PRIVATE
            "/DELAYLOAD:Qt6Multimedia$<$<CONFIG:Debug>:d>.dll")
    endif()
endif()

if(JANUS_ENABLE_QRHI_WIDGET)
    target_compile_definitions(janus-ui PRIVATE JANUS_ENABLE_QRHI_WIDGET=1)
    target_link_libraries(janus-ui PRIVATE Qt6::GuiPrivate)
    set(_janus_rhi_shader_targets "GLSL;HLSL;MSL;SPIRV")
    qt_add_shaders(janus-ui janus_residency_shaders
        PREFIX "/janus/shaders"
        BASE resources/shaders
        GLSL "300 es,330"
        HLSL "50"
        MSL "12"
        FILES resources/shaders/residency.vert resources/shaders/residency.frag
    )
endif()

# 无边框窗口:DWM 阴影/帧扩展(MainWindow::setupFramelessWindow / nativeEvent)。
# user32:片F4 设为壁纸(WallpaperSetter::applySystem 的 SystemParametersInfoW)。
# shell32:文件关联注册后 SHChangeNotify 刷新外壳(FileAssociation)。
# ole32:F34 DefaultAppProbe 经 COM(IApplicationAssociationRegistration)探测
#        当前默认应用(CoCreateInstance/CoTaskMemFree)。
# shlwapi:B11-T1 诊断页 AssocQueryStringW 取各扩展名的默认应用名。
if(WIN32)
    target_link_libraries(janus-ui PRIVATE dwmapi user32 shell32 ole32 shlwapi windowsapp wintrust crypt32 version winspool)
elseif(APPLE)
    find_library(JANUS_CUPS_LIBRARY cups REQUIRED)
    target_link_libraries(janus-ui PRIVATE
        "-framework Cocoa"
        "-framework AppKit"
        "-framework CoreServices"
        "-framework ApplicationServices"
        "-framework Metal"
        "-framework Security"
        "${JANUS_CUPS_LIBRARY}")
elseif(UNIX AND NOT JANUS_PLATFORM_HARMONY)
    find_library(JANUS_CUPS_LIBRARY cups REQUIRED)
    target_link_libraries(janus-ui PRIVATE "${JANUS_CUPS_LIBRARY}")
    find_package(Qt6 ${_janus_qt_min_version} QUIET COMPONENTS DBus)
    if(TARGET Qt6::DBus)
        target_link_libraries(janus-ui PRIVATE Qt6::DBus)
        target_compile_definitions(janus-ui PRIVATE JANUS_HAS_QT_DBUS=1)
    endif()
endif()

set(JANUS_UPDATE_PUBLISHER "JanusPic" CACHE STRING
    "Exact Authenticode signer display name accepted for official updates")
target_compile_definitions(janus-ui PRIVATE
    JANUS_UPDATE_PUBLISHER="${JANUS_UPDATE_PUBLISHER}")
