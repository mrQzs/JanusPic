#pragma once

#include <cstdint>

struct OH_NativeXComponent;
struct OH_NativeXComponent_TouchEvent {
    int32_t id = 0;
};

typedef struct OH_NativeXComponent_Callback {
    void (*OnSurfaceCreated)(OH_NativeXComponent* component, void* window);
    void (*OnSurfaceChanged)(OH_NativeXComponent* component, void* window);
    void (*OnSurfaceDestroyed)(OH_NativeXComponent* component, void* window);
    void (*DispatchTouchEvent)(OH_NativeXComponent* component, void* window);
} OH_NativeXComponent_Callback;

#define OH_XCOMPONENT_ID_LEN_MAX 128
#define OH_NATIVEXCOMPONENT_RESULT_SUCCESS 0

inline int32_t OH_NativeXComponent_GetXComponentId(OH_NativeXComponent*, char* id, uint64_t* size) {
    if (id && size && *size > 0) id[0] = '\0';
    return -1;
}
inline int32_t OH_NativeXComponent_GetXComponentSize(OH_NativeXComponent*, const void*, uint64_t* w, uint64_t* h) {
    if (w) *w = 0;
    if (h) *h = 0;
    return -1;
}
inline int32_t OH_NativeXComponent_GetTouchEvent(OH_NativeXComponent*, const void*, OH_NativeXComponent_TouchEvent*) {
    return -1;
}
inline int32_t OH_NativeXComponent_RegisterCallback(OH_NativeXComponent*, OH_NativeXComponent_Callback*) {
    return 0;
}
