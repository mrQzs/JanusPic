#pragma once

// libexif 测试支撑(见 SafeSaver.cpp 同名说明):
// 1) exifFree:exif_data_save_data 的输出缓冲由 exif-12.dll(Release CRT)
//    分配,Debug 构建下 exe 侧 free/std::free 跨堆释放是 UB,会触发
//    _CrtIsValidHeapPointer 断言弹窗;必须经 libexif 自身分配器释放。
// 2) failFastOnCrtReports:CRT 断言/错误改为「打印 stderr 后 abort」。
//    无人值守跑测试时断言弹窗会与输入法/手写服务(MSCTF)死锁,进程无限
//    挂起;而仅改写报告目标又会让断言路径继续执行 UB。快速失败两者皆免。

#include <libexif/exif-mem.h>

#if defined(_MSC_VER) && defined(_DEBUG)
#include <crtdbg.h>

#include <cstdio>
#include <cstdlib>
#endif

namespace janus::test {

inline void exifFree(void* p) {
    if (!p) return;
    ExifMem* mem = exif_mem_new_default();   // free 指针指向 libexif DLL 内部,与分配同堆
    if (!mem) return;                        // OOM:宁泄漏勿空指针调用
    exif_mem_free(mem, p);
    exif_mem_unref(mem);
}

#if defined(_MSC_VER) && defined(_DEBUG)
inline int crtFailFastHook(int reportType, char* message, int* returnValue) {
    if (reportType == _CRT_ERROR || reportType == _CRT_ASSERT) {
        std::fprintf(stderr, "CRT %s: %s\n",
                     reportType == _CRT_ASSERT ? "assert" : "error",
                     message ? message : "(no message)");
        std::fflush(stderr);
        std::abort();
    }
    if (returnValue) *returnValue = 0;
    return 0;   // 未处理:警告等其余类型走默认处理链
}
#endif

inline void failFastOnCrtReports() {
#if defined(_MSC_VER) && defined(_DEBUG)
    _CrtSetReportHook(crtFailFastHook);
#endif
}

}  // namespace janus::test
