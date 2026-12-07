#pragma once

#include <cstdint>

struct OH_NativeWindow;
struct OHNativeWindowBuffer;

typedef struct {
    int32_t stride;
    void* virAddr;
} BufferHandle;

typedef struct {
    void* rects;
    int32_t rectNumber;
} Region;

#define SET_BUFFER_GEOMETRY 1
#define SET_FORMAT 2
#define SET_USAGE 3
#define NATIVEBUFFER_PIXEL_FMT_RGBA_8888 12
#define NATIVEBUFFER_USAGE_CPU_READ (1ULL << 0)
#define NATIVEBUFFER_USAGE_CPU_WRITE (1ULL << 1)
#define NATIVEBUFFER_USAGE_MEM_DMA (1ULL << 3)

inline int32_t OH_NativeWindow_NativeWindowHandleOpt(OH_NativeWindow*, int, ...) { return 0; }
inline int32_t OH_NativeWindow_NativeWindowRequestBuffer(OH_NativeWindow*, OHNativeWindowBuffer**, int*) { return -1; }
inline BufferHandle* OH_NativeWindow_GetBufferHandleFromNative(OHNativeWindowBuffer*) { return nullptr; }
inline int32_t OH_NativeWindow_NativeWindowAbortBuffer(OH_NativeWindow*, OHNativeWindowBuffer*) { return 0; }
inline int32_t OH_NativeWindow_NativeWindowFlushBuffer(OH_NativeWindow*, OHNativeWindowBuffer*, int, Region) { return -1; }
