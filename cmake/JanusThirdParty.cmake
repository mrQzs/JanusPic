# JanusThirdParty.cmake
# Locates the locally pre-built dependencies under ${JANUS_3RDPARTY_DIR}.
# Each find creates an imported target so consumers use modern target_link_libraries.

if(NOT DEFINED JANUS_3RDPARTY_DIR)
    set(JANUS_3RDPARTY_DIR "${CMAKE_SOURCE_DIR}/3rdparty"
        CACHE PATH "Pre-built local dependencies directory")
endif()

if(NOT EXISTS "${JANUS_3RDPARTY_DIR}")
    message(FATAL_ERROR
        "JANUS_3RDPARTY_DIR '${JANUS_3RDPARTY_DIR}' does not exist. "
        "Set -DJANUS_3RDPARTY_DIR=<path> or place pre-built libs at <repo>/3rdparty.")
endif()

message(STATUS "JanusPic: 3rdparty root = ${JANUS_3RDPARTY_DIR}")

# ----- OpenCV (manual minimal import) ------------------------------------
# The bundled OpenCVConfig.cmake requires legacy CUDA package files even when
# consumers only need imgproc/core. Import the DLL import libs directly so
# JANUS_USE_OPENCV does not force CUDA package discovery.
# T10.1:模块集收缩为 core+imgproc——T6.5 后全仓零 imgcodecs 编译引用,
# 4 消费插件 dumpbin 实测只 import core/imgproc(palette 仅 core);
# imgcodecs(3.35MB)及其独占依赖 libpng16(0.19MB)不再进输出目录。
option(JANUS_USE_OPENCV "Enable OpenCV via the local 3rdparty pre-built tree" OFF)
set(JANUS_OPENCV_EXTRA_RUNTIME_DIRS "" CACHE STRING
    "Optional semicolon-separated directories containing OpenCV runtime dependency DLLs")
set(JANUS_HAS_OPENCV OFF)
if(JANUS_USE_OPENCV)
    set(_opencv_root "${JANUS_3RDPARTY_DIR}/opencv")
    set(_opencv_runtime_hints
        "${_opencv_root}/bin"
        "${JANUS_3RDPARTY_DIR}/libzlib/bin"
        "${JANUS_3RDPARTY_DIR}/libtiff/bin"
        "${JANUS_3RDPARTY_DIR}/libraw/bin"
        "${JANUS_3RDPARTY_DIR}/Tesseract OCR/bin")
    if(JANUS_OPENCV_EXTRA_RUNTIME_DIRS)
        list(APPEND _opencv_runtime_hints ${JANUS_OPENCV_EXTRA_RUNTIME_DIRS})
    endif()

    find_path(JANUS_OPENCV_INCLUDE_DIR opencv2/core.hpp
        HINTS "${_opencv_root}/include"
        NO_DEFAULT_PATH)

    foreach(_module IN ITEMS core imgproc)
        string(TOUPPER "${_module}" _module_upper)
        find_library(JANUS_OPENCV_${_module_upper}_IMPLIB
            NAMES opencv_${_module}4120 opencv_${_module}
            HINTS "${_opencv_root}/lib"
            NO_DEFAULT_PATH)
        find_file(JANUS_OPENCV_${_module_upper}_DLL
            NAMES opencv_${_module}4120.dll opencv_${_module}.dll
            HINTS "${_opencv_root}/bin"
            NO_DEFAULT_PATH)
    endforeach()

    # core 的 import 表硬依赖 tbb12/mkl_tbb_thread.2/zlib(dumpbin 实测)——
    # 三者是运行时闭包;jpeg62/tiff 归 TIFF 段与 jpegtran 部署管,libpng16
    # 随 imgcodecs 退场(T10.1)。
    set(_opencv_dependency_dlls)
    foreach(_dll_name IN ITEMS tbb12.dll mkl_tbb_thread.2.dll zlib.dll)
        string(MAKE_C_IDENTIFIER "${_dll_name}" _dll_var)
        string(TOUPPER "${_dll_var}" _dll_var)
        find_file(JANUS_OPENCV_DEP_${_dll_var}
            NAMES "${_dll_name}"
            HINTS ${_opencv_runtime_hints}
            NO_DEFAULT_PATH)
        if(JANUS_OPENCV_DEP_${_dll_var})
            list(APPEND _opencv_dependency_dlls "${JANUS_OPENCV_DEP_${_dll_var}}")
        endif()
    endforeach()

    if(JANUS_OPENCV_INCLUDE_DIR
       AND JANUS_OPENCV_CORE_IMPLIB AND JANUS_OPENCV_CORE_DLL
       AND JANUS_OPENCV_IMGPROC_IMPLIB AND JANUS_OPENCV_IMGPROC_DLL)
        foreach(_module IN ITEMS core imgproc)
            string(TOUPPER "${_module}" _module_upper)
            add_library(janus::opencv_${_module} SHARED IMPORTED)
            set_target_properties(janus::opencv_${_module} PROPERTIES
                IMPORTED_IMPLIB "${JANUS_OPENCV_${_module_upper}_IMPLIB}"
                IMPORTED_LOCATION "${JANUS_OPENCV_${_module_upper}_DLL}"
                INTERFACE_INCLUDE_DIRECTORIES "${JANUS_OPENCV_INCLUDE_DIR}")
        endforeach()
        set(JANUS_OPENCV_LIBS janus::opencv_core janus::opencv_imgproc)
        # Debug 配置禁用 OpenCV:3rdparty 仅有 Release 库,MSVC Debug(MDd)与其
        # 混链是未定义行为(曾致 cv::Mat::release 段错误;OpenCV 官方 guard 即为
        # 此设,不再 CV_IGNORE_DEBUG_BUILD_GUARD 绕过)。消费方统一链 janus::opencv
        # 门控库:非 Debug 配置才注入 JANUS_HAS_OPENCV 宏与链接;Debug 下
        # #if JANUS_HAS_OPENCV 走各自的无 OpenCV 降级路径(灰世界/90° 旋转等仍可用)。
        add_library(janus-opencv-gate INTERFACE)
        target_compile_definitions(janus-opencv-gate INTERFACE
            $<$<NOT:$<CONFIG:Debug>>:JANUS_HAS_OPENCV=1>)
        target_link_libraries(janus-opencv-gate INTERFACE
            "$<$<NOT:$<CONFIG:Debug>>:${JANUS_OPENCV_LIBS}>")
        add_library(janus::opencv ALIAS janus-opencv-gate)
        set(JANUS_OPENCV_RUNTIME_DLLS
            "${JANUS_OPENCV_CORE_DLL}"
            "${JANUS_OPENCV_IMGPROC_DLL}"
            ${_opencv_dependency_dlls})
        list(REMOVE_DUPLICATES JANUS_OPENCV_RUNTIME_DLLS)
        # R1/T6.5:core 退出 OpenCV 后,运行时 DLL 拷贝由消费方自取——
        # 每个链 janus::opencv 的目标调本函数(copy_if_different 幂等,
        # 多目标重复调用无害;目的地与旧 core 拷贝点一致 = 测试 exe 与
        # 主程序共用的输出目录)。tests 侧 3rdparty/opencv/bin 的 PATH
        # 注入已一并删除:输出目录是 DLL 唯一运行来源,缺拷立红不再被
        # PATH 兜住。
        function(janus_copy_opencv_runtime target)
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        ${JANUS_OPENCV_RUNTIME_DLLS}
                        "$<TARGET_FILE_DIR:janus-core>"
                COMMENT "Copying OpenCV runtime DLLs for ${target}"
                VERBATIM
            )
        endfunction()
        # T10.2:OpenCV /DELAYLOAD——插件 load 不再拖 OpenCV 模块(连带
        # MKL/TBB ~77MB 映射),首次 cv:: 调用才解析。DLL 名从 find 结果
        # basename 生成(不硬编码版本号,3rdparty 换树自适配);Debug 配置
        # 与链接门控同构跳过(无 import 挂 /DELAYLOAD 徒增 LNK4199)。
        # 按目标实际 import 集精确挂载(palette 仅 core),验收零 LNK4199。
        # 调用:janus_delayload_opencv(<target> MODULES core [imgproc])
        function(janus_delayload_opencv target)
            cmake_parse_arguments(DL "" "" "MODULES" ${ARGN})
            foreach(_m IN LISTS DL_MODULES)
                string(TOUPPER "${_m}" _M)
                get_filename_component(_dll "${JANUS_OPENCV_${_M}_DLL}" NAME)
                target_link_options(${target} PRIVATE
                    "$<$<NOT:$<CONFIG:Debug>>:/DELAYLOAD:${_dll}>")
            endforeach()
            target_link_libraries(${target} PRIVATE
                "$<$<NOT:$<CONFIG:Debug>>:delayimp>")
        endfunction()
        message(STATUS "JanusPic: OpenCV minimal import -> ${_opencv_root}")
        if(JANUS_OPENCV_EXTRA_RUNTIME_DIRS)
            message(STATUS "JanusPic: OpenCV extra runtime dirs -> ${JANUS_OPENCV_EXTRA_RUNTIME_DIRS}")
        endif()
        set(JANUS_HAS_OPENCV ON)
    else()
        message(WARNING "JanusPic: OpenCV requested but minimal core/imgcodecs/imgproc files were not found under ${_opencv_root}.")
    endif()
else()
    message(STATUS "JanusPic: OpenCV disabled (set JANUS_USE_OPENCV=ON to enable).")
endif()

# ----- libtiff (ships its own CMake config) ------------------------------
set(Tiff_DIR "${JANUS_3RDPARTY_DIR}/libtiff/lib/cmake/tiff" CACHE PATH "" FORCE)
find_package(Tiff CONFIG QUIET)
if(Tiff_FOUND)
    message(STATUS "JanusPic: libtiff -> ${Tiff_DIR}")
    set_property(TARGET TIFF::tiff PROPERTY MAP_IMPORTED_CONFIG_DEBUG Release)
    set_property(TARGET TIFF::tiff PROPERTY MAP_IMPORTED_CONFIG_RELWITHDEBINFO Release)
    set_property(TARGET TIFF::tiff PROPERTY MAP_IMPORTED_CONFIG_MINSIZEREL Release)
    get_target_property(JANUS_TIFF_RUNTIME_DLL TIFF::tiff IMPORTED_LOCATION_RELEASE)
    set(_tiff_runtime_hints
        "${JANUS_3RDPARTY_DIR}/libtiff/bin"
        "${JANUS_3RDPARTY_DIR}/libzlib/bin"
        "${JANUS_3RDPARTY_DIR}/libraw/bin"
        "${JANUS_3RDPARTY_DIR}/libzstd/bin")
    set(JANUS_TIFF_RUNTIME_DLLS "${JANUS_TIFF_RUNTIME_DLL}")
    foreach(_dll_name IN ITEMS zlib.dll jpeg62.dll zstd.dll)
        string(MAKE_C_IDENTIFIER "${_dll_name}" _dll_var)
        string(TOUPPER "${_dll_var}" _dll_var)
        find_file(JANUS_TIFF_DEP_${_dll_var}
            NAMES "${_dll_name}"
            HINTS ${_tiff_runtime_hints}
            NO_DEFAULT_PATH)
        if(JANUS_TIFF_DEP_${_dll_var})
            list(APPEND JANUS_TIFF_RUNTIME_DLLS "${JANUS_TIFF_DEP_${_dll_var}}")
        endif()
    endforeach()
    list(REMOVE_DUPLICATES JANUS_TIFF_RUNTIME_DLLS)
    set(JANUS_HAS_TIFF ON)
else()
    message(STATUS "JanusPic: libtiff not found at ${Tiff_DIR} — TIFF source disabled.")
    set(JANUS_HAS_TIFF OFF)
endif()

# ----- LibRaw (raw headers + raw.lib/raw_r.lib) --------------------------
set(_libraw_root "${JANUS_3RDPARTY_DIR}/libraw")
find_path(JANUS_LIBRAW_INCLUDE_DIR libraw/libraw.h
    HINTS "${_libraw_root}/include"
    NO_DEFAULT_PATH)
find_library(JANUS_LIBRAW_LIBRARY
    NAMES raw raw_r libraw libraw_r
    HINTS "${_libraw_root}/lib"
    NO_DEFAULT_PATH)
find_file(JANUS_LIBRAW_DLL
    NAMES raw_r.dll raw.dll libraw_r.dll libraw.dll
    HINTS "${_libraw_root}/bin"
    NO_DEFAULT_PATH)
if(JANUS_LIBRAW_INCLUDE_DIR AND JANUS_LIBRAW_LIBRARY AND JANUS_LIBRAW_DLL)
    add_library(janus::libraw SHARED IMPORTED)
    set_target_properties(janus::libraw PROPERTIES
        IMPORTED_IMPLIB              "${JANUS_LIBRAW_LIBRARY}"
        IMPORTED_LOCATION            "${JANUS_LIBRAW_DLL}"
        INTERFACE_INCLUDE_DIRECTORIES "${JANUS_LIBRAW_INCLUDE_DIR}")
    set(_libraw_runtime_hints
        "${_libraw_root}/bin"
        "${JANUS_3RDPARTY_DIR}/lcms2/bin"
        "${JANUS_3RDPARTY_DIR}/libzlib/bin")
    # T10.1 双 zlib 定案:zlib1.dll(raw_r.dll import 表写死的官方 DLL 名)
    # 与 zlib.dll(libzlib 树,tiff/heif/opencv_core 引用)同为 1.3.1,无
    # 版本分裂;合并须仓外重链预构建 LibRaw,90KB 收益不值。**勿因「重复」
    # 表象删除 zlib1.dll——删之 RAW 解码即断**(设计 T10 §2.2)。
    set(JANUS_LIBRAW_RUNTIME_DLLS "${JANUS_LIBRAW_DLL}")
    foreach(_dll_name IN ITEMS lcms2-2.dll zlib1.dll)
        string(MAKE_C_IDENTIFIER "${_dll_name}" _dll_var)
        string(TOUPPER "${_dll_var}" _dll_var)
        find_file(JANUS_LIBRAW_DEP_${_dll_var}
            NAMES "${_dll_name}"
            HINTS ${_libraw_runtime_hints}
            NO_DEFAULT_PATH)
        if(JANUS_LIBRAW_DEP_${_dll_var})
            list(APPEND JANUS_LIBRAW_RUNTIME_DLLS "${JANUS_LIBRAW_DEP_${_dll_var}}")
        endif()
    endforeach()
    list(REMOVE_DUPLICATES JANUS_LIBRAW_RUNTIME_DLLS)
    message(STATUS "JanusPic: LibRaw -> ${JANUS_LIBRAW_LIBRARY}")
    set(JANUS_HAS_LIBRAW ON)
else()
    message(STATUS "JanusPic: LibRaw not found under ${_libraw_root} — RAW source disabled.")
    set(JANUS_HAS_LIBRAW OFF)
endif()

# ----- libheif (HEIC/HEIF 解码;libde265 HEVC 后端静态编入 heif.dll) ------
# 片H1:源码构建 libheif 1.23.1 + libde265 1.1.1(仅解码 + uncompressed
# 编解码供测试 roundtrip;x265/AVIF 后端未编入——HEIC 解码是产品诉求,
# 编码不承诺)。布局同 libraw:3rdparty/libheif/{include,lib,bin}。
set(_libheif_root "${JANUS_3RDPARTY_DIR}/libheif")
find_path(JANUS_LIBHEIF_INCLUDE_DIR libheif/heif.h
    HINTS "${_libheif_root}/include"
    NO_DEFAULT_PATH)
find_library(JANUS_LIBHEIF_LIBRARY
    NAMES heif libheif
    HINTS "${_libheif_root}/lib"
    NO_DEFAULT_PATH)
find_file(JANUS_LIBHEIF_DLL
    NAMES heif.dll libheif.dll
    HINTS "${_libheif_root}/bin"
    NO_DEFAULT_PATH)
# Codex 复核(中):heif.dll 动态依赖 libde265.dll(HEVC 后端)与 zlib.dll
# (uncompressed 编解码的 deflate)——dumpbin /dependents 实证。两者必须
# 纳入启用条件,缺任一即整体降级,禁止「构建期启用、运行期加载失败」的
# 半配置状态;zlib.dll 自带于 libheif/bin(不借道 OpenCV 段的顺带拷贝,
# Debug/无 OpenCV 构建同样自足)。
find_file(JANUS_LIBHEIF_DEP_LIBDE265_DLL
    NAMES libde265.dll de265.dll
    HINTS "${_libheif_root}/bin"
    NO_DEFAULT_PATH)
find_file(JANUS_LIBHEIF_DEP_ZLIB_DLL
    NAMES zlib.dll
    HINTS "${_libheif_root}/bin" "${JANUS_3RDPARTY_DIR}/libzlib/bin"
    NO_DEFAULT_PATH)
if(JANUS_LIBHEIF_INCLUDE_DIR AND JANUS_LIBHEIF_LIBRARY AND JANUS_LIBHEIF_DLL
        AND JANUS_LIBHEIF_DEP_LIBDE265_DLL AND JANUS_LIBHEIF_DEP_ZLIB_DLL)
    add_library(janus::libheif SHARED IMPORTED)
    set_target_properties(janus::libheif PROPERTIES
        IMPORTED_IMPLIB              "${JANUS_LIBHEIF_LIBRARY}"
        IMPORTED_LOCATION            "${JANUS_LIBHEIF_DLL}"
        INTERFACE_INCLUDE_DIRECTORIES "${JANUS_LIBHEIF_INCLUDE_DIR}")
    set(JANUS_LIBHEIF_RUNTIME_DLLS
        "${JANUS_LIBHEIF_DLL}"
        "${JANUS_LIBHEIF_DEP_LIBDE265_DLL}"
        "${JANUS_LIBHEIF_DEP_ZLIB_DLL}")
    list(REMOVE_DUPLICATES JANUS_LIBHEIF_RUNTIME_DLLS)
    message(STATUS "JanusPic: libheif -> ${JANUS_LIBHEIF_LIBRARY}")
    set(JANUS_HAS_LIBHEIF ON)
else()
    message(STATUS "JanusPic: libheif (or libde265.dll/zlib.dll runtime deps) "
                   "not found under ${_libheif_root} — HEIF source disabled.")
    set(JANUS_HAS_LIBHEIF OFF)
endif()

# ----- libexif (headers + exif.lib/exif-12.dll) --------------------------
set(_libexif_root "${JANUS_3RDPARTY_DIR}/libexif")
find_path(JANUS_LIBEXIF_INCLUDE_DIR libexif/exif-data.h
    HINTS "${_libexif_root}/include"
    NO_DEFAULT_PATH)
find_library(JANUS_LIBEXIF_LIBRARY
    NAMES exif libexif
    HINTS "${_libexif_root}/lib"
    NO_DEFAULT_PATH)
find_file(JANUS_LIBEXIF_DLL
    NAMES exif-12.dll libexif.dll exif.dll
    HINTS "${_libexif_root}/bin"
    NO_DEFAULT_PATH)
if(JANUS_LIBEXIF_INCLUDE_DIR AND JANUS_LIBEXIF_LIBRARY AND JANUS_LIBEXIF_DLL)
    add_library(janus::libexif SHARED IMPORTED)
    set_target_properties(janus::libexif PROPERTIES
        IMPORTED_IMPLIB               "${JANUS_LIBEXIF_LIBRARY}"
        IMPORTED_LOCATION             "${JANUS_LIBEXIF_DLL}"
        INTERFACE_INCLUDE_DIRECTORIES "${JANUS_LIBEXIF_INCLUDE_DIR}")
    set(JANUS_LIBEXIF_RUNTIME_DLLS "${JANUS_LIBEXIF_DLL}")
    # libexif drags in gettext/iconv runtime DLLs; they must sit next to the exe.
    foreach(_dll_name IN ITEMS iconv-2.dll intl-8.dll charset-1.dll)
        string(MAKE_C_IDENTIFIER "${_dll_name}" _dll_var)
        string(TOUPPER "${_dll_var}" _dll_var)
        find_file(JANUS_LIBEXIF_DEP_${_dll_var}
            NAMES "${_dll_name}"
            HINTS "${_libexif_root}/bin"
            NO_DEFAULT_PATH)
        if(JANUS_LIBEXIF_DEP_${_dll_var})
            list(APPEND JANUS_LIBEXIF_RUNTIME_DLLS "${JANUS_LIBEXIF_DEP_${_dll_var}}")
        endif()
    endforeach()
    list(REMOVE_DUPLICATES JANUS_LIBEXIF_RUNTIME_DLLS)
    message(STATUS "JanusPic: libexif -> ${JANUS_LIBEXIF_LIBRARY}")
    set(JANUS_HAS_LIBEXIF ON)
else()
    message(STATUS "JanusPic: libexif not found under ${_libexif_root} — EXIF reading disabled.")
    set(JANUS_HAS_LIBEXIF OFF)
endif()

# ----- Breakpad client (Windows static libs) -----------------------------
set(_breakpad_root "${JANUS_3RDPARTY_DIR}/breakpad")
find_path(JANUS_BREAKPAD_INCLUDE_DIR client/windows/handler/exception_handler.h
    HINTS "${_breakpad_root}/include"
    NO_DEFAULT_PATH)
find_library(JANUS_BREAKPAD_CLIENT_LIBRARY
    NAMES libbreakpad_client breakpad_client
    HINTS "${_breakpad_root}/lib"
    NO_DEFAULT_PATH)
find_library(JANUS_BREAKPAD_LIBRARY
    NAMES libbreakpad breakpad
    HINTS "${_breakpad_root}/lib"
    NO_DEFAULT_PATH)
if(JANUS_BREAKPAD_INCLUDE_DIR AND JANUS_BREAKPAD_CLIENT_LIBRARY)
    add_library(janus::breakpad INTERFACE IMPORTED)
    target_include_directories(janus::breakpad INTERFACE "${JANUS_BREAKPAD_INCLUDE_DIR}")
    target_link_libraries(janus::breakpad INTERFACE
        "${JANUS_BREAKPAD_CLIENT_LIBRARY}"
        "$<$<BOOL:${JANUS_BREAKPAD_LIBRARY}>:${JANUS_BREAKPAD_LIBRARY}>")
    message(STATUS "JanusPic: Breakpad client -> ${JANUS_BREAKPAD_CLIENT_LIBRARY}")
    set(JANUS_HAS_BREAKPAD ON)
else()
    message(STATUS "JanusPic: Breakpad not found under ${_breakpad_root} — crash dumps disabled.")
    set(JANUS_HAS_BREAKPAD OFF)
endif()

# ---------------------------------------------------------------------------
# jpegtran（libjpeg-turbo 命令行工具）：P11 切片 4 无损 JPEG 旋转。
# 工具级依赖（QProcess 调用），不参与链接；随 geometry 插件部署到 exe 目录。
set(_jpegtran_root "${JANUS_3RDPARTY_DIR}/libjpeg-turbo")
if(EXISTS "${_jpegtran_root}/bin/jpegtran.exe")
    set(JANUS_JPEGTRAN_FILES
        "${_jpegtran_root}/bin/jpegtran.exe"
        "${_jpegtran_root}/bin/jpeg62.dll")
    message(STATUS "JanusPic: jpegtran -> ${_jpegtran_root}/bin（无损 JPEG 旋转启用）")
    set(JANUS_HAS_JPEGTRAN ON)
else()
    message(STATUS "JanusPic: jpegtran not found under ${_jpegtran_root} — 无损 JPEG 旋转禁用。")
    set(JANUS_HAS_JPEGTRAN OFF)
endif()

# ----- zlib (F12/P37: SVG .svgz 限界解压) --------------------------------
# gzip inflate 需 zlib;得到则 core 启用 svgz,否则优雅降级为仅 svg。
# 用 Release 库(zlib inflate ABI 稳,Debug 构建复用 Release DLL 安全,
# 与已部署的 zlib.dll 一致);zlib.dll 已随 TIFF/HEIF 部署。
set(_zlib_root "${JANUS_3RDPARTY_DIR}/libzlib")
find_path(JANUS_ZLIB_INCLUDE_DIR zlib.h
    HINTS "${_zlib_root}/include"
    NO_DEFAULT_PATH)
find_library(JANUS_ZLIB_IMPLIB
    NAMES zlib
    HINTS "${_zlib_root}/lib"
    NO_DEFAULT_PATH)
find_file(JANUS_ZLIB_DLL
    NAMES zlib.dll
    HINTS "${_zlib_root}/bin"
    NO_DEFAULT_PATH)
if(JANUS_ZLIB_INCLUDE_DIR AND JANUS_ZLIB_IMPLIB AND JANUS_ZLIB_DLL)
    add_library(janus::zlib SHARED IMPORTED)
    set_target_properties(janus::zlib PROPERTIES
        IMPORTED_IMPLIB               "${JANUS_ZLIB_IMPLIB}"
        IMPORTED_LOCATION             "${JANUS_ZLIB_DLL}"
        INTERFACE_INCLUDE_DIRECTORIES "${JANUS_ZLIB_INCLUDE_DIR}")
    set(JANUS_ZLIB_RUNTIME_DLLS "${JANUS_ZLIB_DLL}")
    message(STATUS "JanusPic: zlib -> ${JANUS_ZLIB_IMPLIB} (SVG .svgz 启用)")
    set(JANUS_HAS_ZLIB ON)
else()
    message(STATUS "JanusPic: zlib not found under ${_zlib_root} — SVG 仅支持 .svg(.svgz 禁用)。")
    set(JANUS_HAS_ZLIB OFF)
endif()
