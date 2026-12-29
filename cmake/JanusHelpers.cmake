# JanusHelpers.cmake — small utilities for declaring shared modules and plugins.

include_guard(GLOBAL)

# Declare a JanusPic shared library module.
#
#   janus_add_module(<target>
#       PUBLIC_HEADERS_DIR <dir>
#       SOURCES <files...>
#       PUBLIC_LINKS  <targets...>
#       PRIVATE_LINKS <targets...>
#       EXPORT_MACRO  <macro-name>      # e.g. JANUS_CORE_API
#       EXPORT_HEADER <relative-path>)  # e.g. janus/core/janus_core_export.h
function(janus_add_module target)
    set(options)
    set(oneValue PUBLIC_HEADERS_DIR EXPORT_MACRO EXPORT_HEADER)
    set(multiValue SOURCES PUBLIC_LINKS PRIVATE_LINKS)
    cmake_parse_arguments(M "${options}" "${oneValue}" "${multiValue}" ${ARGN})

    add_library(${target} SHARED ${M_SOURCES})
    add_library(janus::${target} ALIAS ${target})

    target_include_directories(${target}
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/${M_PUBLIC_HEADERS_DIR}>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/include>
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src
    )

    if(M_PUBLIC_LINKS)
        target_link_libraries(${target} PUBLIC ${M_PUBLIC_LINKS})
    endif()
    if(M_PRIVATE_LINKS)
        target_link_libraries(${target} PRIVATE ${M_PRIVATE_LINKS})
    endif()

    if(M_EXPORT_MACRO AND M_EXPORT_HEADER)
        include(GenerateExportHeader)
        generate_export_header(${target}
            BASE_NAME       ${M_EXPORT_MACRO}
            EXPORT_MACRO_NAME ${M_EXPORT_MACRO}
            EXPORT_FILE_NAME  "${CMAKE_CURRENT_BINARY_DIR}/include/${M_EXPORT_HEADER}"
        )
    endif()

    set_target_properties(${target} PROPERTIES
        WINDOWS_EXPORT_ALL_SYMBOLS OFF
        POSITION_INDEPENDENT_CODE  ON
        DEBUG_POSTFIX              "d"
        CXX_VISIBILITY_PRESET      hidden
        C_VISIBILITY_PRESET        hidden
        VISIBILITY_INLINES_HIDDEN  ON
    )

    if(APPLE)
        set_target_properties(${target} PROPERTIES
            MACOSX_RPATH  ON
            BUILD_RPATH   "@loader_path;@executable_path;@executable_path/../Frameworks"
            INSTALL_RPATH "@loader_path;@executable_path;@executable_path/../Frameworks"
        )
    elseif(UNIX)
        set_target_properties(${target} PROPERTIES
            BUILD_RPATH_USE_ORIGIN ON
            BUILD_RPATH            "$ORIGIN"
            INSTALL_RPATH          "$ORIGIN"
        )
    endif()

    if(UNIX AND TARGET Threads::Threads)
        target_link_libraries(${target} PRIVATE Threads::Threads)
    endif()

    janus_apply_lto(${target})   # T10.3:Release IPO/LTO(开关见顶层)
endfunction()


# Declare a JanusPic plugin module: shared lib placed under bin/plugins/<id>/,
# accompanied by its plugin.json.
#
#   janus_add_plugin(<target>
#       ID         <plugin-id>          # e.g. com.janus.sample-hello
#       MANIFEST   <relative-path-to-plugin.json>
#       SOURCES    <files...>
#       LINKS      <targets...>)
function(janus_add_plugin target)
    set(options)
    set(oneValue ID MANIFEST)
    set(multiValue SOURCES LINKS)
    cmake_parse_arguments(P "${options}" "${oneValue}" "${multiValue}" ${ARGN})

    add_library(${target} MODULE ${P_SOURCES})

    set_target_properties(${target} PROPERTIES
        PREFIX                    ""
        DEBUG_POSTFIX             ""
        CXX_VISIBILITY_PRESET     hidden
        C_VISIBILITY_PRESET       hidden
        VISIBILITY_INLINES_HIDDEN ON
    )

    if(APPLE)
        set_target_properties(${target} PROPERTIES
            SUFFIX        ".dylib"
            MACOSX_RPATH  ON
            BUILD_RPATH   "@loader_path/../..;@executable_path;@executable_path/../Frameworks"
            INSTALL_RPATH "@loader_path/../..;@executable_path;@executable_path/../Frameworks"
        )
    elseif(UNIX)
        set_target_properties(${target} PROPERTIES
            BUILD_RPATH_USE_ORIGIN ON
            BUILD_RPATH            "$ORIGIN/../..;$ORIGIN"
            INSTALL_RPATH          "$ORIGIN/../..;$ORIGIN"
        )
    endif()

    # Mirror the .exe's per-config output so the plugin lands at
    #   <exe_dir>/plugins/<id>/<basename>.dll for every configuration.
    if(CMAKE_CONFIGURATION_TYPES)
        foreach(cfg IN LISTS CMAKE_CONFIGURATION_TYPES)
            string(TOUPPER ${cfg} CFG)
            set_target_properties(${target} PROPERTIES
                RUNTIME_OUTPUT_DIRECTORY_${CFG} "${JANUS_RUNTIME_OUTPUT_DIR}/${cfg}/plugins/${P_ID}"
                LIBRARY_OUTPUT_DIRECTORY_${CFG} "${JANUS_RUNTIME_OUTPUT_DIR}/${cfg}/plugins/${P_ID}"
            )
        endforeach()
    else()
        set_target_properties(${target} PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY "${JANUS_RUNTIME_OUTPUT_DIR}/plugins/${P_ID}"
            LIBRARY_OUTPUT_DIRECTORY "${JANUS_RUNTIME_OUTPUT_DIR}/plugins/${P_ID}"
        )
    endif()

    target_link_libraries(${target} PRIVATE ${P_LINKS})
    if(UNIX AND TARGET Threads::Threads)
        target_link_libraries(${target} PRIVATE Threads::Threads)
    endif()

    janus_apply_lto(${target})   # T10.3:Release IPO/LTO(开关见顶层)

    if(P_MANIFEST)
        set_property(TARGET ${target} APPEND PROPERTY
            LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${P_MANIFEST}")
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/${P_MANIFEST}"
                "$<TARGET_FILE_DIR:${target}>/plugin.json"
            VERBATIM
        )
    endif()
endfunction()

# Declare a headless pure-algorithm static library for a plugin (no Qt6::Widgets or ui-kit).
function(janus_add_plugin_engine target)
    set(options)
    set(oneValue)
    set(multiValue SOURCES LINKS)
    cmake_parse_arguments(PE "${options}" "${oneValue}" "${multiValue}" ${ARGN})

    add_library(${target} STATIC ${PE_SOURCES})
    target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    if(PE_LINKS)
        target_link_libraries(${target} PRIVATE ${PE_LINKS})
    endif()
    set_target_properties(${target} PROPERTIES
        POSITION_INDEPENDENT_CODE ON
        CXX_VISIBILITY_PRESET     hidden
        C_VISIBILITY_PRESET       hidden
        VISIBILITY_INLINES_HIDDEN ON
    )
    if(UNIX AND TARGET Threads::Threads)
        target_link_libraries(${target} PRIVATE Threads::Threads)
    endif()
endfunction()

# Attach ISA-specific translation units to a target so higher-ISA instructions
# (SSE4.2 / AVX2+FMA / ARM64 NEON) stay isolated to their dedicated TUs and
# never leak into baseline headers or non-AVX2 code paths.
#
#   janus_target_simd_sources(<target>
#       [SSE42 <files...>]
#       [AVX2  <files...>]
#       [NEON  <files...>])
function(janus_target_simd_sources target)
    set(options)
    set(oneValue)
    set(multiValue SSE42 AVX2 NEON)
    cmake_parse_arguments(SIMD "${options}" "${oneValue}" "${multiValue}" ${ARGN})

    set(_arch "${CMAKE_SYSTEM_PROCESSOR}")
    if(APPLE AND CMAKE_OSX_ARCHITECTURES)
        list(LENGTH CMAKE_OSX_ARCHITECTURES _osx_arch_count)
        if(_osx_arch_count EQUAL 1)
            list(GET CMAKE_OSX_ARCHITECTURES 0 _arch)
        else()
            # Universal binary builds are not used; fall back to scalar if multi-arch.
            set(_arch "universal")
        endif()
    endif()
    string(TOLOWER "${_arch}" _arch_lower)

    if(_arch_lower MATCHES "^(x86_64|amd64)$")
        if(SIMD_SSE42)
            target_sources(${target} PRIVATE ${SIMD_SSE42})
            if(MSVC)
                set_source_files_properties(${SIMD_SSE42} PROPERTIES
                    COMPILE_OPTIONS "/fp:precise")
            elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang|AppleClang")
                set_source_files_properties(${SIMD_SSE42} PROPERTIES
                    COMPILE_OPTIONS "-msse4.2;-ffp-contract=off")
            endif()
        endif()
        if(SIMD_AVX2)
            target_sources(${target} PRIVATE ${SIMD_AVX2})
            if(MSVC)
                set_source_files_properties(${SIMD_AVX2} PROPERTIES
                    COMPILE_OPTIONS "/arch:AVX2;/fp:precise")
            elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang|AppleClang")
                set_source_files_properties(${SIMD_AVX2} PROPERTIES
                    COMPILE_OPTIONS "-mavx2;-mfma;-ffp-contract=off")
            endif()
        endif()
    elseif(_arch_lower MATCHES "^(arm64|aarch64)$")
        if(SIMD_NEON)
            target_sources(${target} PRIVATE ${SIMD_NEON})
            if(MSVC)
                set_source_files_properties(${SIMD_NEON} PROPERTIES
                    COMPILE_OPTIONS "/fp:precise")
            elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang|AppleClang")
                set_source_files_properties(${SIMD_NEON} PROPERTIES
                    COMPILE_OPTIONS "-ffp-contract=off")
            endif()
        endif()
    endif()
endfunction()
