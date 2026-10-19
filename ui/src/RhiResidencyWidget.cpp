#include "RhiResidencyWidget.h"

#include <QColorSpace>
#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <QMatrix4x4>
#include <QPointer>
#include <QTimer>
#include <QVBoxLayout>
#include <rhi/qrhi.h>
#include <rhi/qshader.h>
#include <qrhiwidget.h>

namespace janus::ui {
namespace {
using Widget = RhiResidencyWidget;
using Result = Widget::ReadbackResult;
constexpr int kMaxReadbacks = 4;
constexpr qint64 kMaxReadbackBytes = 256ll * 1024 * 1024;
constexpr int kReadbackTimeoutMs = 5000;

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
        connect(this, &QRhiWidget::renderFailed, this, [this] {
            failRequests(QStringLiteral("The rendering backend is unavailable."));
            setState(ResidencyState::CpuFallback);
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
    }

    Backend backend() const noexcept { return fromQtApi(api()); }
    bool setBackend(Backend backend)
    {
        if (api() == toQtApi(backend))
            return true;
        if (m_initialized || window()->isVisible())
            return false;
        setApi(toQtApi(backend));
        return true;
    }
    QString activeBackendName() const { return m_backendName; }
    QString adapterName() const { return m_adapterName; }
    bool hardwareAccelerated() const noexcept { return m_hardwareAccelerated; }

    void setTile(const QImage &tile)
    {
        cancelRequests(QStringLiteral("The source image changed."));
        ++m_generation;
        m_cpuTile = tile.isNull() ? QImage() : tile.convertToFormat(QImage::Format_RGBA8888);
        // Rebuild texture and bindings during the next render, where the QRhi
        // is guaranteed to be current. The existing frame can finish safely.
        m_textureDirty = true;
        m_uploadPending = !m_cpuTile.isNull();
        m_gpuGeneration = 0;
        setState(m_uploadPending ? ResidencyState::UploadPending : ResidencyState::CpuFallback);
        update();
    }
    QImage cpuTile() const { return m_cpuTile; }
    Result readbackTile() const
    {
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
        request->colorSpace = m_cpuTile.colorSpace();
        request->dotsPerMeterX = m_cpuTile.dotsPerMeterX();
        request->dotsPerMeterY = m_cpuTile.dotsPerMeterY();
        request->devicePixelRatio = m_cpuTile.devicePixelRatio();
        request->bytes = qint64(request->size.width()) * request->size.height() * 4;
        request->budget = m_readbackBudget;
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
    quint64 generation() const noexcept { return m_generation; }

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
        const auto driver = rhi()->driverInfo();
        m_adapterName = QString::fromUtf8(driver.deviceName);
        m_hardwareAccelerated = driver.deviceType == QRhiDriverInfo::IntegratedDevice
            || driver.deviceType == QRhiDriverInfo::DiscreteDevice
            || driver.deviceType == QRhiDriverInfo::ExternalDevice;
        // Qt 6.10.1's DXGI helper reports every non-software adapter as
        // UnknownDevice (it cannot distinguish integrated/discrete here).
        // CpuDevice is set from DXGI_ADAPTER_FLAG_SOFTWARE for WARP.
        if ((rhi()->backend() == QRhi::D3D11 || rhi()->backend() == QRhi::D3D12)
            && driver.deviceType == QRhiDriverInfo::UnknownDevice && !driver.deviceName.isEmpty())
            m_hardwareAccelerated = true;
        // Rebuild against the new target's sample count and format.
        m_pipeline.reset();
    }

    void render(QRhiCommandBuffer *cb) override
    {
        if (!rhi() || rhi()->isDeviceLost()) {
            deviceLost();
            return;
        }
        if (!cb || !renderTarget())
            return;
        if (!ensureResources()) {
            setState(ResidencyState::CpuFallback);
            cb->beginPass(renderTarget(), Qt::transparent, {1.0f, 0});
            cb->endPass();
            failRequests(QStringLiteral("The image rendering resources are unavailable."));
            return;
        }

        auto *updates = rhi()->nextResourceUpdateBatch();
        if (m_verticesPending) {
            const float vertices[] = {
                -1, -1, 0, 1,  1, -1, 1, 1,
                -1,  1, 0, 0,  1,  1, 1, 0,
            };
            updates->uploadStaticBuffer(m_vertices.get(), vertices);
            m_verticesPending = false;
        }
        if (m_uploadPending) {
            updates->uploadTexture(m_texture.get(), m_cpuTile);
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
        const float sourceAspect = float(m_cpuTile.width()) / m_cpuTile.height();
        const float targetAspect = float(target.width()) / target.height();
        QMatrix4x4 mvp = rhi()->clipSpaceCorrMatrix();
        mvp.scale(qMin(1.0f, sourceAspect / targetAspect),
                  qMin(1.0f, targetAspect / sourceAspect));
        updates->updateDynamicBuffer(m_uniforms.get(), 0, 64, mvp.constData());
        submitReadbacks(updates);

        cb->beginPass(renderTarget(), Qt::transparent, {1.0f, 0}, updates);
        cb->setGraphicsPipeline(m_pipeline.get());
        cb->setViewport(QRhiViewport(0, 0, target.width(), target.height()));
        cb->setShaderResources(m_bindings.get());
        const QRhiCommandBuffer::VertexInput vertexInput(m_vertices.get(), 0);
        cb->setVertexInput(0, 1, &vertexInput);
        cb->draw(4);
        cb->endPass();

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
        setState(m_cpuTile.isNull() ? ResidencyState::CpuFallback : ResidencyState::UploadPending);
    }

private:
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
                if (raw->format == QRhiTexture::RGBA8 && raw->pixelSize == request->size
                    && raw->data.size() >= request->bytes) {
                    // Source texels are top-down. Framebuffer Y-up correction
                    // does not apply to an uploaded source texture.
                    QImage view(reinterpret_cast<const uchar *>(raw->data.constData()),
                                request->size.width(), request->size.height(),
                                qsizetype(request->size.width()) * 4, QImage::Format_RGBA8888);
                    QImage image = view.copy();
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
        destroyResources();
        setState(ResidencyState::DeviceLost);
        QMetaObject::invokeMethod(m_owner, [owner = QPointer<Widget>(m_owner)] {
            if (owner)
                emit owner->deviceResetToCpu();
        }, Qt::QueuedConnection);
    }

    void destroyResources()
    {
        m_pipeline.reset();
        m_bindings.reset();
        m_texture.reset();
        m_sampler.reset();
        m_uniforms.reset();
        m_vertices.reset();
        m_verticesPending = true;
        m_textureDirty = true;
        m_uploadPending = !m_cpuTile.isNull();
        m_gpuGeneration = 0;
    }

    bool ensureResources()
    {
        if (m_textureDirty) {
            m_pipeline.reset();
            m_bindings.reset();
            m_texture.reset();
            m_textureDirty = false;
        }
        if (m_cpuTile.isNull()) {
            setState(ResidencyState::CpuFallback);
            return false;
        }
        const int maxSize = rhi()->resourceLimit(QRhi::TextureSizeMax);
        if (m_cpuTile.width() > maxSize || m_cpuTile.height() > maxSize) {
            setState(ResidencyState::CpuFallback);
            return false;
        }
        if (!m_texture) {
            m_texture.reset(rhi()->newTexture(QRhiTexture::RGBA8, m_cpuTile.size(), 1,
                                              QRhiTexture::UsedAsTransferSource));
            if (!m_texture->create()) {
                m_texture.reset();
                setState(ResidencyState::CpuFallback);
                return false;
            }
            m_uploadPending = true;
        }
        if (!m_vertices) {
            m_vertices.reset(rhi()->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer, 64));
            if (!m_vertices->create()) { destroyResources(); return false; }
            m_verticesPending = true;
        }
        if (!m_uniforms) {
            m_uniforms.reset(rhi()->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, 64));
            if (!m_uniforms->create()) { destroyResources(); return false; }
        }
        if (!m_sampler) {
            m_sampler.reset(rhi()->newSampler(QRhiSampler::Linear, QRhiSampler::Linear,
                QRhiSampler::None, QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
            if (!m_sampler->create()) { destroyResources(); return false; }
        }
        if (!m_bindings) {
            m_bindings.reset(rhi()->newShaderResourceBindings());
            m_bindings->setBindings({
                QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::VertexStage,
                                                         m_uniforms.get()),
                QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage,
                                                          m_texture.get(), m_sampler.get()),
            });
            if (!m_bindings->create()) { destroyResources(); return false; }
        }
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
            m_pipeline->setShaderResourceBindings(m_bindings.get());
            m_pipeline->setRenderPassDescriptor(renderTarget()->renderPassDescriptor());
            if (!m_pipeline->create()) { m_pipeline.reset(); return false; }
        }
        return true;
    }

    Widget *m_owner = nullptr;
    QRhi *m_resourceRhi = nullptr;
    std::unique_ptr<QRhiTexture> m_texture;
    std::unique_ptr<QRhiBuffer> m_vertices, m_uniforms;
    std::unique_ptr<QRhiSampler> m_sampler;
    std::unique_ptr<QRhiShaderResourceBindings> m_bindings;
    std::unique_ptr<QRhiGraphicsPipeline> m_pipeline;
    QImage m_cpuTile;
    quint64 m_generation = 0, m_gpuGeneration = 0, m_nextRequestId = 0;
    bool m_uploadPending = false, m_textureDirty = true, m_verticesPending = true;
    bool m_initialized = false, m_destroying = false, m_hardwareAccelerated = false;
    bool m_readbackHealthy = true;
    QString m_backendName, m_adapterName;
    ResidencyState m_state = ResidencyState::CpuFallback;
    QHash<quint64, std::shared_ptr<ReadbackRequest>> m_requests;
    std::shared_ptr<ReadbackBudget> m_readbackBudget = std::make_shared<ReadbackBudget>();
    std::shared_ptr<ReadbackRegistry> m_readbackRegistry;
};

RhiResidencyWidget::RhiResidencyWidget(QWidget *parent)
    : QWidget(parent), m_impl(std::make_unique<Impl>(this))
{
    qRegisterMetaType<ReadbackResult>();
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
void RhiResidencyWidget::setTile(const QImage &tile) { m_impl->setTile(tile); }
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
quint64 RhiResidencyWidget::generation() const noexcept { return m_impl->generation(); }

} // namespace janus::ui
