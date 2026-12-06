if(JANUS_PLUGINS_HEADLESS)
    janus_add_plugin_engine(keybindings-engine
        SOURCES
            src/KeybindingsStore.cpp
            src/KeybindingsStore.h
            src/ShortcutBinding.cpp
            src/ShortcutBinding.h
        LINKS
            Qt6::Core
            Qt6::Gui
            janus::janus-plugin-sdk
            janus::janus-core
            janus::janus-base
    )
    return()
endif()

janus_add_plugin(keybindings
    ID        com.janus.keybindings
    MANIFEST  plugin.json
    SOURCES
        src/KeybindingsPlugin.cpp
        src/KeybindingsStore.cpp
        src/KeybindingsStore.h
        src/ShortcutUpdateDialog.cpp
        src/ShortcutUpdateDialog.h
        src/ShortcutBinding.cpp
        src/ShortcutBinding.h
        src/KeybindingsDialog.cpp
        src/KeybindingsDialog.h
    LINKS
        Qt6::Core
        Qt6::Widgets
        janus::janus-plugin-sdk
        janus::janus-core
        janus::janus-base
        janus::janus-ui-kit
)

# The shortcut canonicalizer is adapted from Snow under GPL; keep the notices
# beside standalone keybindings plugin artifacts as well as in the main bundle.
set(_keybindings_notices
    "${PROJECT_SOURCE_DIR}/licenses/snow-apps/GPL-3.0-or-later.txt"
    "${PROJECT_SOURCE_DIR}/licenses/snow-apps/snow_image_viewer-COPYRIGHT.txt"
    "${PROJECT_SOURCE_DIR}/licenses/snow-apps/snow_shot-COPYRIGHT.txt"
    "${PROJECT_SOURCE_DIR}/licenses/snow-apps/NOTICE.md")
set_property(TARGET keybindings APPEND PROPERTY LINK_DEPENDS
    ${_keybindings_notices} "${PROJECT_SOURCE_DIR}/LICENSE" "${PROJECT_SOURCE_DIR}/LICENSING.md")
add_custom_command(TARGET keybindings POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:keybindings>/licenses/snow-apps"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_keybindings_notices}
        "$<TARGET_FILE_DIR:keybindings>/licenses/snow-apps"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${PROJECT_SOURCE_DIR}/LICENSE"
        "$<TARGET_FILE_DIR:keybindings>/licenses/Apache-2.0.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${PROJECT_SOURCE_DIR}/LICENSING.md"
        "$<TARGET_FILE_DIR:keybindings>/LICENSING.md"
    VERBATIM)
