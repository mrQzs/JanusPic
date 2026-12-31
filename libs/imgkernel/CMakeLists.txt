# janus-imgkernel — T11 自研图像算法核(静态库,设计 T11 §2.1/§3)。
# 只被 4 个算法插件与测试私链,不入 core ABI 面;依赖 Qt6::Gui
# 以及 janus-base 的进程级并发预算。
# 不挂 janus_apply_lto:MSVC 静态库 /GL 会把 LTCG 传染给所有消费方,而
# 测试目标按 T10.3 定案不开 LTO;插件消费面的跨 TU 优化由插件自身 IPO 承担。

add_library(janus-imgkernel STATIC
    include/janus/imgkernel/Clahe.h
    include/janus/imgkernel/Kmeans.h
    include/janus/imgkernel/Resample.h
    include/janus/imgkernel/Retinex.h
    include/janus/imgkernel/ScrollStitchMatcher.h
    include/janus/imgkernel/Warp.h
    src/Clahe.cpp
    src/ImgKernelSimd.h
    src/KernelMath.h
    src/Kmeans.cpp
    src/Resample.cpp
    src/Retinex.cpp
    src/ScrollStitchMatcher.cpp
    src/Warp.cpp
)
add_library(janus::imgkernel ALIAS janus-imgkernel)

target_include_directories(janus-imgkernel
    PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
)
target_link_libraries(janus-imgkernel PUBLIC Qt6::Gui janus::janus-base)

set_target_properties(janus-imgkernel PROPERTIES
    POSITION_INDEPENDENT_CODE ON    # 消费方是 MODULE 插件
    DEBUG_POSTFIX             "d"
)

if(MSVC)
    target_compile_options(janus-imgkernel PRIVATE "/fp:precise")
elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang|AppleClang")
    target_compile_options(janus-imgkernel PRIVATE "-ffp-contract=off")
endif()

janus_target_simd_sources(janus-imgkernel
    SSE42 src/ImgKernelSimd_sse42.cpp
    AVX2  src/ImgKernelSimd_avx2.cpp
    NEON  src/ImgKernelSimd_neon.cpp
)
