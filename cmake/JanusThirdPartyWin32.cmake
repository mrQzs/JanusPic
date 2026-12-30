if(NOT DEFINED JANUS_3RDPARTY_DIR)
    set(JANUS_3RDPARTY_DIR "${PROJECT_SOURCE_DIR}/3rdparty"
        CACHE PATH "Pre-built local dependencies directory")
endif()

if(NOT EXISTS "${JANUS_3RDPARTY_DIR}")
    message(FATAL_ERROR
        "JANUS_3RDPARTY_DIR '${JANUS_3RDPARTY_DIR}' does not exist. "
        "Set -DJANUS_3RDPARTY_DIR=<path> or place pre-built libs at <repo>/3rdparty.")
endif()

message(STATUS "JanusPic: 3rdparty root = ${JANUS_3RDPARTY_DIR}")

# ----- OpenCV -----------------------------------------------------------
# T11(2026-07-10):OpenCV 已全退场——4 插件的 5 个算法点(resize 四档/
# warpAffine 任意角/kmeans/CLAHE/SSR)换 libs/imgkernel 自研实现,门控库/
# DLL 拷贝/delay-load helper/JANUS_USE_OPENCV 选项随之删除(设计
# docs/design/T11-opencv-replacement.md;分发 -77MB)。3rdparty/opencv
# 预构建树不在 git 管辖,留磁盘不再被引用。

# ----- jpeg62.dll 唯一来源(libjpeg-turbo)--------------------------------
# 定案(2026-07-11):bin 曾有两处不同内容来源竞写同名文件——TIFF 运行时
# 清单经 find_file hints 落到 libraw/bin 的 3.1.3 残留副本,geometry 插件
# 随 jpegtran 部署 libjpeg-turbo/bin 的 3.1.4 副本:copy_if_different 每次
# 判「不同」反复复制,谁后重链谁赢;/m 并行偶发共享冲突 MSB3073。dumpbin
# 实证:raw_r.dll 不 import jpeg62(libraw/bin 那份纯属预构建残留);
# tiff.dll 按序号(Ordinal)导入 jpeg62,两份同为官方构建(ABI 62.4.0.0),
# 132 个导出与序号映射逐一相同——统一取 libjpeg-turbo/bin(3.1.4 较新,
# 且与 jpegtran.exe 同树配对)。TIFF 段与 jpegtran 段共用本路径;用直接
# 路径而非 find_file:既有 build 目录的 JANUS_TIFF_DEP_JPEG62_DLL 缓存
# 变量已存 libraw 路径,重配置不重搜,find_file 换 HINTS 也纠不回来。
set(JANUS_JPEG62_DLL "${JANUS_3RDPARTY_DIR}/libjpeg-turbo/bin/jpeg62.dll")

# ----- libtiff (ships its own CMake config) ------------------------------
set(Tiff_DIR "${JANUS_3RDPARTY_DIR}/libtiff/lib/cmake/tiff" CACHE PATH "" FORCE)
find_package(Tiff CONFIG QUIET)
if(Tiff_FOUND AND NOT EXISTS "${JANUS_JPEG62_DLL}")
    # Codex 复核(中):tiff.dll 普通导入 jpeg62.dll,janus-core 又普通导入
    # tiff.dll——缺 jpeg62 不止「TIFF 解码不可用」,而是 janus-core 乃至
    # 应用加载失败。遵循 libheif 段先例:运行时依赖缺任一即整体禁用,
    # 禁止「构建期启用、运行期加载失败」的半配置状态。
    message(STATUS "JanusPic: libtiff found but jpeg62.dll missing at "
                   "${JANUS_JPEG62_DLL} — TIFF source disabled.")
    set(JANUS_HAS_TIFF OFF)
elseif(Tiff_FOUND)
    message(STATUS "JanusPic: libtiff -> ${Tiff_DIR}")
    set_property(TARGET TIFF::tiff PROPERTY MAP_IMPORTED_CONFIG_DEBUG Release)
    set_property(TARGET TIFF::tiff PROPERTY MAP_IMPORTED_CONFIG_RELWITHDEBINFO Release)
    set_property(TARGET TIFF::tiff PROPERTY MAP_IMPORTED_CONFIG_MINSIZEREL Release)
    get_target_property(JANUS_TIFF_RUNTIME_DLL TIFF::tiff IMPORTED_LOCATION_RELEASE)
    set(_tiff_runtime_hints
        "${JANUS_3RDPARTY_DIR}/libtiff/bin"
        "${JANUS_3RDPARTY_DIR}/libzlib/bin"
        "${JANUS_3RDPARTY_DIR}/libzstd/bin")
    set(JANUS_TIFF_RUNTIME_DLLS "${JANUS_TIFF_RUNTIME_DLL}")
    foreach(_dll_name IN ITEMS zlib.dll zstd.dll)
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
    # jpeg62.dll 取唯一来源(定案注释见文件头 JANUS_JPEG62_DLL 段);存在
    # 性已并入本分支启用条件,此处直接追加。
    list(APPEND JANUS_TIFF_RUNTIME_DLLS "${JANUS_JPEG62_DLL}")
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

# ----- libheif (HEIC/HEIF/AVIF 解码;heif.dll 动态依赖 libde265/zlib) -----
# 片H1:源码构建 libheif 1.23.1 + libde265 1.1.1(仅解码 + uncompressed
# 编解码供测试 roundtrip;x265 未编入——解码是产品诉求,编码不承诺)。
# F19(规划P35):dav1d 1.5.3 **静态编入** heif.dll,AV1/AVIF 解码——无
# 新增运行时 DLL,本段零功能改动(审计见 docs/2026-07-07-libheif-构建
# 说明.md)。旧 3rdparty(无 dav1d)仍可用:代码侧运行时能力查询优雅
# 降级,avif 不认领不上报。
# 布局同 libraw:3rdparty/libheif/{include,lib,bin}。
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

# ----- libarchive (F21/P44: 压缩包直读 ZIP/RAR/7z) ------------------------
# libarchive 3.8.5,布局 3rdparty/LibArchive/{include,lib,bin}(同 libheif/libraw)。
# archive.dll 动态依赖闭包(dumpbin /dependents archive.dll 权威,Codex 片0/1
# 复核纠正):zlib1.dll+bz2.dll+liblzma.dll+lz4.dll+zstd.dll+**libcrypto-3-x64.dll**。
# archive.dll **直接导入** libcrypto-3-x64.dll(OPENSSL_cleanse),是**加载期硬依赖**
#(非仅 AES 加密),缺则 archive.dll 无法加载、连累 janus-core/app 启动——必入闭包;
# libssl 非依赖不入;XmlLite/ole32 为 Windows 系统库。遵循 libheif 段先例:缺任一
# 运行时 DLL 即整体禁用,禁止「构建期启用、运行期加载失败」半配置。
# zlib1.dll 与 libraw/bin 那份**字节相同**(sha256 72184d15…,已核),且区别于
# libzlib 的 zlib.dll(e65c2b2f…,tiff/heif 用):copy_if_different 内容一致幂等、
# 同 janus-core target 上 POST_BUILD 顺序执行不竞写(区别于 jpeg62/T10.1 的不同
# 内容竞写);archive 段自足含 zlib1.dll、不耦合 libraw 是否启用。
set(_libarchive_root "${JANUS_3RDPARTY_DIR}/LibArchive")
find_path(JANUS_LIBARCHIVE_INCLUDE_DIR archive.h
    HINTS "${_libarchive_root}/include"
    NO_DEFAULT_PATH)
find_library(JANUS_LIBARCHIVE_LIBRARY
    NAMES archive libarchive
    HINTS "${_libarchive_root}/lib"
    NO_DEFAULT_PATH)
find_file(JANUS_LIBARCHIVE_DLL
    NAMES archive.dll libarchive.dll
    HINTS "${_libarchive_root}/bin"
    NO_DEFAULT_PATH)
set(_libarchive_deps_ok ON)
set(JANUS_LIBARCHIVE_RUNTIME_DLLS "")
if(JANUS_LIBARCHIVE_DLL)
    list(APPEND JANUS_LIBARCHIVE_RUNTIME_DLLS "${JANUS_LIBARCHIVE_DLL}")
endif()
foreach(_dll_name IN ITEMS zlib1.dll bz2.dll liblzma.dll lz4.dll zstd.dll libcrypto-3-x64.dll)
    string(MAKE_C_IDENTIFIER "${_dll_name}" _dll_var)
    string(TOUPPER "${_dll_var}" _dll_var)
    find_file(JANUS_LIBARCHIVE_DEP_${_dll_var}
        NAMES "${_dll_name}"
        HINTS "${_libarchive_root}/bin"
        NO_DEFAULT_PATH)
    if(JANUS_LIBARCHIVE_DEP_${_dll_var})
        list(APPEND JANUS_LIBARCHIVE_RUNTIME_DLLS "${JANUS_LIBARCHIVE_DEP_${_dll_var}}")
    else()
        set(_libarchive_deps_ok OFF)
    endif()
endforeach()
if(JANUS_LIBARCHIVE_INCLUDE_DIR AND JANUS_LIBARCHIVE_LIBRARY AND JANUS_LIBARCHIVE_DLL
        AND _libarchive_deps_ok)
    add_library(janus::libarchive SHARED IMPORTED)
    set_target_properties(janus::libarchive PROPERTIES
        IMPORTED_IMPLIB               "${JANUS_LIBARCHIVE_LIBRARY}"
        IMPORTED_LOCATION             "${JANUS_LIBARCHIVE_DLL}"
        INTERFACE_INCLUDE_DIRECTORIES "${JANUS_LIBARCHIVE_INCLUDE_DIR}")
    list(REMOVE_DUPLICATES JANUS_LIBARCHIVE_RUNTIME_DLLS)
    message(STATUS "JanusPic: libarchive -> ${JANUS_LIBARCHIVE_LIBRARY}(压缩包直读启用)")
    set(JANUS_HAS_LIBARCHIVE ON)
else()
    message(STATUS "JanusPic: libarchive(或 zlib1/bz2/lzma/lz4/zstd 运行时依赖)未找到于 "
                   "${_libarchive_root} — 压缩包直读禁用。")
    set(JANUS_HAS_LIBARCHIVE OFF)
endif()

# ----- libjxl (JPEG XL 解码;五库静态编入 janus-core,零运行时 DLL) -----
# F20(规划P36):libjxl v0.12.0 BUILD_SHARED_LIBS=OFF 静态产物,布局
# 3rdparty/libjxl/{include,lib}(审计 docs/2026-07-12-libjxl-构建说明.md)。
# required 集 = 最小完整解码冒烟的真实链接闭包(设计 §2.3,实测五库);
# jxl_cms/brotlienc 实证 optional,不进判据——防「解码完好却因无用库
# 缺席被静默禁用」。缺任一 required 即整体优雅降级(libheif 段先例);
# 静默禁用由无条件测试硬门 JANUS_REQUIRE_JXL=1 兜底(设计 §5.1)。
# 静态库无 IMPORTED_LOCATION dll、无 POST_BUILD 拷贝;消费侧须
# JXL_STATIC_DEFINE/JXL_THREADS_STATIC_DEFINE(经 INTERFACE 传播)。
set(_libjxl_root "${JANUS_3RDPARTY_DIR}/libjxl")
find_path(JANUS_LIBJXL_INCLUDE_DIR jxl/decode.h
    HINTS "${_libjxl_root}/include"
    NO_DEFAULT_PATH)
find_path(JANUS_LIBJXL_ENC_INCLUDE_DIR jxl/encode.h
    HINTS "${_libjxl_root}/include"
    NO_DEFAULT_PATH)
set(_jxl_libs_ok ON)
foreach(_jxl_name IN ITEMS jxl_dec jxl_threads hwy brotlicommon brotlidec)
    string(TOUPPER "${_jxl_name}" _jxl_var)
    find_library(JANUS_LIBJXL_${_jxl_var}_LIBRARY
        NAMES ${_jxl_name}
        HINTS "${_libjxl_root}/lib"
        NO_DEFAULT_PATH)
    if(NOT JANUS_LIBJXL_${_jxl_var}_LIBRARY)
        set(_jxl_libs_ok OFF)
    endif()
endforeach()
set(_jxl_enc_libs_ok ON)
foreach(_jxl_enc_name IN ITEMS jxl jxl_cms brotlienc)
    string(TOUPPER "${_jxl_enc_name}" _jxl_enc_var)
    find_library(JANUS_LIBJXL_${_jxl_enc_var}_LIBRARY
        NAMES ${_jxl_enc_name}
        HINTS "${_libjxl_root}/lib"
        NO_DEFAULT_PATH)
    if(NOT JANUS_LIBJXL_${_jxl_enc_var}_LIBRARY)
        set(_jxl_enc_libs_ok OFF)
    endif()
endforeach()
if(JANUS_LIBJXL_INCLUDE_DIR AND JANUS_LIBJXL_ENC_INCLUDE_DIR AND _jxl_libs_ok AND _jxl_enc_libs_ok)
    add_library(janus::libjxl INTERFACE IMPORTED)
    set_target_properties(janus::libjxl PROPERTIES
        INTERFACE_INCLUDE_DIRECTORIES "${JANUS_LIBJXL_INCLUDE_DIR}"
        INTERFACE_COMPILE_DEFINITIONS "JXL_STATIC_DEFINE;JXL_THREADS_STATIC_DEFINE;JXL_CMS_STATIC_DEFINE"
        INTERFACE_LINK_LIBRARIES
            "${JANUS_LIBJXL_JXL_LIBRARY};${JANUS_LIBJXL_JXL_CMS_LIBRARY};${JANUS_LIBJXL_JXL_THREADS_LIBRARY};${JANUS_LIBJXL_HWY_LIBRARY};${JANUS_LIBJXL_BROTLIENC_LIBRARY};${JANUS_LIBJXL_BROTLIDEC_LIBRARY};${JANUS_LIBJXL_BROTLICOMMON_LIBRARY}")
    message(STATUS "JanusPic: libjxl -> ${JANUS_LIBJXL_JXL_LIBRARY} (static decode+encode)")
    set(JANUS_HAS_LIBJXL ON)
    set(JANUS_HAS_LIBJXL_ENC ON)
elseif(JANUS_LIBJXL_INCLUDE_DIR AND _jxl_libs_ok)
    add_library(janus::libjxl INTERFACE IMPORTED)
    set_target_properties(janus::libjxl PROPERTIES
        INTERFACE_INCLUDE_DIRECTORIES "${JANUS_LIBJXL_INCLUDE_DIR}"
        INTERFACE_COMPILE_DEFINITIONS "JXL_STATIC_DEFINE;JXL_THREADS_STATIC_DEFINE"
        INTERFACE_LINK_LIBRARIES
            "${JANUS_LIBJXL_JXL_DEC_LIBRARY};${JANUS_LIBJXL_JXL_THREADS_LIBRARY};${JANUS_LIBJXL_HWY_LIBRARY};${JANUS_LIBJXL_BROTLICOMMON_LIBRARY};${JANUS_LIBJXL_BROTLIDEC_LIBRARY}")
    message(STATUS "JanusPic: libjxl -> ${JANUS_LIBJXL_JXL_DEC_LIBRARY} (static decode-only)")
    set(JANUS_HAS_LIBJXL ON)
    set(JANUS_HAS_LIBJXL_ENC OFF)
else()
    message(STATUS "JanusPic: libjxl static libs (jxl_dec/jxl_threads/hwy/"
                   "brotlicommon/brotlidec) not found under ${_libjxl_root} "
                   "— JXL source disabled.")
    set(JANUS_HAS_LIBJXL OFF)
    set(JANUS_HAS_LIBJXL_ENC OFF)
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
# Codex 复核(中):DLL 也须并入启用条件——只查 exe 时,若 jpeg62.dll 缺失,
# geometry 的 POST_BUILD copy 会因源文件不存在直接构建失败。
if(EXISTS "${_jpegtran_root}/bin/jpegtran.exe" AND EXISTS "${JANUS_JPEG62_DLL}")
    set(JANUS_JPEGTRAN_FILES
        "${_jpegtran_root}/bin/jpegtran.exe"
        "${JANUS_JPEG62_DLL}")
    message(STATUS "JanusPic: jpegtran -> ${_jpegtran_root}/bin（无损 JPEG 旋转启用）")
    set(JANUS_HAS_JPEGTRAN ON)
else()
    message(STATUS "JanusPic: jpegtran.exe/jpeg62.dll not found under ${_jpegtran_root}/bin — 无损 JPEG 旋转禁用。")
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
