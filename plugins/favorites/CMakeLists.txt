if(JANUS_PLUGINS_HEADLESS)
    janus_add_plugin_engine(favorites-engine
        SOURCES
            src/FavoritesStore.cpp
            src/FavoritesStore.h
        LINKS
            Qt6::Core
            Qt6::Gui
            Qt6::Sql
            janus::janus-plugin-sdk
            janus::janus-core
            janus::janus-base
    )
    return()
endif()

janus_add_plugin(favorites
    ID        com.janus.favorites
    MANIFEST  plugin.json
    SOURCES
        src/FavoritesPlugin.cpp
        src/FavoritesStore.cpp
        src/FavoritesStore.h
        src/FavoritesDialog.cpp
        src/FavoritesDialog.h
    LINKS
        Qt6::Core
        Qt6::Concurrent
        Qt6::Widgets
        Qt6::Sql
        janus::janus-plugin-sdk
        janus::janus-core
        janus::janus-ui-kit
        janus::janus-base
)

# Qt6Sql/Qt6Concurrent 不在 app 的 windeployqt 扫描范围内（exe 不链接它们）：
# 把运行时与 QSQLITE 驱动复制到 exe 目录，保证部署后插件可独立加载。
# (Concurrent 供 A8 后台缩略图管线。)
if(WIN32)
    add_custom_command(TARGET favorites POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${JANUS_QT_ROOT}/bin/Qt6Sql$<$<CONFIG:Debug>:d>.dll"
            "$<TARGET_FILE_DIR:favorites>/../.."
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${JANUS_QT_ROOT}/bin/Qt6Concurrent$<$<CONFIG:Debug>:d>.dll"
            "$<TARGET_FILE_DIR:favorites>/../.."
        COMMAND ${CMAKE_COMMAND} -E make_directory
            "$<TARGET_FILE_DIR:favorites>/../../sqldrivers"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${JANUS_QT_ROOT}/plugins/sqldrivers/qsqlite$<$<CONFIG:Debug>:d>.dll"
            "$<TARGET_FILE_DIR:favorites>/../../sqldrivers"
        COMMENT "Deploying Qt6Sql/Qt6Concurrent runtime for favorites plugin"
        VERBATIM
    )
endif()
