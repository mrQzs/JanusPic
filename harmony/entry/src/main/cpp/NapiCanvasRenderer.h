#pragma once

#include "janus/spi/SpiTypes.h"

#include <ace/xcomponent/native_interface_xcomponent.h>
#include <napi/native_api.h>
#include <native_window/external_window.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace janus::facade {
class CoreFacade;
}  // namespace janus::facade

namespace janus::harmony {

// Matches ui/resources/shaders/residency.{vert,frag} std140 uniform Transform (224 bytes).
struct alignas(16) ResidencyTransformUbo {
    float mvp[16];
    float logical[16];
    float stage[4];
    float checkerA[4];
    float checkerB[4];
    float options[4];
    float checkerOrigin[4];
    float textureTransform[4];
};
static_assert(sizeof(ResidencyTransformUbo) == 224, "ResidencyTransformUbo must match 224-byte std140 layout");

enum class RenderBackendKind {
    Auto = 0,
    Vulkan,
    Gles3,
    CpuBuffer
};

struct ViewportTransform {
    double zoom = 1.0;
    double panX = 0.0;
    double panY = 0.0;
    double dpr = 1.0;
    bool fitToWindow = true;
    int32_t pageOffset = 0;
    bool hasExplicitPageOffset = false;
};

struct FetchedTile {
    int32_t tileX = 0;
    int32_t tileY = 0;
    uint32_t tileSize = 512;
    janus::spi::PixelBuffer pixels;
};

struct FetchedFrame {
    uint32_t docW = 0;
    uint32_t docH = 0;
    uint32_t levelW = 0;
    uint32_t levelH = 0;
    int32_t level = 0;
    uint64_t revision = 0;
    std::vector<FetchedTile> tiles;
};

class NapiCanvasRenderer final {
public:
    static NapiCanvasRenderer& instance();

    NapiCanvasRenderer(const NapiCanvasRenderer&) = delete;
    NapiCanvasRenderer& operator=(const NapiCanvasRenderer&) = delete;

    void registerXComponent(OH_NativeXComponent* xcomponent);
    void onSurfaceCreated(const std::string& surfaceId, OH_NativeWindow* window,
                          uint64_t width, uint64_t height);
    void onSurfaceChanged(const std::string& surfaceId, uint64_t width, uint64_t height);
    void onSurfaceDestroyed(const std::string& surfaceId);

    void updateViewportTransform(const std::string& surfaceId, const ViewportTransform& tx);
    ViewportTransform viewportTransform(const std::string& surfaceId = {}) const;
    std::pair<uint64_t, uint64_t> surfaceSize(const std::string& surfaceId = {}) const;
    uint64_t repaintRequestCount(const std::string& surfaceId = {}) const;
    uint64_t renderCycleCount(const std::string& surfaceId = {}) const;
    void clearPendingViewports();
    void requestRepaint(const std::string& surfaceId = {});
    void setPreferredBackend(RenderBackendKind backend);
    std::string activeBackendName(const std::string& surfaceId = {}) const;

    static napi_value napiViewportUpdateTransform(napi_env env, napi_callback_info info);
    static napi_value napiRequestRender(napi_env env, napi_callback_info info);
    static napi_value napiSetRenderBackend(napi_env env, napi_callback_info info);
    static napi_value napiGetRenderBackend(napi_env env, napi_callback_info info);

private:
    NapiCanvasRenderer() = default;
    ~NapiCanvasRenderer();

    struct Gles3SurfaceState;
    struct SurfaceContext {
        std::string id;
        OH_NativeWindow* window = nullptr;
        uint64_t width = 0;
        uint64_t height = 0;
        ViewportTransform viewport{};
        bool dirty = true;
        bool destroyed = false;
        bool backendNotified = false;
        uint64_t repaintRequestCount = 0;
        uint64_t renderCycleCount = 0;
        RenderBackendKind activeBackend = RenderBackendKind::CpuBuffer;
        std::unique_ptr<Gles3SurfaceState> gles;
        std::thread renderThread;
        std::mutex mutex;
        std::condition_variable cv;
    };

    void renderLoop(const std::shared_ptr<SurfaceContext>& ctx);
    bool ensureGles3Initialized(SurfaceContext& ctx);
    void destroyGles3(SurfaceContext& ctx);
    bool renderFrameCpu(SurfaceContext& ctx, const FetchedFrame& frame,
                        uint64_t surfaceW, uint64_t surfaceH, const ViewportTransform& vp);
    bool renderFrameGles3(SurfaceContext& ctx, const FetchedFrame& frame,
                          uint64_t surfaceW, uint64_t surfaceH, const ViewportTransform& vp);

    mutable std::mutex m_surfacesMutex;
    std::unordered_map<std::string, std::shared_ptr<SurfaceContext>> m_surfaces;
    std::unordered_map<std::string, ViewportTransform> m_pendingViewports;
    std::atomic<int> m_preferredBackend{static_cast<int>(RenderBackendKind::Auto)};
    std::atomic<bool> m_vulkanFallbackLogged{false};
};

void buildResidencyUbo(ResidencyTransformUbo& ubo,
                       uint64_t surfaceW, uint64_t surfaceH,
                       uint32_t docW, uint32_t docH,
                       const ViewportTransform& vp);

FetchedFrame fetchVisibleFrameForSurface(janus::facade::CoreFacade* facade,
                                         const std::string& surfaceId,
                                         uint64_t surfaceW, uint64_t surfaceH,
                                         const ViewportTransform& vp);

void renderFrameToRgbaBuffer(uint8_t* dstBase, uint32_t dstStride,
                             int32_t width, int32_t height,
                             const FetchedFrame& frame,
                             const ViewportTransform& vp);

}  // namespace janus::harmony
