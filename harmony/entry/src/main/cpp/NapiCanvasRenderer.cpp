#include "NapiCanvasRenderer.h"
#include "NapiCoreHost.h"

#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/IImagePyramid.h"
#include "janus/core/IImageSource.h"

#include <QImage>
#include <QString>

#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <hilog/log.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>
#include <vector>

namespace janus::harmony {
namespace {

constexpr unsigned int kHiLogDomain = 0xD001100;
constexpr const char* kHiLogTag = "JanusNapiCanvas";
constexpr uint32_t kTileSize = 512;

constexpr const char* kResidencyVertexEssl300 = R"(#version 300 es
precision highp float;
layout(location = 0) in vec2 position;
layout(location = 1) in vec2 texCoord;
out vec2 uv;
out vec2 canvasPosition;
layout(std140) uniform Transform {
    mat4 mvp;
    mat4 logical;
    vec4 stage;
    vec4 checkerA;
    vec4 checkerB;
    vec4 options;
    vec4 checkerOrigin;
    vec4 textureTransform;
} transform;
void main() {
    uv = texCoord * transform.textureTransform.xy + transform.textureTransform.zw;
    canvasPosition = (transform.logical * vec4(position, 0.0, 1.0)).xy;
    gl_Position = transform.mvp * vec4(position, 0.0, 1.0);
}
)";

constexpr const char* kResidencyFragmentEssl300 = R"(#version 300 es
precision highp float;
in vec2 uv;
in vec2 canvasPosition;
out vec4 fragmentColor;
layout(std140) uniform Transform {
    mat4 mvp;
    mat4 logical;
    vec4 stage;
    vec4 checkerA;
    vec4 checkerB;
    vec4 options;
    vec4 checkerOrigin;
    vec4 textureTransform;
} transform;
uniform sampler2D imageTexture;
vec4 premultipliedTexel(ivec2 pos, ivec2 dims) {
    vec4 c = texelFetch(imageTexture, clamp(pos, ivec2(0), dims - ivec2(1)), 0);
    return transform.options.w > 0.5 ? c : vec4(c.rgb * c.a, c.a);
}
void main() {
    ivec2 dims = textureSize(imageTexture, 0);
    vec2 pos = uv * vec2(dims) - vec2(0.5);
    ivec2 base = ivec2(floor(pos));
    vec2 frac = fract(pos);
    vec4 top = mix(premultipliedTexel(base, dims),
                   premultipliedTexel(base + ivec2(1, 0), dims), frac.x);
    vec4 bot = mix(premultipliedTexel(base + ivec2(0, 1), dims),
                   premultipliedTexel(base + ivec2(1, 1), dims), frac.x);
    fragmentColor = mix(top, bot, frac.y);
    if (transform.options.x > 0.5) {
        vec3 bg = transform.stage.rgb;
        if (transform.options.y > 0.5) {
            vec2 cell = floor((canvasPosition - transform.checkerOrigin.xy) / transform.options.z);
            bg = mod(cell.x + cell.y, 2.0) < 1.0 ? transform.checkerA.rgb : transform.checkerB.rgb;
        }
        fragmentColor = vec4(fragmentColor.rgb + bg * (1.0 - fragmentColor.a), 1.0);
    }
}
)";

std::string queryComponentId(OH_NativeXComponent* component) {
    if (!component) return "janusCanvas";
    char idBuf[OH_XCOMPONENT_ID_LEN_MAX + 1] = {};
    uint64_t idSize = OH_XCOMPONENT_ID_LEN_MAX + 1;
    if (OH_NativeXComponent_GetXComponentId(component, idBuf, &idSize) == OH_NATIVEXCOMPONENT_RESULT_SUCCESS &&
        idBuf[0] != '\0') {
        return std::string(idBuf);
    }
    return "janusCanvas";
}

void onXComponentSurfaceCreated(OH_NativeXComponent* component, void* window) {
    uint64_t width = 0;
    uint64_t height = 0;
    OH_NativeXComponent_GetXComponentSize(component, window, &width, &height);
    NapiCanvasRenderer::instance().onSurfaceCreated(
        queryComponentId(component), static_cast<OH_NativeWindow*>(window), width, height);
}

void onXComponentSurfaceChanged(OH_NativeXComponent* component, void* window) {
    uint64_t width = 0;
    uint64_t height = 0;
    OH_NativeXComponent_GetXComponentSize(component, window, &width, &height);
    NapiCanvasRenderer::instance().onSurfaceChanged(
        queryComponentId(component), width, height);
}

void onXComponentSurfaceDestroyed(OH_NativeXComponent* component, void* /*window*/) {
    NapiCanvasRenderer::instance().onSurfaceDestroyed(queryComponentId(component));
}

void onXComponentDispatchTouch(OH_NativeXComponent* component, void* /*window*/) {
    OH_NativeXComponent_TouchEvent touchEvent{};
    if (OH_NativeXComponent_GetTouchEvent(component, nullptr, &touchEvent) == OH_NATIVEXCOMPONENT_RESULT_SUCCESS) {
        NapiCanvasRenderer::instance().requestRepaint(queryComponentId(component));
    }
}

OH_NativeXComponent_Callback g_xcomponentCallback = {
    &onXComponentSurfaceCreated,
    &onXComponentSurfaceChanged,
    &onXComponentSurfaceDestroyed,
    &onXComponentDispatchTouch,
};

GLuint compileGlesShader(GLenum type, const char* src) {
    GLuint shader = glCreateShader(type);
    if (!shader) return 0;
    glShaderSource(shader, 1, &src, nullptr);
    glCompileShader(shader);
    GLint compiled = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (compiled != GL_TRUE) {
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

void fillIdentityMatrix(float m[16]) {
    std::memset(m, 0, sizeof(float) * 16);
    m[0] = 1.0f;
    m[5] = 1.0f;
    m[10] = 1.0f;
    m[15] = 1.0f;
}

std::vector<std::pair<uint32_t, uint32_t>> collectPyramidLevels(
    janus::facade::CoreFacade* facade,
    const janus::facade::DocumentStateSnapshot& snap) {
    std::vector<std::pair<uint32_t, uint32_t>> levels;
    if (!snap.isModified && facade && facade->rawContext()) {
        if (auto* pyrDoc = dynamic_cast<const janus::core::IPyramidDocumentSession*>(
                facade->rawContext()->document())) {
            if (auto pyr = pyrDoc->currentPyramid()) {
                const QList<QSize> qLevels = pyr->levelSizes();
                levels.reserve(static_cast<size_t>(qLevels.size()));
                for (const QSize& s : qLevels) {
                    if (s.width() > 0 && s.height() > 0) {
                        levels.emplace_back(static_cast<uint32_t>(s.width()),
                                            static_cast<uint32_t>(s.height()));
                    }
                }
            }
        }
    }
    if (levels.empty() && snap.width > 0 && snap.height > 0) {
        uint32_t w = snap.width;
        uint32_t h = snap.height;
        while (w > 0 && h > 0) {
            levels.emplace_back(w, h);
            if (w == 1 && h == 1) break;
            w = w / 2u + (w % 2u);
            h = h / 2u + (h % 2u);
        }
    }
    return levels;
}

FetchedFrame fetchVisibleFrame(janus::facade::CoreFacade* facade,
                               uint64_t surfaceW, uint64_t surfaceH,
                               const ViewportTransform& vp) {
    FetchedFrame frame;
    if (!facade) return frame;

    const auto snap = facade->state();
    frame.docW = snap.width;
    frame.docH = snap.height;
    frame.revision = snap.stateRevision;

    auto* tp = facade->tileProvider();
    if (!tp) return frame;

    tp->setViewportHint(static_cast<uint32_t>(std::max<uint64_t>(1, surfaceW)),
                        static_cast<uint32_t>(std::max<uint64_t>(1, surfaceH)),
                        vp.zoom, vp.dpr);
    if (!snap.isOpen || snap.width == 0 || snap.height == 0) {
        return frame;
    }

    const auto levels = collectPyramidLevels(facade, snap);
    if (levels.empty()) return frame;

    const double sw = static_cast<double>(std::max<uint64_t>(1, surfaceW));
    const double sh = static_cast<double>(std::max<uint64_t>(1, surfaceH));
    const double dw = static_cast<double>(snap.width);
    const double dh = static_cast<double>(snap.height);

    const double fitScale = vp.fitToWindow ? std::min(sw / dw, sh / dh) : 1.0;
    const double effScale = std::max(0.05, fitScale * vp.zoom);
    const double drawW = std::max(1.0, dw * effScale);
    const double drawH = std::max(1.0, dh * effScale);

    // Pick the coarsest pyramid level whose dimensions still satisfy the target display size.
    int32_t chosenLevel = 0;
    for (int32_t i = 0; i < static_cast<int32_t>(levels.size()); ++i) {
        const auto [lw, lh] = levels[static_cast<size_t>(i)];
        if (static_cast<double>(lw) >= drawW && static_cast<double>(lh) >= drawH) {
            chosenLevel = i;
        } else {
            break;
        }
    }

    const double imgLeft = (sw - drawW) * 0.5 + vp.panX;
    const double imgTop = (sh - drawH) * 0.5 + vp.panY;
    const double u0 = std::clamp((0.0 - imgLeft) / drawW, 0.0, 1.0);
    const double u1 = std::clamp((sw - imgLeft) / drawW, 0.0, 1.0);
    const double v0 = std::clamp((0.0 - imgTop) / drawH, 0.0, 1.0);
    const double v1 = std::clamp((sh - imgTop) / drawH, 0.0, 1.0);
    if (u1 <= u0 || v1 <= v0) {
        return frame;
    }

    for (int32_t lvl = chosenLevel; lvl >= 0; --lvl) {
        const uint32_t levelW = levels[static_cast<size_t>(lvl)].first;
        const uint32_t levelH = levels[static_cast<size_t>(lvl)].second;
        const int32_t maxTx = static_cast<int32_t>((levelW + kTileSize - 1u) / kTileSize);
        const int32_t maxTy = static_cast<int32_t>((levelH + kTileSize - 1u) / kTileSize);
        if (maxTx <= 0 || maxTy <= 0) continue;

        const int32_t txStart = std::clamp(
            static_cast<int32_t>(std::floor((u0 * levelW) / kTileSize)), 0, maxTx - 1);
        const int32_t txEnd = std::clamp(
            static_cast<int32_t>(std::floor(std::max(0.0, u1 * levelW - 1e-6) / kTileSize)),
            0, maxTx - 1);
        const int32_t tyStart = std::clamp(
            static_cast<int32_t>(std::floor((v0 * levelH) / kTileSize)), 0, maxTy - 1);
        const int32_t tyEnd = std::clamp(
            static_cast<int32_t>(std::floor(std::max(0.0, v1 * levelH - 1e-6) / kTileSize)),
            0, maxTy - 1);

        std::vector<FetchedTile> fetched;
        fetched.reserve(static_cast<size_t>(txEnd - txStart + 1) *
                        static_cast<size_t>(tyEnd - tyStart + 1));
        bool allOk = true;
        for (int32_t ty = tyStart; ty <= tyEnd && allOk; ++ty) {
            for (int32_t tx = txStart; tx <= txEnd; ++tx) {
                janus::facade::TileRequest req;
                req.level = lvl;
                req.tileX = tx;
                req.tileY = ty;
                req.tileSize = kTileSize;
                req.generation = snap.stateRevision;
                FetchedTile ft;
                ft.tileX = tx;
                ft.tileY = ty;
                ft.tileSize = kTileSize;
                if (!tp->acquireTile(req, ft.pixels) || ft.pixels.empty()) {
                    allOk = false;
                    break;
                }
                fetched.push_back(std::move(ft));
            }
        }
        if (allOk && !fetched.empty()) {
            frame.level = lvl;
            frame.levelW = levelW;
            frame.levelH = levelH;
            frame.tiles = std::move(fetched);
            break;
        }
    }
    return frame;
}

FetchedFrame sliceImageToFrame(const QImage& sourceImg, uint64_t revision) {
    FetchedFrame frame;
    if (sourceImg.isNull() || sourceImg.width() <= 0 || sourceImg.height() <= 0) {
        return frame;
    }
    const QImage rgba = sourceImg.format() == QImage::Format_RGBA8888
        ? sourceImg
        : sourceImg.convertToFormat(QImage::Format_RGBA8888);
    if (rgba.isNull()) return frame;

    const uint32_t w = static_cast<uint32_t>(rgba.width());
    const uint32_t h = static_cast<uint32_t>(rgba.height());
    frame.docW = w;
    frame.docH = h;
    frame.levelW = w;
    frame.levelH = h;
    frame.level = 0;
    frame.revision = revision;

    const int32_t maxTx = static_cast<int32_t>((w + kTileSize - 1u) / kTileSize);
    const int32_t maxTy = static_cast<int32_t>((h + kTileSize - 1u) / kTileSize);
    for (int32_t ty = 0; ty < maxTy; ++ty) {
        for (int32_t tx = 0; tx < maxTx; ++tx) {
            const uint32_t x0 = static_cast<uint32_t>(tx) * kTileSize;
            const uint32_t y0 = static_cast<uint32_t>(ty) * kTileSize;
            const uint32_t tw = std::min(kTileSize, w - x0);
            const uint32_t th = std::min(kTileSize, h - y0);
            FetchedTile ft;
            ft.tileX = tx;
            ft.tileY = ty;
            ft.tileSize = kTileSize;
            ft.pixels.width = tw;
            ft.pixels.height = th;
            ft.pixels.strideBytes = tw * 4u;
            ft.pixels.format = janus::spi::PixelFormat::Rgba8888;
            ft.pixels.bytes.resize(static_cast<size_t>(ft.pixels.strideBytes) * th);
            for (uint32_t row = 0; row < th; ++row) {
                const uint8_t* src = rgba.constScanLine(static_cast<int>(y0 + row)) + static_cast<size_t>(x0) * 4u;
                std::memcpy(ft.pixels.bytes.data() + static_cast<size_t>(row) * ft.pixels.strideBytes,
                            src, ft.pixels.strideBytes);
            }
            frame.tiles.push_back(std::move(ft));
        }
    }
    return frame;
}

}  // namespace

void buildResidencyUbo(ResidencyTransformUbo& ubo,
                       uint64_t surfaceW, uint64_t surfaceH,
                       uint32_t docW, uint32_t docH,
                       const ViewportTransform& vp) {
    fillIdentityMatrix(ubo.mvp);
    fillIdentityMatrix(ubo.logical);

    const float sw = std::max(1.0f, static_cast<float>(surfaceW));
    const float sh = std::max(1.0f, static_cast<float>(surfaceH));
    const float dw = std::max(1.0f, static_cast<float>(docW));
    const float dh = std::max(1.0f, static_cast<float>(docH));

    double scale = vp.zoom;
    if (vp.fitToWindow) {
        scale = std::min(static_cast<double>(sw) / dw, static_cast<double>(sh) / dh) * vp.zoom;
    }
    scale = std::max(0.05, scale);
    const float sx = static_cast<float>((dw * scale) / sw);
    const float sy = static_cast<float>((dh * scale) / sh);
    ubo.mvp[0] = sx;
    ubo.mvp[5] = sy;
    ubo.mvp[12] = static_cast<float>((vp.panX * 2.0) / sw);
    ubo.mvp[13] = static_cast<float>((-vp.panY * 2.0) / sh);

    // Map quad coordinates through mvp into logical surface pixel space [0, sw/dpr] x [0, sh/dpr]
    // so the 16px checkerboard stays crisp at 16 logical pixels (matching residency.{vert,frag}).
    const float dpr = static_cast<float>(vp.dpr > 0.0 ? vp.dpr : 1.0);
    const float logicalW = sw / dpr;
    const float logicalH = sh / dpr;
    ubo.logical[0] = (logicalW * 0.5f) * ubo.mvp[0];
    ubo.logical[5] = (-logicalH * 0.5f) * ubo.mvp[5];
    ubo.logical[10] = 1.0f;
    ubo.logical[12] = (logicalW * 0.5f) * (ubo.mvp[12] + 1.0f);
    ubo.logical[13] = (logicalH * 0.5f) * (1.0f - ubo.mvp[13]);
    ubo.logical[15] = 1.0f;

    ubo.stage[0] = 0.086f;
    ubo.stage[1] = 0.086f;
    ubo.stage[2] = 0.086f;
    ubo.stage[3] = 1.0f;

    ubo.checkerA[0] = 0.16f;
    ubo.checkerA[1] = 0.16f;
    ubo.checkerA[2] = 0.18f;
    ubo.checkerA[3] = 1.0f;

    ubo.checkerB[0] = 0.22f;
    ubo.checkerB[1] = 0.22f;
    ubo.checkerB[2] = 0.24f;
    ubo.checkerB[3] = 1.0f;

    ubo.options[0] = 1.0f;   // composite background
    ubo.options[1] = 1.0f;   // checkerboard
    ubo.options[2] = 16.0f;  // checker cell size
    ubo.options[3] = 0.0f;   // straight alpha source

    ubo.checkerOrigin[0] = 0.0f;
    ubo.checkerOrigin[1] = 0.0f;
    ubo.checkerOrigin[2] = 0.0f;
    ubo.checkerOrigin[3] = 0.0f;

    ubo.textureTransform[0] = 1.0f;
    ubo.textureTransform[1] = 1.0f;
    ubo.textureTransform[2] = 0.0f;
    ubo.textureTransform[3] = 0.0f;
}

FetchedFrame fetchVisibleFrameForSurface(janus::facade::CoreFacade* facade,
                                         const std::string& surfaceId,
                                         uint64_t surfaceW, uint64_t surfaceH,
                                         const ViewportTransform& vp) {
    if (!facade || vp.pageOffset < 0) return FetchedFrame{};

    const int32_t effectiveOffset = vp.hasExplicitPageOffset
        ? vp.pageOffset
        : (vp.pageOffset != 0 ? vp.pageOffset : (surfaceId == "dualRightCanvas" ? 1 : 0));
    if (effectiveOffset == 0) {
        return fetchVisibleFrame(facade, surfaceW, surfaceH, vp);
    }

    const auto snap = facade->state();
    const int32_t targetPage = snap.currentPage + effectiveOffset;
    if (!snap.isOpen || targetPage < 0 || targetPage >= snap.pageCount || snap.path.empty()) {
        return FetchedFrame{};
    }
    if (targetPage == snap.currentPage) {
        return fetchVisibleFrame(facade, surfaceW, surfaceH, vp);
    }
    if (auto* ctx = facade->rawContext()) {
        if (auto* reg = ctx->imageSources()) {
            if (auto stream = reg->open(QString::fromStdString(snap.path))) {
                const QImage pageImg = stream->readFrame(targetPage);
                if (!pageImg.isNull()) {
                    return sliceImageToFrame(pageImg, snap.stateRevision);
                }
            }
        }
    }
    return FetchedFrame{};
}

struct NapiCanvasRenderer::Gles3SurfaceState {
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLContext glCtx = EGL_NO_CONTEXT;
    EGLSurface surface = EGL_NO_SURFACE;
    GLuint program = 0;
    GLuint ubo = 0;
    GLuint vao = 0;
    GLuint vbo = 0;
    GLuint texture = 0;
    bool initialized = false;
};

NapiCanvasRenderer& NapiCanvasRenderer::instance() {
    static NapiCanvasRenderer inst;
    return inst;
}

NapiCanvasRenderer::~NapiCanvasRenderer() {
    std::vector<std::shared_ptr<SurfaceContext>> toJoin;
    {
        std::lock_guard<std::mutex> lock(m_surfacesMutex);
        for (auto& [_, ctx] : m_surfaces) {
            toJoin.push_back(ctx);
        }
        m_surfaces.clear();
        m_pendingViewports.clear();
    }
    for (auto& ctx : toJoin) {
        {
            std::lock_guard<std::mutex> lk(ctx->mutex);
            ctx->destroyed = true;
        }
        ctx->cv.notify_all();
        if (ctx->renderThread.joinable()) {
            ctx->renderThread.join();
        }
    }
}

void NapiCanvasRenderer::registerXComponent(OH_NativeXComponent* xcomponent) {
    if (!xcomponent) return;
    OH_NativeXComponent_RegisterCallback(xcomponent, &g_xcomponentCallback);
    OH_LOG_Print(LOG_APP, LOG_INFO, kHiLogDomain, kHiLogTag,
                 "Registered OH_NativeXComponent_Callback for %{public}s",
                 queryComponentId(xcomponent).c_str());
}

void NapiCanvasRenderer::onSurfaceCreated(const std::string& surfaceId, OH_NativeWindow* window,
                                          uint64_t width, uint64_t height) {
    const std::string key = surfaceId.empty() ? std::string("janusCanvas") : surfaceId;
    onSurfaceDestroyed(key);

    auto ctx = std::make_shared<SurfaceContext>();
    ctx->id = key;
    ctx->window = window;
    ctx->width = std::max<uint64_t>(1, width);
    ctx->height = std::max<uint64_t>(1, height);
    ctx->dirty = true;
    ctx->gles = std::make_unique<Gles3SurfaceState>();

    {
        std::lock_guard<std::mutex> lock(m_surfacesMutex);
        auto pendingIt = m_pendingViewports.find(key);
        if (pendingIt != m_pendingViewports.end()) {
            ctx->viewport = pendingIt->second;
            m_pendingViewports.erase(pendingIt);
        }
        m_surfaces[key] = ctx;
    }

    ctx->renderThread = std::thread([this, ctx]() { renderLoop(ctx); });
    OH_LOG_Print(LOG_APP, LOG_INFO, kHiLogDomain, kHiLogTag,
                 "Surface created: %{public}s (%{public}llu x %{public}llu)",
                 key.c_str(),
                 static_cast<unsigned long long>(width),
                 static_cast<unsigned long long>(height));
}

void NapiCanvasRenderer::onSurfaceChanged(const std::string& surfaceId, uint64_t width, uint64_t height) {
    std::shared_ptr<SurfaceContext> ctx;
    {
        std::lock_guard<std::mutex> lock(m_surfacesMutex);
        const std::string key = surfaceId.empty() ? std::string("janusCanvas") : surfaceId;
        auto it = m_surfaces.find(key);
        if (it == m_surfaces.end()) return;
        ctx = it->second;
    }
    {
        std::lock_guard<std::mutex> lk(ctx->mutex);
        ctx->width = std::max<uint64_t>(1, width);
        ctx->height = std::max<uint64_t>(1, height);
        ctx->dirty = true;
    }
    ctx->cv.notify_one();
}

void NapiCanvasRenderer::onSurfaceDestroyed(const std::string& surfaceId) {
    std::shared_ptr<SurfaceContext> ctx;
    {
        std::lock_guard<std::mutex> lock(m_surfacesMutex);
        const std::string key = surfaceId.empty() ? std::string("janusCanvas") : surfaceId;
        auto it = m_surfaces.find(key);
        if (it == m_surfaces.end()) return;
        ctx = it->second;
        m_surfaces.erase(it);
        m_pendingViewports.erase(key);
    }
    {
        std::lock_guard<std::mutex> lk(ctx->mutex);
        ctx->destroyed = true;
    }
    ctx->cv.notify_all();
    if (ctx->renderThread.joinable()) {
        ctx->renderThread.join();
    }
}

void NapiCanvasRenderer::updateViewportTransform(const std::string& surfaceId, const ViewportTransform& tx) {
    std::shared_ptr<SurfaceContext> ctx;
    {
        std::lock_guard<std::mutex> lock(m_surfacesMutex);
        const std::string key = surfaceId.empty() ? std::string("janusCanvas") : surfaceId;
        auto it = m_surfaces.find(key);
        if (it == m_surfaces.end()) {
            m_pendingViewports[key] = tx;
            return;
        }
        ctx = it->second;
    }
    {
        std::lock_guard<std::mutex> lk(ctx->mutex);
        ctx->viewport = tx;
        ctx->dirty = true;
    }
    ctx->cv.notify_one();
}

ViewportTransform NapiCanvasRenderer::viewportTransform(const std::string& surfaceId) const {
    std::shared_ptr<SurfaceContext> ctx;
    {
        std::lock_guard<std::mutex> lock(m_surfacesMutex);
        const std::string key = surfaceId.empty() ? std::string("janusCanvas") : surfaceId;
        auto it = m_surfaces.find(key);
        if (it == m_surfaces.end()) {
            auto pit = m_pendingViewports.find(key);
            return pit != m_pendingViewports.end() ? pit->second : ViewportTransform{};
        }
        ctx = it->second;
    }
    std::lock_guard<std::mutex> lk(ctx->mutex);
    return ctx->viewport;
}

std::pair<uint64_t, uint64_t> NapiCanvasRenderer::surfaceSize(const std::string& surfaceId) const {
    std::shared_ptr<SurfaceContext> ctx;
    {
        std::lock_guard<std::mutex> lock(m_surfacesMutex);
        const std::string key = surfaceId.empty() ? std::string("janusCanvas") : surfaceId;
        auto it = m_surfaces.find(key);
        if (it == m_surfaces.end()) return {0, 0};
        ctx = it->second;
    }
    std::lock_guard<std::mutex> lk(ctx->mutex);
    return {ctx->width, ctx->height};
}

uint64_t NapiCanvasRenderer::repaintRequestCount(const std::string& surfaceId) const {
    std::shared_ptr<SurfaceContext> ctx;
    {
        std::lock_guard<std::mutex> lock(m_surfacesMutex);
        const std::string key = surfaceId.empty() ? std::string("janusCanvas") : surfaceId;
        auto it = m_surfaces.find(key);
        if (it == m_surfaces.end()) return 0;
        ctx = it->second;
    }
    std::lock_guard<std::mutex> lk(ctx->mutex);
    return ctx->repaintRequestCount;
}

uint64_t NapiCanvasRenderer::renderCycleCount(const std::string& surfaceId) const {
    std::shared_ptr<SurfaceContext> ctx;
    {
        std::lock_guard<std::mutex> lock(m_surfacesMutex);
        const std::string key = surfaceId.empty() ? std::string("janusCanvas") : surfaceId;
        auto it = m_surfaces.find(key);
        if (it == m_surfaces.end()) return 0;
        ctx = it->second;
    }
    std::lock_guard<std::mutex> lk(ctx->mutex);
    return ctx->renderCycleCount;
}

void NapiCanvasRenderer::clearPendingViewports() {
    std::lock_guard<std::mutex> lock(m_surfacesMutex);
    m_pendingViewports.clear();
}

void NapiCanvasRenderer::requestRepaint(const std::string& surfaceId) {
    std::vector<std::shared_ptr<SurfaceContext>> targets;
    {
        std::lock_guard<std::mutex> lock(m_surfacesMutex);
        if (surfaceId.empty()) {
            for (auto& [_, ctx] : m_surfaces) targets.push_back(ctx);
        } else {
            auto it = m_surfaces.find(surfaceId);
            if (it != m_surfaces.end()) targets.push_back(it->second);
        }
    }
    for (auto& ctx : targets) {
        {
            std::lock_guard<std::mutex> lk(ctx->mutex);
            ctx->dirty = true;
            ++ctx->repaintRequestCount;
        }
        ctx->cv.notify_one();
    }
}

void NapiCanvasRenderer::setPreferredBackend(RenderBackendKind backend) {
    m_preferredBackend.store(static_cast<int>(backend));
    if (backend == RenderBackendKind::Vulkan) {
        m_vulkanFallbackLogged.store(false);
    }
    requestRepaint();
}

std::string NapiCanvasRenderer::activeBackendName(const std::string& surfaceId) const {
    std::shared_ptr<SurfaceContext> ctx;
    {
        std::lock_guard<std::mutex> lock(m_surfacesMutex);
        const std::string key = surfaceId.empty() ? std::string("janusCanvas") : surfaceId;
        auto it = m_surfaces.find(key);
        if (it == m_surfaces.end()) return "CPU";
        ctx = it->second;
    }
    std::lock_guard<std::mutex> lk(ctx->mutex);
    switch (ctx->activeBackend) {
    case RenderBackendKind::Gles3:     return "GLES3";
    case RenderBackendKind::CpuBuffer: return "CPU";
    default:                           return "CPU";
    }
}

bool NapiCanvasRenderer::ensureGles3Initialized(SurfaceContext& ctx) {
    if (!ctx.window || !ctx.gles) return false;
    auto& gl = *ctx.gles;
    if (gl.initialized) {
        return eglMakeCurrent(gl.display, gl.surface, gl.surface, gl.glCtx) == EGL_TRUE;
    }

    EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (display == EGL_NO_DISPLAY) return false;
    if (!eglInitialize(display, nullptr, nullptr)) return false;

    const EGLint cfgAttribs[] = {
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RED_SIZE, 8,
        EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8,
        EGL_ALPHA_SIZE, 8,
        EGL_NONE
    };
    EGLConfig config = nullptr;
    EGLint numConfigs = 0;
    if (!eglChooseConfig(display, cfgAttribs, &config, 1, &numConfigs) || numConfigs == 0) {
        eglTerminate(display);
        return false;
    }
    const EGLint ctxAttribs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    EGLContext glCtx = eglCreateContext(display, config, EGL_NO_CONTEXT, ctxAttribs);
    if (glCtx == EGL_NO_CONTEXT) {
        eglTerminate(display);
        return false;
    }
    EGLSurface surface = eglCreateWindowSurface(
        display, config, reinterpret_cast<EGLNativeWindowType>(ctx.window), nullptr);
    if (surface == EGL_NO_SURFACE) {
        eglDestroyContext(display, glCtx);
        eglTerminate(display);
        return false;
    }
    if (!eglMakeCurrent(display, surface, surface, glCtx)) {
        eglDestroySurface(display, surface);
        eglDestroyContext(display, glCtx);
        eglTerminate(display);
        return false;
    }

    GLuint vs = compileGlesShader(GL_VERTEX_SHADER, kResidencyVertexEssl300);
    GLuint fs = compileGlesShader(GL_FRAGMENT_SHADER, kResidencyFragmentEssl300);
    GLuint prog = (vs && fs) ? glCreateProgram() : 0;
    bool linkedOk = false;
    if (prog) {
        glAttachShader(prog, vs);
        glAttachShader(prog, fs);
        glLinkProgram(prog);
        GLint linked = GL_FALSE;
        glGetProgramiv(prog, GL_LINK_STATUS, &linked);
        linkedOk = (linked == GL_TRUE);
    }
    if (vs) glDeleteShader(vs);
    if (fs) glDeleteShader(fs);
    if (!linkedOk) {
        if (prog) glDeleteProgram(prog);
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglDestroySurface(display, surface);
        eglDestroyContext(display, glCtx);
        eglTerminate(display);
        return false;
    }

    gl.display = display;
    gl.glCtx = glCtx;
    gl.surface = surface;
    gl.program = prog;
    glGenBuffers(1, &gl.ubo);
    glGenVertexArrays(1, &gl.vao);
    glGenBuffers(1, &gl.vbo);
    glGenTextures(1, &gl.texture);

    glBindVertexArray(gl.vao);
    glBindBuffer(GL_ARRAY_BUFFER, gl.vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(16 * sizeof(float)), nullptr, GL_DYNAMIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), nullptr);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float),
                          reinterpret_cast<const void*>(2 * sizeof(float)));

    glBindBuffer(GL_UNIFORM_BUFFER, gl.ubo);
    glBufferData(GL_UNIFORM_BUFFER, sizeof(ResidencyTransformUbo), nullptr, GL_DYNAMIC_DRAW);
    const GLuint blockIdx = glGetUniformBlockIndex(gl.program, "Transform");
    if (blockIdx != GL_INVALID_INDEX) {
        glUniformBlockBinding(gl.program, blockIdx, 0);
        glBindBufferBase(GL_UNIFORM_BUFFER, 0, gl.ubo);
    }

    glBindTexture(GL_TEXTURE_2D, gl.texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    gl.initialized = true;
    return true;
}

void NapiCanvasRenderer::destroyGles3(SurfaceContext& ctx) {
    if (!ctx.gles || !ctx.gles->initialized) return;
    auto& gl = *ctx.gles;
    if (gl.display != EGL_NO_DISPLAY && gl.glCtx != EGL_NO_CONTEXT && gl.surface != EGL_NO_SURFACE) {
        eglMakeCurrent(gl.display, gl.surface, gl.surface, gl.glCtx);
        if (gl.texture) glDeleteTextures(1, &gl.texture);
        if (gl.vbo) glDeleteBuffers(1, &gl.vbo);
        if (gl.vao) glDeleteVertexArrays(1, &gl.vao);
        if (gl.ubo) glDeleteBuffers(1, &gl.ubo);
        if (gl.program) glDeleteProgram(gl.program);
        eglMakeCurrent(gl.display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglDestroySurface(gl.display, gl.surface);
        eglDestroyContext(gl.display, gl.glCtx);
        eglTerminate(gl.display);
    }
    gl = Gles3SurfaceState{};
}

bool NapiCanvasRenderer::renderFrameGles3(SurfaceContext& ctx, const FetchedFrame& frame,
                                          uint64_t surfaceW, uint64_t surfaceH,
                                          const ViewportTransform& vp) {
    if (!ensureGles3Initialized(ctx)) return false;
    auto& gl = *ctx.gles;

    glViewport(0, 0, static_cast<GLsizei>(surfaceW), static_cast<GLsizei>(surfaceH));
    glClearColor(0.086f, 0.086f, 0.086f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    if (!frame.tiles.empty() && frame.levelW > 0 && frame.levelH > 0) {
        ResidencyTransformUbo ubo{};
        buildResidencyUbo(ubo, surfaceW, surfaceH, frame.docW, frame.docH, vp);

        glUseProgram(gl.program);
        glBindBuffer(GL_UNIFORM_BUFFER, gl.ubo);
        glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(ResidencyTransformUbo), &ubo);
        glBindBufferBase(GL_UNIFORM_BUFFER, 0, gl.ubo);

        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, gl.texture);
        glBindVertexArray(gl.vao);
        glBindBuffer(GL_ARRAY_BUFFER, gl.vbo);

        for (const FetchedTile& tile : frame.tiles) {
            if (tile.pixels.empty() || tile.pixels.width == 0 || tile.pixels.height == 0) continue;

            const double nx0 = static_cast<double>(tile.tileX * tile.tileSize) / frame.levelW;
            const double nx1 = static_cast<double>(tile.tileX * tile.tileSize + tile.pixels.width) / frame.levelW;
            const double ny0 = static_cast<double>(tile.tileY * tile.tileSize) / frame.levelH;
            const double ny1 = static_cast<double>(tile.tileY * tile.tileSize + tile.pixels.height) / frame.levelH;

            const float qx0 = -1.0f + 2.0f * static_cast<float>(nx0);
            const float qx1 = -1.0f + 2.0f * static_cast<float>(nx1);
            const float qy1 = 1.0f - 2.0f * static_cast<float>(ny0);
            const float qy0 = 1.0f - 2.0f * static_cast<float>(ny1);

            const float quadVerts[] = {
                qx0, qy0, 0.0f, 1.0f,
                qx1, qy0, 1.0f, 1.0f,
                qx0, qy1, 0.0f, 0.0f,
                qx1, qy1, 1.0f, 0.0f,
            };
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8,
                         static_cast<GLsizei>(tile.pixels.width),
                         static_cast<GLsizei>(tile.pixels.height),
                         0, GL_RGBA, GL_UNSIGNED_BYTE, tile.pixels.bytes.data());
            glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(quadVerts), quadVerts);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        }
    }

    if (eglSwapBuffers(gl.display, gl.surface) != EGL_TRUE) {
        destroyGles3(ctx);
        return false;
    }
    return true;
}

void renderFrameToRgbaBuffer(uint8_t* dstBase, uint32_t dstStride,
                             int32_t w, int32_t h,
                             const FetchedFrame& frame,
                             const ViewportTransform& vp) {
    if (!dstBase || w <= 0 || h <= 0) return;
    if (dstStride == 0) {
        dstStride = static_cast<uint32_t>(w * 4);
    }
    for (int32_t y = 0; y < h; ++y) {
        uint8_t* row = dstBase + static_cast<size_t>(y) * dstStride;
        for (int32_t x = 0; x < w; ++x) {
            row[x * 4 + 0] = 22;
            row[x * 4 + 1] = 22;
            row[x * 4 + 2] = 22;
            row[x * 4 + 3] = 255;
        }
    }

    if (!frame.tiles.empty() && frame.docW > 0 && frame.docH > 0 &&
        frame.levelW > 0 && frame.levelH > 0) {
        const double fitScale = vp.fitToWindow
            ? std::min(static_cast<double>(w) / std::max(1u, frame.docW),
                       static_cast<double>(h) / std::max(1u, frame.docH))
            : 1.0;
        const double effScale = std::max(0.05, fitScale * vp.zoom);
        const double drawW = std::max(1.0, frame.docW * effScale);
        const double drawH = std::max(1.0, frame.docH * effScale);
        const double imgLeft = (w - drawW) * 0.5 + vp.panX;
        const double imgTop = (h - drawH) * 0.5 + vp.panY;

        for (const FetchedTile& tile : frame.tiles) {
            if (tile.pixels.empty() || tile.pixels.width == 0 || tile.pixels.height == 0) continue;

            const double nx0 = static_cast<double>(tile.tileX * tile.tileSize) / frame.levelW;
            const double nx1 = static_cast<double>(tile.tileX * tile.tileSize + tile.pixels.width) / frame.levelW;
            const double ny0 = static_cast<double>(tile.tileY * tile.tileSize) / frame.levelH;
            const double ny1 = static_cast<double>(tile.tileY * tile.tileSize + tile.pixels.height) / frame.levelH;

            const int32_t tileOffX = static_cast<int32_t>(std::lround(imgLeft + nx0 * drawW));
            const int32_t tileEndX = static_cast<int32_t>(std::lround(imgLeft + nx1 * drawW));
            const int32_t tileOffY = static_cast<int32_t>(std::lround(imgTop + ny0 * drawH));
            const int32_t tileEndY = static_cast<int32_t>(std::lround(imgTop + ny1 * drawH));
            const int32_t tileDrawW = std::max(1, tileEndX - tileOffX);
            const int32_t tileDrawH = std::max(1, tileEndY - tileOffY);

            const int32_t x0 = std::max(0, tileOffX);
            const int32_t y0 = std::max(0, tileOffY);
            const int32_t x1 = std::min(w, tileEndX);
            const int32_t y1 = std::min(h, tileEndY);

            for (int32_t y = y0; y < y1; ++y) {
                const uint32_t sy = std::min(
                    tile.pixels.height - 1u,
                    static_cast<uint32_t>(((y - tileOffY) * static_cast<int64_t>(tile.pixels.height)) / tileDrawH));
                const uint8_t* srcRow = tile.pixels.bytes.data() + static_cast<size_t>(sy) * tile.pixels.strideBytes;
                uint8_t* dstRow = dstBase + static_cast<size_t>(y) * dstStride;
                for (int32_t x = x0; x < x1; ++x) {
                    const uint32_t sx = std::min(
                        tile.pixels.width - 1u,
                        static_cast<uint32_t>(((x - tileOffX) * static_cast<int64_t>(tile.pixels.width)) / tileDrawW));
                    const uint8_t* sp = srcRow + sx * 4u;
                    uint8_t* dp = dstRow + x * 4;
                    const uint32_t a = sp[3];
                    dp[0] = static_cast<uint8_t>((sp[0] * a + dp[0] * (255u - a)) / 255u);
                    dp[1] = static_cast<uint8_t>((sp[1] * a + dp[1] * (255u - a)) / 255u);
                    dp[2] = static_cast<uint8_t>((sp[2] * a + dp[2] * (255u - a)) / 255u);
                    dp[3] = 255;
                }
            }
        }
    }
}

bool NapiCanvasRenderer::renderFrameCpu(SurfaceContext& ctx, const FetchedFrame& frame,
                                        uint64_t surfaceW, uint64_t surfaceH,
                                        const ViewportTransform& vp) {
    if (!ctx.window) return false;
    const int32_t w = static_cast<int32_t>(std::max<uint64_t>(1, surfaceW));
    const int32_t h = static_cast<int32_t>(std::max<uint64_t>(1, surfaceH));

    OH_NativeWindow_NativeWindowHandleOpt(ctx.window, SET_BUFFER_GEOMETRY, w, h);
    OH_NativeWindow_NativeWindowHandleOpt(ctx.window, SET_FORMAT, NATIVEBUFFER_PIXEL_FMT_RGBA_8888);
    OH_NativeWindow_NativeWindowHandleOpt(
        ctx.window, SET_USAGE,
        NATIVEBUFFER_USAGE_CPU_READ | NATIVEBUFFER_USAGE_CPU_WRITE | NATIVEBUFFER_USAGE_MEM_DMA);

    OHNativeWindowBuffer* buffer = nullptr;
    int fenceFd = -1;
    if (OH_NativeWindow_NativeWindowRequestBuffer(ctx.window, &buffer, &fenceFd) != 0 || !buffer) {
        return false;
    }

    BufferHandle* handle = OH_NativeWindow_GetBufferHandleFromNative(buffer);
    if (!handle || !handle->virAddr) {
        OH_NativeWindow_NativeWindowAbortBuffer(ctx.window, buffer);
        return false;
    }

    auto* dstBase = static_cast<uint8_t*>(handle->virAddr);
    const uint32_t dstStride = handle->stride > 0
        ? static_cast<uint32_t>(handle->stride)
        : static_cast<uint32_t>(w * 4);
    renderFrameToRgbaBuffer(dstBase, dstStride, w, h, frame, vp);

    Region dirtyRegion{nullptr, 0};
    return OH_NativeWindow_NativeWindowFlushBuffer(ctx.window, buffer, fenceFd, dirtyRegion) == 0;
}

void NapiCanvasRenderer::renderLoop(const std::shared_ptr<SurfaceContext>& ctx) {
    while (true) {
        ViewportTransform vp{};
        uint64_t surfaceW = 0;
        uint64_t surfaceH = 0;
        {
            std::unique_lock<std::mutex> lk(ctx->mutex);
            ctx->cv.wait(lk, [&]() { return ctx->destroyed || ctx->dirty; });
            if (ctx->destroyed) break;
            ctx->dirty = false;
            vp = ctx->viewport;
            surfaceW = ctx->width;
            surfaceH = ctx->height;
        }

        FetchedFrame frame;
        NapiCoreHost::instance().invokeSyncOnHostThread([&]() {
            frame = fetchVisibleFrameForSurface(
                NapiCoreHost::instance().facade(), ctx->id, surfaceW, surfaceH, vp);
        });

        const auto pref = static_cast<RenderBackendKind>(m_preferredBackend.load());
        if (pref == RenderBackendKind::Vulkan && !m_vulkanFallbackLogged.exchange(true)) {
            OH_LOG_Print(LOG_APP, LOG_WARN, kHiLogDomain, kHiLogTag,
                         "Vulkan swapchain backend not yet implemented on HarmonyOS; falling back to GLES3/CPU");
        }

        RenderBackendKind usedBackend = RenderBackendKind::CpuBuffer;
        bool rendered = false;
        if (pref != RenderBackendKind::CpuBuffer) {
            if (renderFrameGles3(*ctx, frame, surfaceW, surfaceH, vp)) {
                usedBackend = RenderBackendKind::Gles3;
                rendered = true;
            }
        }
        if (!rendered) {
            destroyGles3(*ctx);
            if (renderFrameCpu(*ctx, frame, surfaceW, surfaceH, vp)) {
                usedBackend = RenderBackendKind::CpuBuffer;
            }
        }
        bool notifyBackend = false;
        {
            std::lock_guard<std::mutex> lk(ctx->mutex);
            notifyBackend = (ctx->activeBackend != usedBackend) || !ctx->backendNotified;
            ctx->activeBackend = usedBackend;
            ctx->backendNotified = true;
            ++ctx->renderCycleCount;
        }
        if (notifyBackend) {
            const char* backendLabel = (usedBackend == RenderBackendKind::Gles3) ? "GLES3" : "CPU";
            NapiCoreHost::instance().emitJsEvent(
                "renderer.backend",
                std::string("{\"surfaceId\":\"") + ctx->id + "\",\"backend\":\"" + backendLabel + "\"}");
        }
    }
    destroyGles3(*ctx);
}

napi_value NapiCanvasRenderer::napiViewportUpdateTransform(napi_env env, napi_callback_info info) {
    size_t argc = 7;
    napi_value args[7]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    ViewportTransform tx;
    std::string surfaceId = "janusCanvas";
    if (argc >= 1) napi_get_value_double(env, args[0], &tx.zoom);
    if (argc >= 2) napi_get_value_double(env, args[1], &tx.panX);
    if (argc >= 3) napi_get_value_double(env, args[2], &tx.panY);
    if (argc >= 4) napi_get_value_double(env, args[3], &tx.dpr);
    if (argc >= 5) napi_get_value_bool(env, args[4], &tx.fitToWindow);
    if (argc >= 6) {
        const std::string s = napiGetStringUtf8(env, args[5]);
        if (!s.empty()) surfaceId = s;
    }
    if (argc >= 7) {
        int32_t offset = 0;
        if (napi_get_value_int32(env, args[6], &offset) == napi_ok) {
            tx.pageOffset = offset;
            tx.hasExplicitPageOffset = true;
        }
    }
    instance().updateViewportTransform(surfaceId, tx);
    napi_value undef = nullptr;
    napi_get_undefined(env, &undef);
    return undef;
}

napi_value NapiCanvasRenderer::napiRequestRender(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    const std::string surfaceId = argc >= 1 ? napiGetStringUtf8(env, args[0]) : std::string{};
    instance().requestRepaint(surfaceId);
    napi_value undef = nullptr;
    napi_get_undefined(env, &undef);
    return undef;
}

napi_value NapiCanvasRenderer::napiSetRenderBackend(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    const std::string mode = argc >= 1 ? napiGetStringUtf8(env, args[0]) : std::string("auto");
    RenderBackendKind kind = RenderBackendKind::Auto;
    if (mode == "vulkan" || mode == "Vulkan") kind = RenderBackendKind::Vulkan;
    else if (mode == "gles3" || mode == "GLES3") kind = RenderBackendKind::Gles3;
    else if (mode == "cpu" || mode == "CPU") kind = RenderBackendKind::CpuBuffer;
    instance().setPreferredBackend(kind);
    napi_value undef = nullptr;
    napi_get_undefined(env, &undef);
    return undef;
}

napi_value NapiCanvasRenderer::napiGetRenderBackend(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    const std::string surfaceId = argc >= 1 ? napiGetStringUtf8(env, args[0]) : std::string{};
    return napiMakeString(env, instance().activeBackendName(surfaceId));
}

}  // namespace janus::harmony
