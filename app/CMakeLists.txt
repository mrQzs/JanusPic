qt_add_executable(JanusPic
    src/main.cpp
    src/CommandLine.cpp
    src/CommandLine.h
    src/AppPlatformBootstrap.h
    resources/JanusPic.qrc
)

if(WIN32)
    target_sources(JanusPic PRIVATE src/platform/win/AppPlatformBootstrap_win.cpp)
elseif(APPLE)
    target_sources(JanusPic PRIVATE src/platform/macos/AppPlatformBootstrap_mac.mm)
elseif(JANUS_PLATFORM_HARMONY)
    target_sources(JanusPic PRIVATE src/platform/harmony/AppPlatformBootstrap_harmony.cpp)
elseif(UNIX)
    target_sources(JanusPic PRIVATE src/platform/linux/AppPlatformBootstrap_linux.cpp)
endif()

# exe 图标(资源管理器/任务栏/快捷方式):多尺寸 ICO 经 .rc 编入。
# 同一 ICO 也经 qrc 供 setWindowIcon,窗口图标与 exe 图标逐帧一致。
if(WIN32)
    # Keep the shared icon-only resource usable by test executables.  Product
    # identity belongs to the application and uses the same project version
    # as --version, the installer and the Explorer provider.
    configure_file(resources/JanusPicVersion.rc.in
                   "${CMAKE_CURRENT_BINARY_DIR}/JanusPicVersion.rc" @ONLY)
    target_sources(JanusPic PRIVATE resources/JanusPic.rc
                   "${CMAKE_CURRENT_BINARY_DIR}/JanusPicVersion.rc")
endif()

set_target_properties(JanusPic PROPERTIES
    OUTPUT_NAME JanusPic
)
if(WIN32)
    set_target_properties(JanusPic PROPERTIES WIN32_EXECUTABLE TRUE)
elseif(APPLE)
    option(JANUS_MACOSX_BUNDLE "Build JanusPic as a macOS .app bundle" OFF)
    set_target_properties(JanusPic PROPERTIES
        MACOSX_BUNDLE ${JANUS_MACOSX_BUNDLE}
        MACOSX_RPATH  ON
        BUILD_RPATH   "@executable_path;@executable_path/../Frameworks"
        INSTALL_RPATH "@executable_path;@executable_path/../Frameworks"
    )
    if(JANUS_MACOSX_BUNDLE)
        set_target_properties(JanusPic PROPERTIES
            MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/resources/Info.plist.in"
            MACOSX_BUNDLE_GUI_IDENTIFIER "com.janus.JanusPic"
            MACOSX_BUNDLE_BUNDLE_NAME "JanusPic"
            MACOSX_BUNDLE_EXECUTABLE_NAME "JanusPic"
            MACOSX_BUNDLE_ICON_FILE "JanusPic.icns"
            MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
            MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        )
        set(_janus_mac_icns "${CMAKE_CURRENT_SOURCE_DIR}/resources/JanusPic.icns")
        if(EXISTS "${_janus_mac_icns}")
            target_sources(JanusPic PRIVATE "${_janus_mac_icns}")
            set_source_files_properties("${_janus_mac_icns}" PROPERTIES
                MACOSX_PACKAGE_LOCATION "Resources")
        endif()
    endif()
elseif(UNIX)
    set_target_properties(JanusPic PROPERTIES
        BUILD_RPATH_USE_ORIGIN ON
        BUILD_RPATH            "$ORIGIN"
        INSTALL_RPATH          "$ORIGIN"
    )
    if(NOT JANUS_PLATFORM_HARMONY)
        set(JANUS_DESKTOP_EXEC "JanusPic" CACHE STRING "Exec command in com.janus.JanusPic.desktop")
        set(JANUS_DESKTOP_TRYEXEC "JanusPic" CACHE STRING "TryExec command in com.janus.JanusPic.desktop")
        configure_file(resources/com.janus.JanusPic.desktop.in
                       "${CMAKE_CURRENT_BINARY_DIR}/com.janus.JanusPic.desktop" @ONLY)
        install(FILES "${CMAKE_CURRENT_BINARY_DIR}/com.janus.JanusPic.desktop"
                DESTINATION share/applications)
        install(FILES resources/januspic-mime.xml
                DESTINATION share/mime/packages
                RENAME januspic.xml)
        install(FILES "${PROJECT_SOURCE_DIR}/ui/resources/brand/logo-metal.png"
                DESTINATION share/icons/hicolor/256x256/apps
                RENAME com.janus.JanusPic.png)
    endif()
endif()

janus_apply_lto(JanusPic)   # T10.3:Release IPO/LTO(开关见顶层)

target_link_libraries(JanusPic PRIVATE
    Qt6::Widgets
    janus::janus-base
    janus::janus-plugin-sdk
    janus::janus-core
    janus::janus-ui
)

target_compile_definitions(JanusPic PRIVATE
    JANUS_VERSION="${PROJECT_VERSION}"
)

# The plugins/ subdir runs as a sibling of the .exe so the manager can find it
# at <exe-dir>/plugins/<plugin-id>/. JANUS_PLUGIN_OUTPUT_DIR already points to
# ${JANUS_RUNTIME_OUTPUT_DIR}/plugins.

# Deploy Qt runtime (Qt6Core.dll, plugins/imageformats, etc.) next to the .exe.
# T10.1:--no-system-dxc-compiler 剔除 dxcompiler.dll+dxil.dll(15.1MB)——
# 纯 QWidget raster 应用无 D3D12 RHI shader 编译面(Qt 6.10 官方开关;
# 验证:删净后重建不回位 + 真机启动冒烟,见设计 T10 §2.1)。
if(WIN32)
    add_custom_command(TARGET JanusPic POST_BUILD
        COMMAND "${JANUS_QT_ROOT}/bin/windeployqt.exe"
                --translations zh_CN
                --no-system-d3d-compiler
                --no-system-dxc-compiler
                --no-opengl-sw
                --no-quick-import
                "$<IF:$<CONFIG:Debug>,--debug,--release>"
                "$<TARGET_FILE:JanusPic>"
        COMMENT "Deploying Qt runtime next to JanusPic.exe"
        VERBATIM
    )
endif()
