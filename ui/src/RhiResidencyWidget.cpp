#include "RhiResidencyWidget.h"

#include <QVBoxLayout>
#include <private/qrhinull_p.h>
#include <rhi/qrhi.h>
#include <qrhiwidget.h>

namespace janus::ui {
namespace {
QRhiWidget::Api toQtApi(RhiResidencyWidget::Backend backend)
{
    switch (backend) {
    case RhiResidencyWidget::Backend::OpenGL: return QRhiWidget::Api::OpenGL;
    case RhiResidencyWidget::Backend::Metal: return QRhiWidget::Api::Metal;
    case RhiResidencyWidget::Backend::Vulkan: return QRhiWidget::Api::Vulkan;
    case RhiResidencyWidget::Backend::Direct3D11: return QRhiWidget::Api::Direct3D11;
    case RhiResidencyWidget::Backend::Direct3D12: return QRhiWidget::Api::Direct3D12;
    case RhiResidencyWidget::Backend::Null: break;
    }
    return QRhiWidget::Api::Null;
}

RhiResidencyWidget::Backend fromQtApi(QRhiWidget::Api api)
{
    switch (api) {
    case QRhiWidget::Api::OpenGL: return RhiResidencyWidget::Backend::OpenGL;
    case QRhiWidget::Api::Metal: return RhiResidencyWidget::Backend::Metal;
    case QRhiWidget::Api::Vulkan: return RhiResidencyWidget::Backend::Vulkan;
    case QRhiWidget::Api::Direct3D11: return RhiResidencyWidget::Backend::Direct3D11;
    case QRhiWidget::Api::Direct3D12: return RhiResidencyWidget::Backend::Direct3D12;
    case QRhiWidget::Api::Null: break;
    }
    return RhiResidencyWidget::Backend::Null;
}
} // namespace

class RhiResidencyWidget::Impl final : public QRhiWidget {
public:
    explicit Impl(RhiResidencyWidget *owner)
        : QRhiWidget(owner), m_owner(owner)
    {
        setApi(QRhiWidget::Api::Null);
        setMinimumSize(1, 1);
    }

    ~Impl() override
    {
        releaseGpuTexture();
    }

    RhiResidencyWidget::Backend backend() const noexcept
    {
        return fromQtApi(api());
    }

    void setBackend(RhiResidencyWidget::Backend backend)
    {
        if (api() == toQtApi(backend))
            return;
        releaseGpuTexture();
        setApi(toQtApi(backend));
        m_uploadPending = !m_cpuTile.isNull();
        setState(m_cpuTile.isNull()
                     ? RhiResidencyWidget::ResidencyState::CpuFallback
                     : RhiResidencyWidget::ResidencyState::UploadPending);
        update();
    }

    void setTile(const QImage &tile)
    {
        ++m_generation;
        m_cpuTile = tile.isNull() ? QImage() : tile.convertToFormat(QImage::Format_RGBA8888);
        releaseGpuTexture();
        m_uploadPending = !m_cpuTile.isNull();
        setState(m_uploadPending
                     ? RhiResidencyWidget::ResidencyState::UploadPending
                     : RhiResidencyWidget::ResidencyState::CpuFallback);
        update();
    }

    QImage cpuTile() const
    {
        return m_cpuTile;
    }

    RhiResidencyWidget::ReadbackResult readbackTile() const
    {
        if (m_cpuTile.isNull())
            return {RhiResidencyWidget::ReadbackSource::None, {},
                    QStringLiteral("No tile has been uploaded.")};

        // The Null backend stores uploaded texels in QNullTexture.  Reading
        // that image makes the experiment useful without pretending that a
        // hardware backend has synchronous readback.  Other backends keep the
        // explicit CPU fallback boundary until an asynchronous readback path
        // is added.
        if (m_texture && api() == QRhiWidget::Api::Null
            && m_gpuGeneration == m_generation) {
            const auto *nullTexture = static_cast<const QNullTexture *>(m_texture);
            if (nullTexture->image.size() > 0 && !nullTexture->image[0][0].isNull())
                return {RhiResidencyWidget::ReadbackSource::GpuResident,
                        nullTexture->image[0][0].copy(), {}};
        }

        return {RhiResidencyWidget::ReadbackSource::CpuFallback, m_cpuTile, {}};
    }

    RhiResidencyWidget::ResidencyState residencyState() const noexcept
    {
        return m_state;
    }

    quint64 generation() const noexcept
    {
        return m_generation;
    }

protected:
    void initialize(QRhiCommandBuffer *cb) override
    {
        if (!rhi() || rhi()->isDeviceLost()) {
            deviceLost();
            return;
        }
        if (!ensureTexture())
            return;
        uploadIfNeeded(cb);
    }

    void render(QRhiCommandBuffer *cb) override
    {
        if (!rhi() || rhi()->isDeviceLost()) {
            deviceLost();
            beginEmptyPass(cb);
            return;
        }
        if (!ensureTexture()) {
            beginEmptyPass(cb);
            return;
        }
        uploadIfNeeded(cb);
        beginEmptyPass(cb);
    }

    void releaseResources() override
    {
        releaseGpuTexture();
        if (!m_cpuTile.isNull())
            m_uploadPending = true;
        setState(m_cpuTile.isNull()
                     ? RhiResidencyWidget::ResidencyState::CpuFallback
                     : RhiResidencyWidget::ResidencyState::UploadPending);
    }

private:
    void setState(RhiResidencyWidget::ResidencyState state)
    {
        if (m_state == state)
            return;
        m_state = state;
        emit m_owner->residencyStateChanged(state);
    }

    void deviceLost()
    {
        releaseGpuTexture();
        m_uploadPending = !m_cpuTile.isNull();
        m_state = RhiResidencyWidget::ResidencyState::DeviceLost;
        emit m_owner->residencyStateChanged(m_state);
        emit m_owner->deviceResetToCpu();
        if (!m_cpuTile.isNull())
            setState(RhiResidencyWidget::ResidencyState::CpuFallback);
    }

    void releaseGpuTexture()
    {
        if (!m_texture)
            return;
        m_texture->deleteLater();
        m_texture = nullptr;
        m_gpuGeneration = 0;
    }

    bool ensureTexture()
    {
        if (!rhi() || m_cpuTile.isNull()) {
            setState(RhiResidencyWidget::ResidencyState::CpuFallback);
            return false;
        }
        if (m_texture && m_texture->pixelSize() == m_cpuTile.size())
            return true;
        releaseGpuTexture();
        m_texture = rhi()->newTexture(QRhiTexture::RGBA8, m_cpuTile.size(), 1,
                                      QRhiTexture::UsedAsTransferSource);
        if (!m_texture || !m_texture->create()) {
            releaseGpuTexture();
            m_uploadPending = true;
            setState(RhiResidencyWidget::ResidencyState::CpuFallback);
            return false;
        }
        return true;
    }

    void uploadIfNeeded(QRhiCommandBuffer *cb)
    {
        if (!m_uploadPending || !m_texture || !cb)
            return;
        auto *updates = rhi()->nextResourceUpdateBatch();
        updates->uploadTexture(m_texture, m_cpuTile);
        cb->resourceUpdate(updates);
        m_uploadPending = false;
        m_gpuGeneration = m_generation;
        setState(RhiResidencyWidget::ResidencyState::GpuResident);
        emit m_owner->tileUploaded(m_generation);
    }

    void beginEmptyPass(QRhiCommandBuffer *cb)
    {
        if (!cb || !renderTarget())
            return;
        cb->beginPass(renderTarget(), QColor(Qt::transparent), {1.0f, 0});
        cb->endPass();
    }

    RhiResidencyWidget *m_owner = nullptr;
    QRhiTexture *m_texture = nullptr;
    QImage m_cpuTile;
    quint64 m_generation = 0;
    quint64 m_gpuGeneration = 0;
    bool m_uploadPending = false;
    RhiResidencyWidget::ResidencyState m_state =
        RhiResidencyWidget::ResidencyState::CpuFallback;
};

RhiResidencyWidget::RhiResidencyWidget(QWidget *parent)
    : QWidget(parent), m_impl(std::make_unique<Impl>(this))
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_impl.get());
}

RhiResidencyWidget::~RhiResidencyWidget() = default;

RhiResidencyWidget::Backend RhiResidencyWidget::backend() const noexcept
{
    return m_impl->backend();
}

void RhiResidencyWidget::setBackend(Backend backend)
{
    m_impl->setBackend(backend);
}

void RhiResidencyWidget::setTile(const QImage &tile)
{
    m_impl->setTile(tile);
}

QImage RhiResidencyWidget::cpuTile() const
{
    return m_impl->cpuTile();
}

RhiResidencyWidget::ReadbackResult RhiResidencyWidget::readbackTile() const
{
    return m_impl->readbackTile();
}

RhiResidencyWidget::ResidencyState RhiResidencyWidget::residencyState() const noexcept
{
    return m_impl->residencyState();
}

quint64 RhiResidencyWidget::generation() const noexcept
{
    return m_impl->generation();
}

} // namespace janus::ui
