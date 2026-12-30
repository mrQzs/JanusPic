#include "RhiResidencyWidget.h"
#include "PyramidRenderer.h"
#include "UmaImageAllocator.h"
#include "janus/ui/GpuProbe.h"

#include <QColorSpace>
#include <QCoreApplication>
#include <QFile>
#include <QFloat16>
#include <QHash>
#include <QMatrix4x4>
#include <QPointer>
#include <QResizeEvent>
#include <QShowEvent>
#include <QTimer>
#include <QThread>
#include <QVBoxLayout>
#include <QWindow>
#ifdef JANUS_ENABLE_QRHI_WIDGET
#include <rhi/qrhi.h>
#include <rhi/qrhi_platform.h>
#include <rhi/qshader.h>
#include <qrhiwidget.h>
#if QT_CONFIG(vulkan) && __has_include(<vulkan/vulkan.h>)
#include <QVulkanInstance>
#endif
#endif
#include <array>
#include <algorithm>
#include <limits>
#include <cmath>

namespace janus::ui {
namespace {
constexpr qint64 kMaxSourceBytes = 64ll * 1024 * 1024;
constexpr int kMaxSourceDimension = 8192;
} // namespace

#ifdef JANUS_ENABLE_QRHI_WIDGET
namespace {
using Widget = RhiResidencyWidget;
using Result = Widget::ReadbackResult;
constexpr int kMaxReadbacks = 4;
constexpr qint64 kMaxReadbackBytes = 256ll * 1024 * 1024;
constexpr int kReadbackTimeoutMs = 5000;
constexpr int kUniformBytes = 320;
constexpr qint64 kMaximumTilePayload = 258ll * 258 * 4;
constexpr qint64 kMinimumPyramidBudget = 2 * (kMaximumTilePayload + kUniformBytes);

struct GpuTileKey {
    quint64 generation = 0;
    PyramidRenderer::TileKey tile;
    bool operator==(const GpuTileKey &) const = default;
    friend size_t qHash(const GpuTileKey &key, size_t seed = 0) noexcept
    { return qHashMulti(seed, key.generation, qHash(key.tile)); }
};

struct GpuTile {
    std::unique_ptr<QRhiTexture> texture;
    std::unique_ptr<QRhiBuffer> uniforms;
    std::unique_ptr<QRhiShaderResourceBindings> bindings;
    PyramidRenderer::VisibleTile metadata;
    quint64 used = 0;
    qint64 cost = 0;
    float alphaMode = 1.0f;
};

bool isHalfFloatTileFormat(QImage::Format fmt) noexcept
{
    return fmt == QImage::Format_RGBA16FPx4
        || fmt == QImage::Format_RGBA16FPx4_Premultiplied
        || fmt == QImage::Format_RGBX16FPx4;
}

bool isDeepOrFloatSourceFormat(QImage::Format fmt) noexcept
{
    return isHalfFloatTileFormat(fmt)
        || fmt == QImage::Format_RGBA64
        || fmt == QImage::Format_RGBA64_Premultiplied
        || fmt == QImage::Format_RGBX64
        || fmt == QImage::Format_Grayscale16
        || fmt == QImage::Format_RGBA32FPx4
        || fmt == QImage::Format_RGBA32FPx4_Premultiplied
        || fmt == QImage::Format_RGBX32FPx4;
}

bool isZeroCopyCpuTileFormat(QImage::Format fmt, bool allowHalfFloat = false) noexcept
{
    if (allowHalfFloat && isHalfFloatTileFormat(fmt))
        return true;
    switch (fmt) {
    case QImage::Format_RGBA8888:
    case QImage::Format_RGBA8888_Premultiplied:
    case QImage::Format_RGBX8888:
#if Q_BYTE_ORDER == Q_LITTLE_ENDIAN
    case QImage::Format_ARGB32:
    case QImage::Format_ARGB32_Premultiplied:
    case QImage::Format_RGB32:
#endif
        return true;
    default:
        return false;
    }
}

int texelByteWidth(QImage::Format fmt) noexcept
{
    return isHalfFloatTileFormat(fmt) ? 8 : 4;
}

bool isBgraStorageFormat(QImage::Format fmt) noexcept
{
#if Q_BYTE_ORDER == Q_LITTLE_ENDIAN
    return fmt == QImage::Format_ARGB32
        || fmt == QImage::Format_ARGB32_Premultiplied
        || fmt == QImage::Format_RGB32;
#else
    Q_UNUSED(fmt);
    return false;
#endif
}

float shaderAlphaModeForFormat(QImage::Format fmt) noexcept
{
    if (fmt == QImage::Format_RGB32 || fmt == QImage::Format_RGBX8888
        || fmt == QImage::Format_RGBX16FPx4)
        return 2.0f;
    if (fmt == QImage::Format_ARGB32_Premultiplied
        || fmt == QImage::Format_RGBA8888_Premultiplied
        || fmt == QImage::Format_RGBA16FPx4_Premultiplied)
        return 1.0f;
    return 0.0f;
}

QImage::Format rgbaEquivalentFormatFor(QImage::Format fmt) noexcept
{
    if (fmt == QImage::Format_RGB32 || fmt == QImage::Format_RGBX8888)
        return QImage::Format_RGBX8888;
    if (fmt == QImage::Format_ARGB32_Premultiplied
        || fmt == QImage::Format_RGBA8888_Premultiplied)
        return QImage::Format_RGBA8888_Premultiplied;
    return QImage::Format_RGBA8888;
}

QImage convertBgraToRgbaEquivalent(const QImage &img)
{
    return img.convertToFormat(rgbaEquivalentFormatFor(img.format()));
}

QRhiWidget::Api toQtApi(Widget::Backend backend)
{
    switch (backend) {
    case Widget::Backend::OpenGL: return QRhiWidget::Api::OpenGL;
    case Widget::Backend::Metal: return QRhiWidget::Api::Metal;
    case Widget::Backend::Vulkan: return QRhiWidget::Api::Vulkan;
    case Widget::Backend::Direct3D11: return QRhiWidget::Api::Direct3D11;
    case Widget::Backend::Direct3D12: return QRhiWidget::Api::Direct3D12;
    case Widget::Backend::Null: return QRhiWidget::Api::Null;
    }
    return QRhiWidget::Api::Null;
}

Widget::Backend fromQtApi(QRhiWidget::Api api)
{
    switch (api) {
    case QRhiWidget::Api::OpenGL: return Widget::Backend::OpenGL;
    case QRhiWidget::Api::Metal: return Widget::Backend::Metal;
    case QRhiWidget::Api::Vulkan: return Widget::Backend::Vulkan;
    case QRhiWidget::Api::Direct3D11: return Widget::Backend::Direct3D11;
    case QRhiWidget::Api::Direct3D12: return Widget::Backend::Direct3D12;
    case QRhiWidget::Api::Null: return Widget::Backend::Null;
    }
    return Widget::Backend::Null;
}

QShader loadShader(const char *path)
{
    QFile file(QString::fromLatin1(path));
    return file.open(QIODevice::ReadOnly) ? QShader::fromSerialized(file.readAll()) : QShader();
}

Result failure(const QString &reason, Result::Status status = Result::Status::Failed)
{
    return {Widget::ReadbackSource::None, {}, reason, status};
}

// Reservations outlive widget destruction when QRhi still owns a result
// pointer. Cancellation must not free a submitted QRhiReadbackResult.
struct ReadbackBudget {
    int count = 0;
    qint64 bytes = 0;
};
struct ReadbackRequest {
    quint64 id = 0;
    quint64 generation = 0;
    QSize size;
    QImage::Format format = QImage::Format_RGBA8888;
    QColorSpace colorSpace;
    int dotsPerMeterX = 0;
    int dotsPerMeterY = 0;
    qreal devicePixelRatio = 1;
    qint64 bytes = 0;
    bool reserved = false;
    bool submitted = false;
    bool terminal = false;
    std::shared_ptr<ReadbackBudget> budget;

    void releaseReservation()
    {
        if (!reserved)
            return;
        reserved = false;
        --budget->count;
        budget->bytes -= bytes;
    }
};

// QRhi can abandon a result without invoking completed (for example, a D3D11
// staging-allocation failure). Keep its pointer valid until backend teardown.
// The registry has no QWidget dependency and is retained by a QRhi cleanup
// callback. Cleanup itself runs BEFORE backend destruction, so orphan release
// is posted to the application event loop, after that destructor returns.
struct ReadbackRegistry {
    QHash<QRhiReadbackResult *, std::shared_ptr<ReadbackRequest>> entries;
    void releaseOrphans()
    {
        const auto remaining = std::exchange(entries, {});
        for (auto it = remaining.cbegin(); it != remaining.cend(); ++it) {
            it.value()->releaseReservation();
            delete it.key();
        }
    }
};

struct DeferredReadbackCleanup {
    std::shared_ptr<ReadbackRegistry> registry;
    bool queued = false;
    ~DeferredReadbackCleanup()
    {
        // Qt also destroys queued call captures when the receiver shuts down,
        // even when its event loop will no longer execute the call.
        if (queued)
            registry->releaseOrphans();
    }
};
} // namespace

class RhiResidencyWidget::Impl final : public QRhiWidget {
public:
    explicit Impl(RhiResidencyWidget *owner) : QRhiWidget(owner), m_owner(owner)
    {
        setApi(QRhiWidget::Api::Null);
        setMinimumSize(1, 1);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        connect(this, &QRhiWidget::renderFailed, this, [this] {
            failRequests(QStringLiteral("The rendering backend is unavailable."));
            setState(ResidencyState::CpuFallback);
            reportFailure(QStringLiteral("The rendering backend is unavailable."));
        });
        connect(this, &QRhiWidget::frameSubmitted, this, [this] {
            if (!m_framePending)
                return;
            m_framePending = false;
            const quint64 generation = m_renderedGeneration;
            const quint64 revision = m_renderedRevision;
            QMetaObject::invokeMethod(m_owner,
                [owner = QPointer<Widget>(m_owner), generation, revision] {
                    if (owner && owner->generation() == generation
                        && owner->presentationRevision() == revision
                        && owner->residencyState() == ResidencyState::TextureResident)
                        emit owner->frameSubmitted(generation, revision);
                }, Qt::QueuedConnection);
        });
    }

    ~Impl() override
    {
        // Backend destruction can still run readback callbacks. Mark every
        // request terminal before destroying any resources or QObject state.
        m_destroying = true;
        for (const auto &request : std::as_const(m_requests)) {
            request->terminal = true;
            if (!request->submitted)
                request->releaseReservation();
        }
        m_requests.clear();
        destroyResources();
#if QT_CONFIG(vulkan) && __has_include(<vulkan/vulkan.h>)
        if (m_vulkanInstance) {
            if (QWidget *top = window()) {
                if (QWindow *win = top->windowHandle(); win && win->vulkanInstance() == m_vulkanInstance.get())
                    win->setVulkanInstance(nullptr);
            }
            m_vulkanInstance.reset();
        }
#endif
    }

    Backend backend() const noexcept { return fromQtApi(api()); }
    bool setBackend(Backend backend)
    {
        if (api() == toQtApi(backend))
            return true;
        if (m_initialized || window()->isVisible())
            return false;
        if (backend == Backend::Vulkan) {
#if QT_CONFIG(vulkan) && __has_include(<vulkan/vulkan.h>)
            if (!m_vulkanInstance) {
                auto inst = std::make_unique<QVulkanInstance>();
                inst->setExtensions(QRhiVulkanInitParams::preferredInstanceExtensions());
                if (!inst->create())
                    return false;
                m_vulkanInstance = std::move(inst);
            }
            if (QWidget *top = window()) {
                if (QWindow *win = top->windowHandle(); win && !win->vulkanInstance())
                    win->setVulkanInstance(m_vulkanInstance.get());
            }
#else
            return false;
#endif
        }
        setApi(toQtApi(backend));
        return true;
    }
    QString activeBackendName() const { return m_backendName; }
    QString adapterName() const { return m_adapterName; }
    bool hardwareAccelerated() const noexcept { return m_hardwareAccelerated; }
    int maximumTextureDimension() const noexcept { return m_maximumDimension; }
    bool supportsSourceSizeWithBpp(const QSize &size, int bytesPerTexel) const noexcept
    {
        const int bpp = bytesPerTexel >= 8 ? 8 : 4;
        return size.width() > 0 && size.height() > 0
            && size.width() <= m_maximumDimension && size.height() <= m_maximumDimension
            && qint64(size.width()) * size.height() <= kMaxSourceBytes / bpp;
    }

    bool supportsSourceSize(const QSize &size) const noexcept
    {
        return supportsSourceSizeWithBpp(size, 4);
    }

    bool supportsSourceImage(const QImage &image) const noexcept
    {
        if (image.isNull())
            return false;
        const int bpp = (m_highDepthEnabled && isDeepOrFloatSourceFormat(image.format())) ? 8 : 4;
        return supportsSourceSizeWithBpp(image.size(), bpp);
    }

    void setTile(const QImage &tile)
    {
        disconnectPyramid();
        cancelRequests(QStringLiteral("The source image changed."));
        ++m_generation;
        // QRhi resource destruction on its owning GUI thread is safe outside
        // a render pass. Release immediately even when this widget is hidden;
        // submitted readback-result lifetimes are owned by the registry.
        destroyResources();
        ++m_presentationRevision;
        m_failureReported = false;
        m_framePending = false;
        // Reject before conversion/allocation. Oversized source remains an
        // implicitly shared CPU fallback, never a newly allocated RGBA copy.
        const bool supported = tile.isNull() || supportsSourceImage(tile);
        QImage prepared;
        if (!tile.isNull()) {
            if (!supported) {
                prepared = tile;
            } else if (m_highDepthEnabled && isDeepOrFloatSourceFormat(tile.format())) {
                if (isHalfFloatTileFormat(tile.format())) {
                    prepared = UmaImageAllocator::promoteIfEligible(tile);
                } else {
                    const QImage::Format targetFmt =
                        (tile.format() == QImage::Format_RGBX64 || tile.format() == QImage::Format_RGBX32FPx4)
                            ? QImage::Format_RGBX16FPx4
                        : (tile.format() == QImage::Format_RGBA64_Premultiplied
                           || tile.format() == QImage::Format_RGBA32FPx4_Premultiplied)
                            ? QImage::Format_RGBA16FPx4_Premultiplied
                            : QImage::Format_RGBA16FPx4;
                    prepared = UmaImageAllocator::promoteIfEligible(tile.convertToFormat(targetFmt));
                }
            } else if (isZeroCopyCpuTileFormat(tile.format())) {
                prepared = UmaImageAllocator::promoteIfEligible(tile);
            } else {
                prepared = UmaImageAllocator::promoteIfEligible(tile.convertToFormat(QImage::Format_RGBA8888));
            }
        }
        m_cpuTile = std::move(prepared);
        // Rebuild texture and bindings during the next render, where the QRhi
        // is guaranteed to be current. The existing frame can finish safely.
        m_textureDirty = true;
        m_uploadPending = supported && !m_cpuTile.isNull();
        m_gpuGeneration = 0;
        setState(m_uploadPending ? ResidencyState::UploadPending : ResidencyState::CpuFallback);
        if (!supported)
            reportFailure(QStringLiteral("The image exceeds the source texture size or memory limit."));
        else if (!tile.isNull() && m_cpuTile.isNull())
            reportFailure(QStringLiteral("The image could not be converted to the texture format."));
        update();
    }
    bool setPyramidSource(PyramidRenderer *renderer)
    {
        if (renderer && renderer->thread() != thread())
            return false;
        if (renderer && renderer == m_pyramid)
            return true;
        setTile({});
        if (!renderer)
            return true;
        m_pyramid = renderer;
        m_pyramidChangedConnection = connect(renderer, &PyramidRenderer::sourceChanged, this,
            [this] { synchronizePyramidSource(true); });
        m_pyramidUpdatedConnection = connect(renderer, &PyramidRenderer::updated, this, [this] {
            synchronizePyramidSource(false);
            update();
        });
        m_pyramidDestroyedConnection = connect(renderer, &QObject::destroyed, this,
            [this] { setTile({}); });
        synchronizePyramidSource(true);
        return true;
    }
    PyramidRenderer *pyramidSource() const noexcept { return m_pyramid; }
    void setPyramidCacheBudget(qint64 bytes)
    {
        const qint64 budget = qMax(kMinimumPyramidBudget, bytes);
        if (m_pyramidBudget == budget)
            return;
        m_pyramidBudget = budget;
        m_pyramidMaximumUploadBytes = 0;
        clearPyramidTextures();
        if (m_pyramid && !m_pyramidSourceSize.isEmpty())
            setState(ResidencyState::UploadPending);
        presentationChanged();
    }
    void setPyramidUploadBudget(qint64 bytes)
    {
        const qint64 budget = qMax(kMaximumTilePayload, bytes);
        if (m_pyramidUploadBudget == budget)
            return;
        m_pyramidUploadBudget = budget;
        m_pyramidMaximumUploadBytes = 0;
        clearPyramidTextures(); // overview size must also fit a single upload
        if (m_pyramid && !m_pyramidSourceSize.isEmpty())
            setState(ResidencyState::UploadPending);
        presentationChanged();
    }
    Widget::PyramidDiagnostics pyramidDiagnostics() const noexcept
    {
        return {m_pyramidGeneration, m_pyramidBytes, m_pyramidBudget,
            m_pyramidUploadBudget, m_pyramidLastUploadBytes, m_pyramidMaximumUploadBytes, m_pyramidTotalUploads,
            int(m_pyramidTiles.size()), m_pyramidVisibleTiles, m_pyramidDrawableTiles};
    }
    qint64 sourceTextureBytes() const noexcept
    {
        const qint64 bpp = (m_texture && m_texture->format() == QRhiTexture::RGBA16F) ? 8 : 4;
        qint64 bytes = m_texture ? qint64(m_texture->pixelSize().width()) * m_texture->pixelSize().height() * bpp : 0;
        bytes += m_pyramidBytes - kUniformBytes * (m_pyramidTiles.size() + (m_pyramidOverview ? 1 : 0));
        return bytes;
    }
    bool setSourceToViewportTransform(const QTransform &transform)
    {
        const qreal values[] = {transform.m11(), transform.m12(), transform.m13(),
            transform.m21(), transform.m22(), transform.m23(),
            transform.m31(), transform.m32(), transform.m33()};
        for (qreal value : values)
            if (!qIsFinite(value) || qAbs(value) > std::numeric_limits<float>::max() / (kMaxSourceDimension * 4.0))
                return false;
        if (!transform.isAffine() || !transform.isInvertible())
            return false;
        if (m_externalTransform && m_sourceToViewport == transform)
            return true;
        m_externalTransform = true;
        m_sourceToViewport = transform;
        presentationChanged();
        return true;
    }
    void resetSourceToViewportTransform()
    {
        if (!m_externalTransform)
            return;
        m_externalTransform = false;
        presentationChanged();
    }
    quint64 presentationRevision() const noexcept { return m_presentationRevision; }
    void setCanvasBackground(QColor stage, bool checkerEnabled, QColor checkerA,
                             QColor checkerB, qreal checkerSide, const QPointF &checkerOrigin)
    {
        stage.setAlpha(255);
        checkerA.setAlpha(255);
        checkerB.setAlpha(255);
        checkerEnabled = checkerEnabled && qIsFinite(checkerSide) && checkerSide > 0
            && qIsFinite(checkerOrigin.x()) && qIsFinite(checkerOrigin.y());
        if (!checkerEnabled) {
            checkerSide = 0;
        }
        const QPointF origin = checkerEnabled ? checkerOrigin : QPointF();
        if (m_canvasBackground && m_stage == stage && m_checkerEnabled == checkerEnabled
            && m_checkerA == checkerA && m_checkerB == checkerB
            && m_checkerSide == checkerSide && m_checkerOrigin == origin)
            return;
        m_canvasBackground = true;
        m_stage = stage;
        m_checkerEnabled = checkerEnabled;
        m_checkerA = checkerA;
        m_checkerB = checkerB;
        m_checkerSide = checkerSide;
        m_checkerOrigin = origin;
        presentationChanged();
    }
    void resetCanvasBackground()
    {
        if (!m_canvasBackground)
            return;
        m_canvasBackground = false;
        presentationChanged();
    }
    QImage cpuTile() const { return m_cpuTile; }
    Result readbackTile() const
    {
        if (m_pyramid)
            return failure(QStringLiteral("Full-image GPU readback is unavailable in tiled mode; use the source or CPU region API."));
        if (m_cpuTile.isNull())
            return failure(QStringLiteral("No tile has been uploaded."));
        return {ReadbackSource::CpuFallback, m_cpuTile, {}, Result::Status::Completed};
    }

    quint64 requestReadback()
    {
        const auto request = std::make_shared<ReadbackRequest>();
        request->id = ++m_nextRequestId;
        request->generation = m_generation;
        request->size = m_cpuTile.size();
        request->format = m_cpuTile.isNull() ? QImage::Format_RGBA8888 : m_cpuTile.format();
        request->colorSpace = m_cpuTile.colorSpace();
        request->dotsPerMeterX = m_cpuTile.dotsPerMeterX();
        request->dotsPerMeterY = m_cpuTile.dotsPerMeterY();
        request->devicePixelRatio = m_cpuTile.devicePixelRatio();
        request->bytes = qint64(request->size.width()) * request->size.height() * texelByteWidth(request->format);
        request->budget = m_readbackBudget;
        if (m_pyramid) {
            publish(request, readbackTile());
            return request->id;
        }
        if (m_requests.size() >= kMaxReadbacks || (m_readbackHealthy && m_readbackBudget->count >= kMaxReadbacks)
            || request->bytes > kMaxReadbackBytes
            || (m_readbackHealthy && m_readbackBudget->bytes > kMaxReadbackBytes - request->bytes)) {
            publish(request, failure(QStringLiteral("The readback queue or memory budget is full.")));
            return request->id;
        }
        m_requests.insert(request->id, request);
        if (m_cpuTile.isNull()) {
            queueCompletion(request, failure(QStringLiteral("No tile has been uploaded.")));
        } else if (!isVisible() || !m_initialized || !m_readbackHealthy) {
            queueCompletion(request, readbackTile());
        } else {
            request->reserved = true;
            ++m_readbackBudget->count;
            m_readbackBudget->bytes += request->bytes;
            QTimer::singleShot(kReadbackTimeoutMs, this, [this, request] {
                // Logical cancellation does not release submitted staging.
                // A backend that never calls back must still disable future
                // GPU reads, even if this particular request was canceled.
                const bool currentDeviceOrphan = request->budget == m_readbackBudget
                    && request->submitted;
                if (!request->terminal || currentDeviceOrphan) {
                    m_readbackHealthy = false;
                    failRequests(QStringLiteral("The rendering backend did not complete the readback."));
                }
            });
            update();
        }
        return request->id;
    }

    void cancelReadback(quint64 id)
    {
        const auto request = m_requests.value(id);
        if (request)
            complete(request, failure(QStringLiteral("The readback was canceled."), Result::Status::Canceled));
    }
    int pendingReadbackCount() const noexcept { return m_requests.size(); }
    ResidencyState residencyState() const noexcept { return m_state; }
    bool isZeroCopyUmaTextureResident() const noexcept
    {
        return m_state == ResidencyState::TextureResident && m_umaLease.isActive();
    }
    bool isUnifiedMemoryAdapter() const noexcept { return m_unifiedMemoryAdapter; }
    quint64 generation() const noexcept { return m_generation; }

    void setHighDepthEnabled(bool enabled)
    {
        if (m_highDepthEnabled == enabled)
            return;
        m_highDepthEnabled = enabled;
    }
    bool highDepthEnabled() const noexcept { return m_highDepthEnabled; }
    bool supportsGpuColorPipeline() const noexcept
    {
        if (!m_initialized || !rhi() || rhi()->isDeviceLost())
            return true; // Optimistic before native initialization; verified in initialize()/ensureColorResources()
        return m_colorLutFloatSupported;
    }
    void setDisplayLut3D(const core::DisplayLut3DPayload &lut)
    {
        if (lut.isIdentity || lut.rgba16fBytes.isEmpty()) {
            clearDisplayLut3D();
            return;
        }
        if (!m_displayLut.isIdentity && m_displayLut.cacheToken != 0
            && m_displayLut.cacheToken == lut.cacheToken)
            return;
        m_displayLut = lut;
        m_lutDirty = true;
        presentationChanged();
    }
    void clearDisplayLut3D()
    {
        if (m_displayLut.isIdentity && m_displayLut.rgba16fBytes.isEmpty())
            return;
        m_displayLut = {};
        m_lutDirty = true;
        presentationChanged();
    }
    quint64 activeDisplayLutToken() const noexcept
    {
        return m_displayLut.isIdentity ? 0 : m_displayLut.cacheToken;
    }
    void setLiveGradingParams(const uikit::GpuLiveGradingParams &params)
    {
        const bool curveChanged = (m_grading.curveEnabled != params.curveEnabled)
            || (params.curveEnabled && m_grading.curveRgba16f != params.curveRgba16f);
        m_grading = params;
        if (curveChanged)
            m_curveDirty = true;
        presentationChanged();
    }
    void clearLiveGradingParams()
    {
        if (!m_grading.enabled && m_grading.curveRgba16f.isEmpty())
            return;
        m_grading = {};
        m_curveDirty = true;
        presentationChanged();
    }

    QImage grabRenderedImage()
    {
        // Repeated hidden QRhiWidget grabs in Qt 6.10.1 may create a new
        // offscreen QRhi while keeping render targets from the old device.
        // Snapshots require an initialized visible native widget; regular
        // source readback still provides CPU fallback while hidden.
        if (!isVisible() || !m_resourceRhi || m_backendName.isEmpty())
            return {};
        QImage result = grabFramebuffer();
        // The shader premultiplies for QWidget composition, whereas Qt's
        // grabFramebuffer() intentionally returns a non-premultiplied format.
        if (result.format() == QImage::Format_RGBA8888)
            result.reinterpretAsFormat(QImage::Format_RGBA8888_Premultiplied);
        return result;
    }

protected:
    void showEvent(QShowEvent *event) override
    {
#if QT_CONFIG(vulkan) && __has_include(<vulkan/vulkan.h>)
        if (api() == QRhiWidget::Api::Vulkan && m_vulkanInstance) {
            if (QWidget *top = window()) {
                top->winId();
                if (QWindow *win = top->windowHandle(); win && !win->vulkanInstance())
                    win->setVulkanInstance(m_vulkanInstance.get());
            }
        }
#endif
        QRhiWidget::showEvent(event);
    }

    void resizeEvent(QResizeEvent *event) override
    {
        QRhiWidget::resizeEvent(event);
        presentationChanged();
    }

    bool event(QEvent *event) override
    {
        if (event->type() == QEvent::DevicePixelRatioChange)
            presentationChanged();
        return QRhiWidget::event(event);
    }

    void initialize(QRhiCommandBuffer *) override
    {
        m_initialized = true;
        if (m_resourceRhi != rhi()) {
            failRequests(QStringLiteral("The rendering device changed."));
            destroyResources();
            m_resourceRhi = rhi();
            m_readbackHealthy = true;
            m_readbackBudget = std::make_shared<ReadbackBudget>();
            m_readbackRegistry = std::make_shared<ReadbackRegistry>();
            if (rhi()) {
                const auto registry = m_readbackRegistry;
                rhi()->addCleanupCallback(registry.get(), [registry](QRhi *) {
                    if (auto *app = QCoreApplication::instance()) {
                        const auto cleanup = std::make_shared<DeferredReadbackCleanup>();
                        cleanup->registry = registry;
                        cleanup->queued = QMetaObject::invokeMethod(app, [cleanup] {}, Qt::QueuedConnection);
                    }
                });
            }
        }
        if (!rhi() || rhi()->isDeviceLost()) {
            deviceLost();
            return;
        }
        m_backendName = QString::fromLatin1(rhi()->backendName());
        m_maximumDimension = qMin(kMaxSourceDimension, rhi()->resourceLimit(QRhi::TextureSizeMax));
        m_colorLutFloatSupported = rhi()->isTextureFormatSupported(QRhiTexture::RGBA16F);
        const auto driver = rhi()->driverInfo();
        m_adapterName = QString::fromUtf8(driver.deviceName);
        m_hardwareAccelerated = driver.deviceType == QRhiDriverInfo::IntegratedDevice
            || driver.deviceType == QRhiDriverInfo::DiscreteDevice
            || driver.deviceType == QRhiDriverInfo::ExternalDevice;
        m_unifiedMemoryAdapter = probeRhiUnifiedMemory(rhi());
        // Qt 6.10.1's DXGI helper reports every non-software adapter as
        // UnknownDevice (it cannot distinguish integrated/discrete here).
        // CpuDevice is set from DXGI_ADAPTER_FLAG_SOFTWARE for WARP.
        if (driver.deviceType == QRhiDriverInfo::UnknownDevice && !driver.deviceName.isEmpty()) {
            const auto rhiBackend = rhi()->backend();
            if (rhiBackend == QRhi::D3D11 || rhiBackend == QRhi::D3D12) {
                m_hardwareAccelerated = true;
            } else if ((rhiBackend == QRhi::OpenGLES2 || rhiBackend == QRhi::Metal || rhiBackend == QRhi::Vulkan)
                       && !GpuProbe::isSoftwareRendererName(m_adapterName)) {
                m_hardwareAccelerated = true;
            }
        }
        // Rebuild against the new target's sample count and format.
        m_pipeline.reset();
    }

    void render(QRhiCommandBuffer *cb) override
    {
        m_framePending = false;
        if (!rhi() || rhi()->isDeviceLost()) {
            deviceLost();
            return;
        }
        if (!cb || !renderTarget()) {
            reportFailure(QStringLiteral("The rendering target is unavailable."));
            return;
        }
        if (m_pyramid) {
            renderPyramid(cb);
            return;
        }
        if (!ensureResources()) {
            setState(ResidencyState::CpuFallback);
            cb->beginPass(renderTarget(), clearColor(), {1.0f, 0});
            cb->endPass();
            failRequests(QStringLiteral("The image rendering resources are unavailable."));
            if (!m_cpuTile.isNull())
                reportFailure(QStringLiteral("The image rendering resources are unavailable."));
            return;
        }

        auto *updates = rhi()->nextResourceUpdateBatch();
        syncColorLutUploads(updates);
        if (m_verticesPending) {
            const float vertices[] = {
                -1, -1, 0, 1,  1, -1, 1, 1,
                -1,  1, 0, 0,  1,  1, 1, 0,
            };
            updates->uploadStaticBuffer(m_vertices.get(), vertices);
            m_verticesPending = false;
        }
        if (m_uploadPending) {
            if (!m_umaLease.isActive()) {
                if (m_texture->format() == QRhiTexture::RGBA8 && isBgraStorageFormat(m_cpuTile.format())) {
                    const QImage fallbackUpload = convertBgraToRgbaEquivalent(m_cpuTile);
                    if (fallbackUpload.isNull()) {
                        setState(ResidencyState::CpuFallback);
                        cb->beginPass(renderTarget(), clearColor(), {1.0f, 0});
                        cb->endPass();
                        failRequests(QStringLiteral("The image could not be converted to the texture format."));
                        reportFailure(QStringLiteral("The image could not be converted to the texture format."));
                        return;
                    }
                    updates->uploadTexture(m_texture.get(), fallbackUpload);
                } else {
                    updates->uploadTexture(m_texture.get(), m_cpuTile);
                }
            }
            m_uploadPending = false;
            m_gpuGeneration = m_generation;
            setState(ResidencyState::TextureResident);
            const quint64 generation = m_generation;
            QMetaObject::invokeMethod(m_owner, [owner = QPointer<Widget>(m_owner), generation] {
                if (owner && owner->generation() == generation)
                    emit owner->tileUploaded(generation);
            }, Qt::QueuedConnection);
        }
        const QSize target = renderTarget()->pixelSize();
        QMatrix4x4 logical;
        if (m_externalTransform) {
            logical = QMatrix4x4(m_sourceToViewport);
            logical.translate(m_cpuTile.width() / 2.0f, m_cpuTile.height() / 2.0f);
            logical.scale(m_cpuTile.width() / 2.0f, -m_cpuTile.height() / 2.0f);
        } else {
            const float scale = qMin(float(width()) / m_cpuTile.width(),
                                     float(height()) / m_cpuTile.height());
            logical.translate(width() / 2.0f, height() / 2.0f);
            logical.scale(m_cpuTile.width() * scale / 2, -m_cpuTile.height() * scale / 2);
        }
        uploadQuadUniforms(m_uniforms.get(), updates, logical, QRectF(0, 0, 1, 1),
                           shaderAlphaModeForFormat(m_cpuTile.format()));
        submitReadbacks(updates);

        cb->beginPass(renderTarget(), clearColor(), {1.0f, 0}, updates);
        cb->setGraphicsPipeline(m_pipeline.get());
        cb->setViewport(QRhiViewport(0, 0, target.width(), target.height()));
        cb->setShaderResources(m_bindings.get());
        const QRhiCommandBuffer::VertexInput vertexInput(m_vertices.get(), 0);
        cb->setVertexInput(0, 1, &vertexInput);
        cb->draw(4);
        cb->endPass();
        m_renderedGeneration = m_generation;
        m_renderedRevision = m_presentationRevision;
        m_framePending = true;

        // Static images still need subsequent frames to finish asynchronous
        // readbacks. Stop again once staging work has drained.
        for (const auto &request : std::as_const(m_requests)) {
            if (request->reserved && !request->terminal) {
                update();
                break;
            }
        }
    }

    void releaseResources() override
    {
        failRequests(QStringLiteral("The rendering resources were released."));
        destroyResources();
        m_resourceRhi = nullptr;
        m_backendName.clear();
        m_adapterName.clear();
        m_hardwareAccelerated = false;
        const bool hasSource = !m_cpuTile.isNull() || (m_pyramid && !m_pyramidSourceSize.isEmpty());
        setState(hasSource ? ResidencyState::UploadPending : ResidencyState::CpuFallback);
    }

private:
    void disconnectPyramid()
    {
        disconnect(m_pyramidChangedConnection);
        disconnect(m_pyramidUpdatedConnection);
        disconnect(m_pyramidDestroyedConnection);
        m_pyramid = nullptr;
        m_pyramidGeneration = 0;
        m_pyramidSourceSize = {};
        m_pyramidTotalUploads = 0;
        m_pyramidMaximumUploadBytes = 0;
        m_pyramidVisibleTiles = 0;
        clearPyramidTextures();
    }
    void synchronizePyramidSource(bool force)
    {
        if (!m_pyramid || (!force && m_pyramidGeneration == m_pyramid->generation()))
            return;
        cancelRequests(QStringLiteral("The pyramid source changed."));
        ++m_generation;
        destroyResources();
        m_pyramidGeneration = m_pyramid->generation();
        m_pyramidSourceSize = m_pyramid->sourceSize();
        m_pyramidTotalUploads = 0;
        m_pyramidMaximumUploadBytes = 0;
        m_pyramidVisibleTiles = 0;
        m_failureReported = false;
        setState(m_pyramidSourceSize.isEmpty() ? ResidencyState::CpuFallback : ResidencyState::UploadPending);
        update();
    }
    void clearPyramidTextures()
    {
        m_pipeline.reset(); // its default SRB belonged to the overview
        m_pyramidTiles.clear();
        m_pyramidOverview.reset();
        m_pyramidBytes = 0;
        m_pyramidLastUploadBytes = 0;
        m_pyramidDrawableTiles = 0;
        m_framePending = false;
    }

    QTransform pyramidTransform() const
    {
        if (m_externalTransform)
            return m_sourceToViewport;
        const qreal scale = qMin(qreal(width()) / m_pyramidSourceSize.width(),
                                 qreal(height()) / m_pyramidSourceSize.height());
        QTransform transform;
        transform.translate((width() - m_pyramidSourceSize.width() * scale) / 2,
                            (height() - m_pyramidSourceSize.height() * scale) / 2);
        transform.scale(scale, scale);
        return transform;
    }

    std::shared_ptr<GpuTile> createPyramidTexture(const QImage &image,
        const PyramidRenderer::VisibleTile &metadata, QRhiResourceUpdateBatch *updates)
    {
        if (image.isNull() || image.width() > m_maximumDimension || image.height() > m_maximumDimension)
            return {};
        const qint64 cost = qint64(image.width()) * image.height() * 4 + kUniformBytes;
        if (cost > m_pyramidBudget - m_pyramidBytes)
            return {};
        auto entry = std::make_shared<GpuTile>();
        const bool directBgra = isBgraStorageFormat(image.format())
            && rhi()->isTextureFormatSupported(QRhiTexture::BGRA8);
        const bool directRgba = !directBgra && !isBgraStorageFormat(image.format())
            && isZeroCopyCpuTileFormat(image.format());
        const QRhiTexture::Format texFormat = directBgra ? QRhiTexture::BGRA8 : QRhiTexture::RGBA8;
        entry->texture.reset(rhi()->newTexture(texFormat, image.size()));
        if (!entry->texture->create())
            return {};
        entry->uniforms.reset(rhi()->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, kUniformBytes));
        if (!entry->uniforms->create())
            return {};
        entry->bindings.reset(rhi()->newShaderResourceBindings());
        entry->bindings->setBindings({
            QRhiShaderResourceBinding::uniformBuffer(0,
                QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage,
                entry->uniforms.get()),
            QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage,
                entry->texture.get(), m_sampler.get()),
            QRhiShaderResourceBinding::sampledTexture(2, QRhiShaderResourceBinding::FragmentStage,
                m_lutTexture.get(), m_lutSampler.get()),
            QRhiShaderResourceBinding::sampledTexture(3, QRhiShaderResourceBinding::FragmentStage,
                m_curveTexture.get(), m_lutSampler.get()),
        });
        if (!entry->bindings->create())
            return {};
        entry->metadata = metadata;
        entry->cost = cost;
        entry->used = ++m_pyramidTick;
        if (directBgra || directRgba) {
            entry->alphaMode = shaderAlphaModeForFormat(image.format());
            updates->uploadTexture(entry->texture.get(), image);
        } else {
            const QImage upload = image.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
            if (upload.isNull())
                return {};
            entry->alphaMode = 1.0f;
            updates->uploadTexture(entry->texture.get(), upload);
        }
        m_pyramidBytes += cost;
        m_pyramidLastUploadBytes += cost - kUniformBytes;
        ++m_pyramidTotalUploads;
        return entry;
    }

    void uploadQuadUniforms(QRhiBuffer *buf, QRhiResourceUpdateBatch *updates,
                            const QMatrix4x4 &logical, const QRectF &uvSubrect,
                            float alphaMode)
    {
        QMatrix4x4 projection;
        projection.ortho(0, float(width()), float(height()), 0, -1, 1);
        const QMatrix4x4 mvp = rhi()->clipSpaceCorrMatrix() * projection * logical;
        std::array<float, kUniformBytes / sizeof(float)> uniforms{};
        std::copy_n(mvp.constData(), 16, uniforms.begin());
        std::copy_n(logical.constData(), 16, uniforms.begin() + 16);
        const auto writeColor = [&uniforms](int offset, const QColor &color) {
            uniforms[offset] = color.redF();
            uniforms[offset + 1] = color.greenF();
            uniforms[offset + 2] = color.blueF();
            uniforms[offset + 3] = 1;
        };
        writeColor(32, m_stage);
        writeColor(36, m_checkerA);
        writeColor(40, m_checkerB);
        uniforms[44] = m_canvasBackground ? 1.0f : 0.0f;
        uniforms[45] = m_checkerEnabled ? 1.0f : 0.0f;
        uniforms[46] = float(m_checkerSide);
        uniforms[47] = alphaMode;
        uniforms[48] = float(m_checkerOrigin.x());
        uniforms[49] = float(m_checkerOrigin.y());
        uniforms[52] = float(uvSubrect.width());
        uniforms[53] = float(uvSubrect.height());
        uniforms[54] = float(uvSubrect.x());
        uniforms[55] = float(uvSubrect.y());
        const bool lutActive = !m_displayLut.isIdentity && m_lutAllocatedFull;
        const bool gradActive = m_grading.enabled;
        const bool curveActive = gradActive && m_grading.curveEnabled && !m_grading.curveRgba16f.isEmpty();
        uniforms[56] = lutActive ? 1.0f : 0.0f;
        uniforms[57] = gradActive ? 1.0f : 0.0f;
        uniforms[58] = float(core::DisplayLut3DPayload::kEdgeSize);
        uniforms[59] = curveActive ? 1.0f : 0.0f;
        uniforms[60] = m_grading.rGain;
        uniforms[61] = m_grading.gGain;
        uniforms[62] = m_grading.bGain;
        uniforms[63] = m_grading.brightnessBias;
        uniforms[64] = m_grading.highlights;
        uniforms[65] = m_grading.shadows;
        uniforms[66] = m_grading.whites;
        uniforms[67] = m_grading.blacks;
        uniforms[68] = m_grading.contrast;
        uniforms[69] = m_grading.saturation;
        uniforms[70] = m_grading.vibrance;
        uniforms[71] = m_grading.invGamma > 1e-4f ? m_grading.invGamma : 1.0f;
        uniforms[72] = float(m_grading.viewMode);
        uniforms[73] = m_grading.splitRatio;
        uniforms[74] = m_grading.clipOverlay ? 1.0f : 0.0f;
        uniforms[75] = float(core::DisplayLut3DPayload::kSliceStrideX);
        updates->updateDynamicBuffer(buf, 0, kUniformBytes, uniforms.data());
    }

    void updatePyramidUniforms(const GpuTile &tile, const QTransform &transform,
                              QRhiResourceUpdateBatch *updates)
    {
        const auto &metadata = tile.metadata;
        const QRectF rect = metadata.sourceRect;
        // Cancel large absolute source/pan coordinates in qreal first. A float
        // source center above 2^24 would otherwise lose individual pixels and
        // split neighboring tile edges during a one-to-one inspection.
        const QPointF center = transform.map(rect.center());
        QMatrix4x4 logical;
        logical.setColumn(0, QVector4D(float(transform.m11() * rect.width() / 2),
                                      float(transform.m12() * rect.width() / 2), 0, 0));
        logical.setColumn(1, QVector4D(float(-transform.m21() * rect.height() / 2),
                                      float(-transform.m22() * rect.height() / 2), 0, 0));
        logical.setColumn(3, QVector4D(float(center.x()), float(center.y()), 0, 1));
        const QRectF uvSubrect(
            float(metadata.coreRect.x() - metadata.sampleRect.x()) / metadata.sampleRect.width(),
            float(metadata.coreRect.y() - metadata.sampleRect.y()) / metadata.sampleRect.height(),
            float(metadata.coreRect.width()) / metadata.sampleRect.width(),
            float(metadata.coreRect.height()) / metadata.sampleRect.height());
        uploadQuadUniforms(tile.uniforms.get(), updates, logical, uvSubrect, tile.alphaMode);
    }

    void renderPyramid(QRhiCommandBuffer *cb)
    {
        synchronizePyramidSource(false);
        m_pyramidLastUploadBytes = 0;
        m_pyramidDrawableTiles = 0;
        if (m_pyramidSourceSize.isEmpty()) {
            cb->beginPass(renderTarget(), clearColor(), {1.0f, 0});
            cb->endPass();
            return;
        }
        if (!ensureSharedGeometry()) {
            setState(ResidencyState::CpuFallback);
            reportFailure(QStringLiteral("The tiled rendering resources are unavailable."));
            return;
        }
        auto *updates = rhi()->nextResourceUpdateBatch();
        syncColorLutUploads(updates);
        const quint64 uploadsBeforeFrame = m_pyramidTotalUploads;
        const auto fail = [this, cb, updates, uploadsBeforeFrame] {
            updates->release();
            m_verticesPending = true; // this discarded batch may have held its first upload
            m_pyramidTotalUploads = uploadsBeforeFrame;
            clearPyramidTextures();
            setState(ResidencyState::CpuFallback);
            reportFailure(QStringLiteral("The tiled rendering resources are unavailable."));
            cb->beginPass(renderTarget(), clearColor(), {1.0f, 0});
            cb->endPass();
        };
        if (m_verticesPending) {
            const float vertices[] = {-1, -1, 0, 1, 1, -1, 1, 1, -1, 1, 0, 0, 1, 1, 1, 0};
            updates->uploadStaticBuffer(m_vertices.get(), vertices);
            m_verticesPending = false;
        }
        if (!m_pyramidOverview) {
            // Preserve the scheduler's <=1024 overview by default. Under a
            // small budget reserve one maximum detail tile, and ensure the
            // overview itself fits this frame's strict upload allowance.
            const qint64 available = qMin(m_pyramidUploadBudget,
                m_pyramidBudget - kMaximumTilePayload - 2 * kUniformBytes);
            const int side = qBound(1, int(std::sqrt(qreal(available / 4))), 1024);
            QImage overview = m_pyramid->overview();
            if (overview.isNull()) {
                overview = QImage(1, 1, QImage::Format_RGBA8888_Premultiplied);
                overview.fill(Qt::transparent);
            } else if (overview.width() > side || overview.height() > side) {
                overview = overview.scaled(side, side, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            }
            PyramidRenderer::VisibleTile metadata;
            metadata.coreRect = metadata.sampleRect = overview.rect();
            metadata.sourceRect = metadata.sampleSourceRect = QRectF(QPointF(), m_pyramidSourceSize);
            m_pyramidOverview = createPyramidTexture(overview, metadata, updates);
            if (!m_pyramidOverview) { fail(); return; }
        }
        if (!ensurePipeline(m_pyramidOverview->bindings.get())) { fail(); return; }
        const QTransform transform = pyramidTransform();
        const QRectF visible = transform.inverted().mapRect(QRectF(rect()))
            .intersected(QRectF(QPointF(), m_pyramidSourceSize));
        const QSize target = renderTarget()->pixelSize();
        const qreal dpr = qMax(qreal(target.width()) / width(), qreal(target.height()) / height());
        const qreal scale = qMax(std::hypot(transform.m11(), transform.m12()),
                                std::hypot(transform.m21(), transform.m22())) * dpr;
        m_pyramid->requestViewport(visible, scale);
        const auto visibleTiles = m_pyramid->visibleTiles();
        m_pyramidVisibleTiles = visibleTiles.size();
        QSet<GpuTileKey> desired;
        QList<PyramidRenderer::VisibleTile> selected;
        qint64 reservation = m_pyramidOverview->cost;
        for (const auto &metadata : visibleTiles) {
            if (metadata.sampleRect.isEmpty() || metadata.sampleRect.width() > 258
                || metadata.sampleRect.height() > 258)
                continue;
            const qint64 cost = qint64(metadata.sampleRect.width()) * metadata.sampleRect.height() * 4 + kUniformBytes;
            if (cost > m_pyramidBudget - reservation)
                continue;
            const GpuTileKey key{m_pyramidGeneration, metadata.key};
            // A preheated CPU viewport may have evicted its early center
            // tiles. Missing keys must not reserve the entire GPU budget and
            // starve still-cached visible tiles; preserve scheduler retry limits.
            if (!m_pyramidTiles.contains(key)
                && m_pyramid->cachedDisplayTile(m_pyramidGeneration, metadata.key).isNull())
                continue;
            reservation += cost;
            desired.insert(key);
            selected.append(metadata);
        }
        bool uploadRemaining = false;
        QList<std::shared_ptr<GpuTile>> draws;
        for (const auto &metadata : selected) {
            const GpuTileKey key{m_pyramidGeneration, metadata.key};
            auto entry = m_pyramidTiles.value(key);
            if (!entry) {
                const qint64 payload = qint64(metadata.sampleRect.width()) * metadata.sampleRect.height() * 4;
                // Defer only currently cached work; missing CPU tiles wake us
                // via updated(), avoiding an endless repaint while decoding.
                const QImage display = m_pyramid->cachedDisplayTile(m_pyramidGeneration, metadata.key);
                if (display.isNull() || display.size() != metadata.sampleRect.size())
                    continue;
                if (payload > m_pyramidUploadBudget - m_pyramidLastUploadBytes) {
                    uploadRemaining = true;
                    continue;
                }
                const qint64 cost = payload + kUniformBytes;
                while (cost > m_pyramidBudget - m_pyramidBytes) {
                    auto oldest = m_pyramidTiles.end();
                    for (auto it = m_pyramidTiles.begin(); it != m_pyramidTiles.end(); ++it)
                        if (!desired.contains(it.key())
                            && (oldest == m_pyramidTiles.end() || it.value()->used < oldest.value()->used))
                            oldest = it;
                    if (oldest == m_pyramidTiles.end()) { fail(); return; }
                    m_pyramidBytes -= oldest.value()->cost;
                    m_pyramidTiles.erase(oldest);
                }
                entry = createPyramidTexture(display, metadata, updates);
                if (!entry) { fail(); return; }
                m_pyramidTiles.insert(key, entry);
            }
            entry->used = ++m_pyramidTick;
            draws.append(entry);
        }
        updatePyramidUniforms(*m_pyramidOverview, transform, updates);
        for (const auto &entry : draws)
            updatePyramidUniforms(*entry, transform, updates);
        cb->beginPass(renderTarget(), clearColor(), {1.0f, 0}, updates);
        cb->setGraphicsPipeline(m_pipeline.get());
        cb->setViewport(QRhiViewport(0, 0, target.width(), target.height()));
        const QRhiCommandBuffer::VertexInput vertexInput(m_vertices.get(), 0);
        cb->setVertexInput(0, 1, &vertexInput);
        cb->setShaderResources(m_pyramidOverview->bindings.get());
        cb->draw(4);
        for (const auto &entry : draws) {
            cb->setShaderResources(entry->bindings.get());
            // Blending remains disabled: a tile's exact core REPLACES the
            // overview, including transparent texels. Halo is sampling only.
            cb->draw(4);
        }
        cb->endPass();
        m_pyramidDrawableTiles = draws.size();
        m_pyramidMaximumUploadBytes = qMax(m_pyramidMaximumUploadBytes, m_pyramidLastUploadBytes);
        m_gpuGeneration = m_generation;
        setState(ResidencyState::TextureResident);
        m_renderedGeneration = m_generation;
        m_renderedRevision = m_presentationRevision;
        m_framePending = true;
        if (uploadRemaining)
            update();
    }
    QColor clearColor() const { return m_canvasBackground ? m_stage : QColor(Qt::transparent); }
    void presentationChanged()
    {
        ++m_presentationRevision;
        m_framePending = false;
        update();
    }
    void reportFailure(const QString &reason)
    {
        if (m_failureReported)
            return;
        m_failureReported = true;
        const quint64 generation = m_generation;
        QMetaObject::invokeMethod(m_owner, [owner = QPointer<Widget>(m_owner), generation, reason] {
            if (owner && owner->generation() == generation)
                emit owner->renderFailed(generation, reason);
        }, Qt::QueuedConnection);
    }
    void publish(const std::shared_ptr<ReadbackRequest> &request, const Result &result)
    {
        QMetaObject::invokeMethod(m_owner,
            [owner = QPointer<Widget>(m_owner), id = request->id,
             generation = request->generation, result] {
                if (owner) {
                    const Result delivered = result.succeeded() && owner->generation() != generation
                        ? failure(QStringLiteral("The source image changed."), Result::Status::Canceled)
                        : result;
                    emit owner->readbackFinished(id, generation, delivered);
                }
            }, Qt::QueuedConnection);
    }

    void complete(const std::shared_ptr<ReadbackRequest> &request, const Result &result)
    {
        if (request->terminal || m_destroying)
            return;
        request->terminal = true;
        m_requests.remove(request->id);
        if (!request->submitted)
            request->releaseReservation();
        publish(request, result);
    }

    void queueCompletion(const std::shared_ptr<ReadbackRequest> &request, const Result &result)
    {
        QMetaObject::invokeMethod(this, [this, request, result] { complete(request, result); },
                                  Qt::QueuedConnection);
    }

    void cancelRequests(const QString &reason)
    {
        const auto requests = m_requests.values();
        for (const auto &request : requests)
            complete(request, failure(reason, Result::Status::Canceled));
    }
    void failRequests(const QString &reason)
    {
        const auto requests = m_requests.values();
        for (const auto &request : requests)
            complete(request, failure(reason));
    }

    void submitReadbacks(QRhiResourceUpdateBatch *updates)
    {
        for (const auto &request : std::as_const(m_requests)) {
            if (!request->reserved || request->submitted || request->terminal
                || request->generation != m_gpuGeneration)
                continue;
            request->submitted = true;
            auto *raw = new QRhiReadbackResult;
            m_readbackRegistry->entries.insert(raw, request);
            raw->completed = [guard = QPointer<Impl>(this), request, raw,
                              registry = std::weak_ptr<ReadbackRegistry>(m_readbackRegistry)] {
                // QRhi owns the raw pointer until this callback, including
                // backend teardown after the widget has been destroyed.
                request->submitted = false;
                request->releaseReservation();
                if (const auto owner = registry.lock())
                    owner->entries.remove(raw);
                if (!guard || request->terminal) {
                    delete raw;
                    return;
                }
                Result result = failure(QStringLiteral("The texture readback was incomplete."));
                if ((raw->format == QRhiTexture::RGBA8 || raw->format == QRhiTexture::BGRA8
                     || raw->format == QRhiTexture::RGBA16F)
                    && raw->pixelSize == request->size
                    && raw->data.size() >= request->bytes) {
                    const bool halfFloat = (raw->format == QRhiTexture::RGBA16F);
                    const QImage::Format rawViewFormat = halfFloat
                        ? (isHalfFloatTileFormat(request->format) ? request->format : QImage::Format_RGBA16FPx4)
                        : (raw->format == QRhiTexture::BGRA8)
                            ? (isBgraStorageFormat(request->format) ? request->format : QImage::Format_ARGB32)
                            : rgbaEquivalentFormatFor(request->format);
                    const qsizetype rowBytes = qsizetype(request->size.width()) * (halfFloat ? 8 : 4);
                    // Source texels are top-down. Framebuffer Y-up correction
                    // does not apply to an uploaded source texture.
                    QImage view(reinterpret_cast<const uchar *>(raw->data.constData()),
                                request->size.width(), request->size.height(),
                                rowBytes, rawViewFormat);
                    QImage image = view.copy();
                    if (!image.isNull() && image.format() != request->format)
                        image = image.convertToFormat(request->format);
                    if (!image.isNull()) {
                        image.setColorSpace(request->colorSpace);
                        image.setDotsPerMeterX(request->dotsPerMeterX);
                        image.setDotsPerMeterY(request->dotsPerMeterY);
                        image.setDevicePixelRatio(request->devicePixelRatio);
                        result = {ReadbackSource::RhiTexture, image, {}, Result::Status::Completed};
                    }
                }
                guard->queueCompletion(request, result);
                // Deleting the result also destroys its std::function and
                // captures; do not access any captures after this statement.
                delete raw;
            };
            updates->readBackTexture(QRhiReadbackDescription(m_texture.get()), raw);
        }
    }

    void setState(ResidencyState state)
    {
        if (m_state == state)
            return;
        m_state = state;
        QMetaObject::invokeMethod(m_owner, [owner = QPointer<Widget>(m_owner), state] {
            if (owner)
                emit owner->residencyStateChanged(state);
        }, Qt::QueuedConnection);
    }
    void deviceLost()
    {
        failRequests(QStringLiteral("The rendering device was lost."));
        reportFailure(QStringLiteral("The rendering device was lost."));
        destroyResources();
        setState(ResidencyState::DeviceLost);
        QMetaObject::invokeMethod(m_owner, [owner = QPointer<Widget>(m_owner)] {
            if (owner)
                emit owner->deviceResetToCpu();
        }, Qt::QueuedConnection);
    }

    void destroyResources()
    {
        // Invalidate frame notifications already queued before resource loss.
        // Clearing m_framePending alone cannot retract those public deliveries.
        ++m_presentationRevision;
        clearPyramidTextures();
        m_pipeline.reset();
        m_bindings.reset();
        m_texture.reset();
        m_umaLease.reset();
        m_sampler.reset();
        m_lutSampler.reset();
        m_lutTexture.reset();
        m_curveTexture.reset();
        m_lutAllocatedFull = false;
        m_lutDirty = true;
        m_curveDirty = true;
        m_dummyColorPending = true;
        m_uniforms.reset();
        m_vertices.reset();
        m_verticesPending = true;
        m_textureDirty = true;
        m_uploadPending = !m_cpuTile.isNull();
        m_gpuGeneration = 0;
        m_framePending = false;
    }

    bool ensureResources()
    {
        if (m_textureDirty) {
            m_pipeline.reset();
            m_bindings.reset();
            m_texture.reset();
            m_umaLease.reset();
            m_textureDirty = false;
        }
        if (m_cpuTile.isNull()) {
            setState(ResidencyState::CpuFallback);
            return false;
        }
        const int tileBpp = isHalfFloatTileFormat(m_cpuTile.format()) ? 8 : 4;
        if (!supportsSourceSizeWithBpp(m_cpuTile.size(), tileBpp)) {
            setState(ResidencyState::CpuFallback);
            return false;
        }
        bool wantHalfFloat = isHalfFloatTileFormat(m_cpuTile.format());
        if (wantHalfFloat && !rhi()->isTextureFormatSupported(QRhiTexture::RGBA16F, QRhiTexture::UsedAsTransferSource)) {
            m_cpuTile = m_cpuTile.convertToFormat(QImage::Format_RGBA8888);
            if (m_cpuTile.isNull()) {
                setState(ResidencyState::CpuFallback);
                return false;
            }
            wantHalfFloat = false;
        }
        const bool wantBgra = !wantHalfFloat && isBgraStorageFormat(m_cpuTile.format())
            && rhi()->isTextureFormatSupported(QRhiTexture::BGRA8, QRhiTexture::UsedAsTransferSource);
        const QRhiTexture::Format desiredFormat = wantHalfFloat ? QRhiTexture::RGBA16F
            : (wantBgra ? QRhiTexture::BGRA8 : QRhiTexture::RGBA8);
        if (m_texture && m_texture->format() != desiredFormat) {
            m_pipeline.reset();
            m_bindings.reset();
            m_texture.reset();
            m_umaLease.reset();
        }
        if (!m_texture) {
            m_umaLease.reset();
            m_texture.reset(rhi()->newTexture(desiredFormat, m_cpuTile.size(), 1,
                                              QRhiTexture::UsedAsTransferSource));
            const bool canDirectUma = !(desiredFormat == QRhiTexture::RGBA8
                                        && isBgraStorageFormat(m_cpuTile.format()));
            if (!canDirectUma || !tryBindMetalUmaTexture(rhi(), m_cpuTile, desiredFormat,
                                                         m_texture.get(), m_umaLease)) {
                m_umaLease.reset();
                if (!m_texture->create()) {
                    m_texture.reset();
                    setState(ResidencyState::CpuFallback);
                    return false;
                }
            }
            m_uploadPending = true;
        }
        if (!ensureSharedGeometry())
            return false;
        if (!m_uniforms) {
            m_uniforms.reset(rhi()->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, kUniformBytes));
            if (!m_uniforms->create()) { destroyResources(); return false; }
        }
        if (!m_bindings) {
            m_bindings.reset(rhi()->newShaderResourceBindings());
            m_bindings->setBindings({
                QRhiShaderResourceBinding::uniformBuffer(0,
                    QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage,
                                                         m_uniforms.get()),
                QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage,
                                                          m_texture.get(), m_sampler.get()),
                QRhiShaderResourceBinding::sampledTexture(2, QRhiShaderResourceBinding::FragmentStage,
                                                          m_lutTexture.get(), m_lutSampler.get()),
                QRhiShaderResourceBinding::sampledTexture(3, QRhiShaderResourceBinding::FragmentStage,
                                                          m_curveTexture.get(), m_lutSampler.get()),
            });
            if (!m_bindings->create()) { destroyResources(); return false; }
        }
        return ensurePipeline(m_bindings.get());
    }

    bool ensureSharedGeometry()
    {
        if (!m_vertices) {
            m_vertices.reset(rhi()->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer, 64));
            if (!m_vertices->create()) { destroyResources(); return false; }
            m_verticesPending = true;
        }
        if (!m_sampler) {
            m_sampler.reset(rhi()->newSampler(QRhiSampler::Linear, QRhiSampler::Linear,
                QRhiSampler::None, QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
            if (!m_sampler->create()) { destroyResources(); return false; }
        }
        if (!m_lutSampler) {
            m_lutSampler.reset(rhi()->newSampler(QRhiSampler::Linear, QRhiSampler::Linear,
                QRhiSampler::None, QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
            if (!m_lutSampler->create()) { destroyResources(); return false; }
        }
        const bool wantFullLut = !m_displayLut.isIdentity && !m_displayLut.rgba16fBytes.isEmpty();
        if (!m_lutTexture || (wantFullLut && !m_lutAllocatedFull)) {
            const QRhiTexture::Format lutFmt = rhi()->isTextureFormatSupported(QRhiTexture::RGBA16F)
                ? QRhiTexture::RGBA16F : QRhiTexture::RGBA8;
            const QSize lutSize = wantFullLut
                ? m_displayLut.stripTextureSize()
                : QSize(2, 2);
            m_lutTexture.reset(rhi()->newTexture(lutFmt, lutSize));
            if (!m_lutTexture->create()) { destroyResources(); return false; }
            m_lutAllocatedFull = wantFullLut;
            m_lutDirty = true;
            m_dummyColorPending = true;
            // SRBs hold raw texture pointers; rebuild SRBs when m_lutTexture handle changes.
            m_bindings.reset();
            m_pipeline.reset();
            if (m_pyramidOverview || !m_pyramidTiles.isEmpty())
                clearPyramidTextures();
        }
        if (!m_curveTexture) {
            const QRhiTexture::Format curveFmt = rhi()->isTextureFormatSupported(QRhiTexture::RGBA16F)
                ? QRhiTexture::RGBA16F : QRhiTexture::RGBA8;
            m_curveTexture.reset(rhi()->newTexture(curveFmt, QSize(256, 1)));
            if (!m_curveTexture->create()) { destroyResources(); return false; }
            m_curveDirty = true;
            m_dummyColorPending = true;
        }
        return true;
    }

    void syncColorLutUploads(QRhiResourceUpdateBatch *updates)
    {
        if (!updates || !m_lutTexture || !m_curveTexture)
            return;
        if (m_dummyColorPending) {
            if (!m_lutAllocatedFull) {
                if (m_lutTexture->format() == QRhiTexture::RGBA16F) {
                    const std::array<qfloat16, 16> zero{};
                    QRhiTextureSubresourceUploadDescription sub(zero.data(), quint32(sizeof(zero)));
                    sub.setDataStride(16);
                    updates->uploadTexture(m_lutTexture.get(),
                        QRhiTextureUploadDescription(QRhiTextureUploadEntry(0, 0, sub)));
                } else {
                    QImage dummy(2, 2, QImage::Format_RGBA8888);
                    dummy.fill(Qt::black);
                    updates->uploadTexture(m_lutTexture.get(), dummy);
                }
            }
            if (m_curveDirty && m_grading.curveRgba16f.isEmpty()) {
                if (m_curveTexture->format() == QRhiTexture::RGBA16F) {
                    std::array<qfloat16, 256 * 4> ident{};
                    for (int i = 0; i < 256; ++i) {
                        const qfloat16 v(float(i) / 255.0f);
                        ident[size_t(i) * 4 + 0] = v;
                        ident[size_t(i) * 4 + 1] = v;
                        ident[size_t(i) * 4 + 2] = v;
                        ident[size_t(i) * 4 + 3] = qfloat16(1.0f);
                    }
                    QRhiTextureSubresourceUploadDescription sub(ident.data(), quint32(sizeof(ident)));
                    sub.setDataStride(256 * 8);
                    updates->uploadTexture(m_curveTexture.get(),
                        QRhiTextureUploadDescription(QRhiTextureUploadEntry(0, 0, sub)));
                } else {
                    QImage ident8(256, 1, QImage::Format_RGBA8888);
                    for (int i = 0; i < 256; ++i)
                        ident8.setPixelColor(i, 0, QColor(i, i, i, 255));
                    updates->uploadTexture(m_curveTexture.get(), ident8);
                }
                m_curveDirty = false;
            }
            m_dummyColorPending = false;
        }
        if (m_lutDirty && m_lutAllocatedFull && !m_displayLut.isIdentity) {
            const qsizetype expectedBytes = qsizetype(core::DisplayLut3DPayload::kStripWidth)
                * core::DisplayLut3DPayload::kStripHeight * 8;
            if (m_displayLut.rgba16fBytes.size() >= expectedBytes) {
                if (m_lutTexture->format() == QRhiTexture::RGBA16F) {
                    QRhiTextureSubresourceUploadDescription sub(
                        m_displayLut.rgba16fBytes.constData(), quint32(expectedBytes));
                    sub.setDataStride(quint32(core::DisplayLut3DPayload::kStripWidth * 8));
                    updates->uploadTexture(m_lutTexture.get(),
                        QRhiTextureUploadDescription(QRhiTextureUploadEntry(0, 0, sub)));
                } else {
                    const auto *src = reinterpret_cast<const qfloat16 *>(m_displayLut.rgba16fBytes.constData());
                    QImage strip8(core::DisplayLut3DPayload::kStripWidth,
                                  core::DisplayLut3DPayload::kStripHeight,
                                  QImage::Format_RGBA8888);
                    for (int y = 0; y < strip8.height(); ++y) {
                        auto *dst = strip8.scanLine(y);
                        for (int x = 0; x < strip8.width(); ++x) {
                            const qsizetype idx = (qsizetype(y) * strip8.width() + x) * 4;
                            dst[x * 4 + 0] = uchar(qBound(0, qRound(float(src[idx + 0]) * 255.0f), 255));
                            dst[x * 4 + 1] = uchar(qBound(0, qRound(float(src[idx + 1]) * 255.0f), 255));
                            dst[x * 4 + 2] = uchar(qBound(0, qRound(float(src[idx + 2]) * 255.0f), 255));
                            dst[x * 4 + 3] = 255;
                        }
                    }
                    updates->uploadTexture(m_lutTexture.get(), strip8);
                }
            }
            m_lutDirty = false;
        }
        if (m_curveDirty) {
            if (m_grading.curveRgba16f.size() >= 256 * 8) {
                if (m_curveTexture->format() == QRhiTexture::RGBA16F) {
                    QRhiTextureSubresourceUploadDescription sub(
                        m_grading.curveRgba16f.constData(), 256 * 8);
                    sub.setDataStride(256 * 8);
                    updates->uploadTexture(m_curveTexture.get(),
                        QRhiTextureUploadDescription(QRhiTextureUploadEntry(0, 0, sub)));
                } else {
                    const auto *src = reinterpret_cast<const qfloat16 *>(m_grading.curveRgba16f.constData());
                    QImage c8(256, 1, QImage::Format_RGBA8888);
                    auto *dst = c8.scanLine(0);
                    for (int i = 0; i < 256; ++i) {
                        dst[i * 4 + 0] = uchar(qBound(0, qRound(float(src[i * 4 + 0]) * 255.0f), 255));
                        dst[i * 4 + 1] = uchar(qBound(0, qRound(float(src[i * 4 + 1]) * 255.0f), 255));
                        dst[i * 4 + 2] = uchar(qBound(0, qRound(float(src[i * 4 + 2]) * 255.0f), 255));
                        dst[i * 4 + 3] = 255;
                    }
                    updates->uploadTexture(m_curveTexture.get(), c8);
                }
            }
            m_curveDirty = false;
        }
    }

    bool ensurePipeline(QRhiShaderResourceBindings *bindings)
    {
        if (!m_pipeline) {
            const auto vertexShader = loadShader(":/janus/shaders/residency.vert.qsb");
            const auto fragmentShader = loadShader(":/janus/shaders/residency.frag.qsb");
            if (!vertexShader.isValid() || !fragmentShader.isValid())
                return false;
            m_pipeline.reset(rhi()->newGraphicsPipeline());
            m_pipeline->setShaderStages({{QRhiShaderStage::Vertex, vertexShader},
                                         {QRhiShaderStage::Fragment, fragmentShader}});
            QRhiVertexInputLayout layout;
            layout.setBindings({QRhiVertexInputBinding(4 * sizeof(float))});
            layout.setAttributes({
                QRhiVertexInputAttribute(0, 0, QRhiVertexInputAttribute::Float2, 0),
                QRhiVertexInputAttribute(0, 1, QRhiVertexInputAttribute::Float2, 2 * sizeof(float)),
            });
            m_pipeline->setVertexInputLayout(layout);
            m_pipeline->setTopology(QRhiGraphicsPipeline::TriangleStrip);
            m_pipeline->setSampleCount(renderTarget()->sampleCount());
            m_pipeline->setShaderResourceBindings(bindings);
            m_pipeline->setRenderPassDescriptor(renderTarget()->renderPassDescriptor());
            if (!m_pipeline->create()) { m_pipeline.reset(); return false; }
        }
        return true;
    }

    Widget *m_owner = nullptr;
    QRhi *m_resourceRhi = nullptr;
    std::unique_ptr<QRhiTexture> m_texture, m_lutTexture, m_curveTexture;
    MetalUmaLease m_umaLease;
    std::unique_ptr<QRhiBuffer> m_vertices, m_uniforms;
    std::unique_ptr<QRhiSampler> m_sampler, m_lutSampler;
    std::unique_ptr<QRhiShaderResourceBindings> m_bindings;
    std::unique_ptr<QRhiGraphicsPipeline> m_pipeline;
    core::DisplayLut3DPayload m_displayLut;
    uikit::GpuLiveGradingParams m_grading;
    bool m_highDepthEnabled = false;
    bool m_colorLutFloatSupported = false;
    bool m_lutAllocatedFull = false;
    bool m_lutDirty = true;
    bool m_curveDirty = true;
    bool m_dummyColorPending = true;
    QImage m_cpuTile;
    QPointer<PyramidRenderer> m_pyramid;
    QMetaObject::Connection m_pyramidChangedConnection, m_pyramidUpdatedConnection, m_pyramidDestroyedConnection;
    QSize m_pyramidSourceSize;
    quint64 m_pyramidGeneration = 0, m_pyramidTick = 0, m_pyramidTotalUploads = 0;
    qint64 m_pyramidBudget = 96ll * 1024 * 1024, m_pyramidUploadBudget = 4ll * 1024 * 1024;
    qint64 m_pyramidBytes = 0, m_pyramidLastUploadBytes = 0;
    qint64 m_pyramidMaximumUploadBytes = 0;
    int m_pyramidVisibleTiles = 0, m_pyramidDrawableTiles = 0;
    QHash<GpuTileKey, std::shared_ptr<GpuTile>> m_pyramidTiles;
    std::shared_ptr<GpuTile> m_pyramidOverview;
    quint64 m_generation = 0, m_gpuGeneration = 0, m_nextRequestId = 0;
    quint64 m_presentationRevision = 0, m_renderedGeneration = 0, m_renderedRevision = 0;
    bool m_externalTransform = false, m_framePending = false, m_failureReported = false;
    bool m_canvasBackground = false, m_checkerEnabled = false;
    QTransform m_sourceToViewport;
    QColor m_stage = Qt::black, m_checkerA = Qt::white, m_checkerB = Qt::gray;
    qreal m_checkerSide = 0;
    QPointF m_checkerOrigin;
    int m_maximumDimension = kMaxSourceDimension;
    bool m_uploadPending = false, m_textureDirty = true, m_verticesPending = true;
    bool m_initialized = false, m_destroying = false, m_hardwareAccelerated = false;
    bool m_unifiedMemoryAdapter = false;
    bool m_readbackHealthy = true;
    QString m_backendName, m_adapterName;
    ResidencyState m_state = ResidencyState::CpuFallback;
    QHash<quint64, std::shared_ptr<ReadbackRequest>> m_requests;
    std::shared_ptr<ReadbackBudget> m_readbackBudget = std::make_shared<ReadbackBudget>();
    std::shared_ptr<ReadbackRegistry> m_readbackRegistry;
#if QT_CONFIG(vulkan) && __has_include(<vulkan/vulkan.h>)
    std::unique_ptr<QVulkanInstance> m_vulkanInstance;
#endif
};
#else
class RhiResidencyWidget::Impl final : public QWidget {
public:
    explicit Impl(RhiResidencyWidget *owner) : QWidget(owner) {
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }

    Backend backend() const noexcept { return Backend::Null; }
    bool setBackend(Backend) { return false; }
    QString activeBackendName() const { return QStringLiteral("Null"); }
    QString adapterName() const { return {}; }
    bool hardwareAccelerated() const noexcept { return false; }
    int maximumTextureDimension() const noexcept { return kMaxSourceDimension; }
    bool supportsSourceSize(const QSize &size) const noexcept {
        if (size.width() <= 0 || size.height() <= 0)
            return false;
        if (size.width() > kMaxSourceDimension || size.height() > kMaxSourceDimension)
            return false;
        return qint64(size.width()) * size.height() * 4 <= kMaxSourceBytes;
    }
    bool supportsSourceImage(const QImage &image) const noexcept {
        if (image.isNull())
            return false;
        const qint64 bpp = (m_highDepthEnabled && image.depth() > 32) ? 8 : 4;
        const QSize size = image.size();
        return size.width() > 0 && size.height() > 0
            && size.width() <= kMaxSourceDimension && size.height() <= kMaxSourceDimension
            && qint64(size.width()) * size.height() * bpp <= kMaxSourceBytes;
    }
    void setTile(const QImage &tile) {
        ++m_generation;
        m_cpuTile = tile;
    }
    bool setPyramidSource(PyramidRenderer *) { return false; }
    PyramidRenderer *pyramidSource() const noexcept { return nullptr; }
    void setPyramidCacheBudget(qint64) {}
    void setPyramidUploadBudget(qint64) {}
    PyramidDiagnostics pyramidDiagnostics() const noexcept { return {}; }
    qint64 sourceTextureBytes() const noexcept { return 0; }
    bool setSourceToViewportTransform(const QTransform &) { return false; }
    void resetSourceToViewportTransform() {}
    quint64 presentationRevision() const noexcept { return 0; }
    void setCanvasBackground(const QColor &, bool, const QColor &, const QColor &, qreal, const QPointF &) {}
    void resetCanvasBackground() {}
    QImage cpuTile() const { return m_cpuTile; }
    ReadbackResult readbackTile() const {
        return {ReadbackSource::None, {}, QStringLiteral("QRhiWidget disabled"), ReadbackResult::Status::Failed};
    }
    quint64 requestReadback() { return 0; }
    void cancelReadback(quint64) {}
    int pendingReadbackCount() const noexcept { return 0; }
    QImage grabRenderedImage() { return {}; }
    ResidencyState residencyState() const noexcept { return ResidencyState::CpuFallback; }
    bool isZeroCopyUmaTextureResident() const noexcept { return false; }
    bool isUnifiedMemoryAdapter() const noexcept { return false; }
    quint64 generation() const noexcept { return m_generation; }
    void setHighDepthEnabled(bool enabled) { m_highDepthEnabled = enabled; }
    bool highDepthEnabled() const noexcept { return m_highDepthEnabled; }
    bool supportsGpuColorPipeline() const noexcept { return false; }
    void setDisplayLut3D(const core::DisplayLut3DPayload &) {}
    void clearDisplayLut3D() {}
    quint64 activeDisplayLutToken() const noexcept { return 0; }
    void setLiveGradingParams(const uikit::GpuLiveGradingParams &) {}
    void clearLiveGradingParams() {}

private:
    QImage m_cpuTile;
    quint64 m_generation = 0;
    bool m_highDepthEnabled = false;
};
#endif

RhiResidencyWidget::RhiResidencyWidget(QWidget *parent)
    : QWidget(parent), m_impl(std::make_unique<Impl>(this))
{
    qRegisterMetaType<ReadbackResult>();
    setAttribute(Qt::WA_TransparentForMouseEvents);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_impl.get());
}
RhiResidencyWidget::~RhiResidencyWidget() = default;
RhiResidencyWidget::Backend RhiResidencyWidget::backend() const noexcept { return m_impl->backend(); }
bool RhiResidencyWidget::setBackend(Backend backend) { return m_impl->setBackend(backend); }
QString RhiResidencyWidget::activeBackendName() const { return m_impl->activeBackendName(); }
QString RhiResidencyWidget::adapterName() const { return m_impl->adapterName(); }
bool RhiResidencyWidget::hardwareAccelerated() const noexcept { return m_impl->hardwareAccelerated(); }
qint64 RhiResidencyWidget::maximumSourceBytes() noexcept { return kMaxSourceBytes; }
int RhiResidencyWidget::maximumTextureDimension() const noexcept { return m_impl->maximumTextureDimension(); }
bool RhiResidencyWidget::supportsSourceSize(const QSize &size) const noexcept { return m_impl->supportsSourceSize(size); }
bool RhiResidencyWidget::supportsSourceImage(const QImage &image) const noexcept { return m_impl->supportsSourceImage(image); }
void RhiResidencyWidget::setTile(const QImage &tile) { m_impl->setTile(tile); }
bool RhiResidencyWidget::setPyramidSource(PyramidRenderer *renderer) { return m_impl->setPyramidSource(renderer); }
PyramidRenderer *RhiResidencyWidget::pyramidSource() const noexcept { return m_impl->pyramidSource(); }
void RhiResidencyWidget::setPyramidCacheBudget(qint64 bytes) { m_impl->setPyramidCacheBudget(bytes); }
void RhiResidencyWidget::setPyramidUploadBudget(qint64 bytes) { m_impl->setPyramidUploadBudget(bytes); }
RhiResidencyWidget::PyramidDiagnostics RhiResidencyWidget::pyramidDiagnostics() const noexcept
{ return m_impl->pyramidDiagnostics(); }
qint64 RhiResidencyWidget::sourceTextureBytes() const noexcept { return m_impl->sourceTextureBytes(); }
bool RhiResidencyWidget::setSourceToViewportTransform(const QTransform &transform)
{
    return m_impl->setSourceToViewportTransform(transform);
}
void RhiResidencyWidget::resetSourceToViewportTransform() { m_impl->resetSourceToViewportTransform(); }
quint64 RhiResidencyWidget::presentationRevision() const noexcept { return m_impl->presentationRevision(); }
void RhiResidencyWidget::setCanvasBackground(const QColor &stage, bool checkerEnabled,
    const QColor &checkerA, const QColor &checkerB, qreal checkerSide, const QPointF &checkerOrigin)
{
    m_impl->setCanvasBackground(stage, checkerEnabled, checkerA, checkerB, checkerSide, checkerOrigin);
}
void RhiResidencyWidget::resetCanvasBackground() { m_impl->resetCanvasBackground(); }
QImage RhiResidencyWidget::cpuTile() const { return m_impl->cpuTile(); }
RhiResidencyWidget::ReadbackResult RhiResidencyWidget::readbackTile() const { return m_impl->readbackTile(); }
quint64 RhiResidencyWidget::requestReadback() { return m_impl->requestReadback(); }
void RhiResidencyWidget::cancelReadback(quint64 id) { m_impl->cancelReadback(id); }
int RhiResidencyWidget::pendingReadbackCount() const noexcept { return m_impl->pendingReadbackCount(); }
QImage RhiResidencyWidget::grabRenderedImage()
{
    layout()->activate();
    return m_impl->grabRenderedImage();
}
RhiResidencyWidget::ResidencyState RhiResidencyWidget::residencyState() const noexcept { return m_impl->residencyState(); }
bool RhiResidencyWidget::isZeroCopyUmaTextureResident() const noexcept { return m_impl->isZeroCopyUmaTextureResident(); }
bool RhiResidencyWidget::isUnifiedMemoryAdapter() const noexcept { return m_impl->isUnifiedMemoryAdapter(); }
quint64 RhiResidencyWidget::generation() const noexcept { return m_impl->generation(); }
void RhiResidencyWidget::setHighDepthEnabled(bool enabled) { m_impl->setHighDepthEnabled(enabled); }
bool RhiResidencyWidget::highDepthEnabled() const noexcept { return m_impl->highDepthEnabled(); }
bool RhiResidencyWidget::supportsGpuColorPipeline() const noexcept { return m_impl->supportsGpuColorPipeline(); }
void RhiResidencyWidget::setDisplayLut3D(const core::DisplayLut3DPayload &lut) { m_impl->setDisplayLut3D(lut); }
void RhiResidencyWidget::clearDisplayLut3D() { m_impl->clearDisplayLut3D(); }
quint64 RhiResidencyWidget::activeDisplayLutToken() const noexcept { return m_impl->activeDisplayLutToken(); }
void RhiResidencyWidget::setLiveGradingParams(const uikit::GpuLiveGradingParams &params) { m_impl->setLiveGradingParams(params); }
void RhiResidencyWidget::clearLiveGradingParams() { m_impl->clearLiveGradingParams(); }

} // namespace janus::ui
