#include "UpscaleDialog.h"

#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/ThemeTokens.h"
#include "janus/ui/EditToolKit.h"

#include <QCloseEvent>
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <utility>

namespace upscale {
namespace {
constexpr int kPreviewEdge = 128;
constexpr int kPreviewContext = 38;

QSize multiplied(const QSize& size, int factor) {
    return QSize(size.width() * factor, size.height() * factor);
}

QString megabytes(qint64 bytes) { return QString::number((bytes + 999999) / 1000000); }
} // namespace

// B7-02 画布:整张图按舞台缩放显示(缩放结果按尺寸缓存),虚线框出中心局部;右上角
// 放大镜按视图显示局部预览——原图(最近邻放大)、对比(左原图右结果)或结果。
class UpscaleCanvas final : public QWidget {
public:
    explicit UpscaleCanvas(QWidget* parent = nullptr) : QWidget(parent) {
        setObjectName(QStringLiteral("upscaleCanvas"));
        setMinimumSize(360, 300);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }
    void setSource(const QImage& source, const QRect& previewRect) {
        m_source = source;
        m_previewRect = previewRect;
        m_fitted = {};
        update();
    }
    void setImages(const QImage& original, const QImage& result) {
        m_original = original;
        m_result = result;
        update();
    }
    void setScale(int scale) { m_scale = scale; update(); }
    void setViewMode(int mode) { m_view = mode; update(); }
    void setStageColor(const QColor& color) { m_stage = color; update(); }
    // 兼容旧的两态视图调用:原图 / 结果。
    void showOriginal(bool original) { setViewMode(original ? 0 : 2); }

protected:
    void resizeEvent(QResizeEvent*) override { m_fitted = {}; }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(), m_stage.isValid() ? m_stage : palette().color(QPalette::AlternateBase));
        if (m_source.isNull()) return;
        // 画布区:左上留出胶囊,右侧留出放大镜。
        const QRect area = rect().adjusted(24, 56, -24 - 300 - 16, -24);
        const QSize fit = m_source.size().scaled(area.size().expandedTo(QSize(1, 1)), Qt::KeepAspectRatio);
        const QRect target(area.center() - QPoint(fit.width() / 2, fit.height() / 2), fit);
        const qreal dpr = devicePixelRatioF();
        if (m_fitted.isNull() || m_fitted.deviceIndependentSize().toSize() != fit) {
            // 只在尺寸变化时重采样一次(不在每次重画时缩整张大图)。
            m_fitted = QPixmap::fromImage(m_source.scaled((QSizeF(fit) * dpr).toSize(),
                                                          Qt::KeepAspectRatio, Qt::SmoothTransformation));
            m_fitted.setDevicePixelRatio(dpr);
        }
        p.fillRect(target.translated(0, 2), QColor(0, 0, 0, 40));
        p.drawPixmap(target.topLeft(), m_fitted);
        if (!m_previewRect.isEmpty()) {
            const qreal k = qreal(target.width()) / m_source.width();
            const QRectF box(target.left() + m_previewRect.left() * k, target.top() + m_previewRect.top() * k,
                             m_previewRect.width() * k, m_previewRect.height() * k);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(QColor(0, 0, 0, 128), 3));
            p.drawRect(box);
            p.setPen(QPen(Qt::white, 2, Qt::DashLine));
            p.drawRect(box);
        }
        paintLens(p);
    }

private:
    void paintLens(QPainter& p) {
        const QRect lens(width() - 24 - 300, 56, 300, 270);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(lens), 10, 10);
        p.save();
        p.setClipPath(clip);
        p.fillRect(lens, QColor(18, 20, 23, 235));
        QFont bold = font();
        bold.setPixelSize(12);
        bold.setWeight(QFont::DemiBold);
        p.setFont(bold);
        p.setPen(QColor(0xF2F2F4));
        p.drawText(lens.adjusted(10, 0, -10, 0).topLeft() + QPoint(0, 20),
                   qtTrId("局部预览 · 中心 %1 × %2 · %3×")
                       .arg(m_previewRect.width()).arg(m_previewRect.height()).arg(m_scale));
        const QRect body(lens.left(), lens.top() + 30, lens.width(), lens.height() - 30);
        if (m_original.isNull() && m_result.isNull()) {
            QFont normal = font();
            normal.setPixelSize(12);
            p.setFont(normal);
            p.setPen(QColor(0xA9ACB5));
            p.drawText(body, Qt::AlignCenter | Qt::TextWordWrap, qtTrId("正在准备局部预览…"));
            p.restore();
            return;
        }
        const auto draw = [&p](const QImage& image, const QRect& into, Qt::TransformationMode mode) {
            if (image.isNull()) return;
            const QSize s = image.size().scaled(into.size(), Qt::KeepAspectRatioByExpanding);
            const QRect r(into.center() - QPoint(s.width() / 2, s.height() / 2), s);
            p.save();
            p.setClipRect(into, Qt::IntersectClip);
            p.setRenderHint(QPainter::SmoothPixmapTransform, mode == Qt::SmoothTransformation);
            p.drawImage(r, image);
            p.restore();
        };
        const QImage& result = m_result.isNull() ? m_original : m_result;
        if (m_view == 0) {
            draw(m_original, body, Qt::FastTransformation);
        } else if (m_view == 2) {
            draw(result, body, Qt::SmoothTransformation);
        } else {
            const QRect left(body.left(), body.top(), body.width() / 2, body.height());
            const QRect right(left.right() + 1, body.top(), body.width() - left.width(), body.height());
            draw(m_original, left, Qt::FastTransformation);
            draw(result, right, Qt::SmoothTransformation);
            p.fillRect(QRect(left.right() - 0, body.top(), 2, body.height()), Qt::white);
            pill(p, qtTrId("原图"), QPoint(body.left() + 8, body.bottom() - 26), false);
            pill(p, QStringLiteral("AI %1×").arg(m_scale), QPoint(body.right() - 8, body.bottom() - 26), true);
        }
        p.restore();
    }
    void pill(QPainter& p, const QString& text, const QPoint& at, bool alignRight) {
        QFont f = font();
        f.setPixelSize(10);
        p.setFont(f);
        const QFontMetrics fm(f);
        const QSize s(fm.horizontalAdvance(text) + 12, fm.height() + 4);
        const QRect r(alignRight ? QPoint(at.x() - s.width(), at.y()) : at, s);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(18, 20, 23, 204));
        p.drawRoundedRect(r, 4, 4);
        p.setPen(QColor(0xF2F2F4));
        p.drawText(r, Qt::AlignCenter, text);
    }

    QImage m_source;
    QRect m_previewRect;
    QPixmap m_fitted;
    QImage m_original;
    QImage m_result;
    QColor m_stage;
    int m_scale = 2;
    int m_view = 1;
};

UpscaleDialog::UpscaleDialog(const QImage& source, QWidget* parent)
    : QDialog(parent), m_source(source) {
    m_pool.setMaxThreadCount(1);
    m_pool.setExpiryTimeout(-1);
    if (!source.isNull()) {
        const QSize size(std::min(kPreviewEdge, source.width()),
                         std::min(kPreviewEdge, source.height()));
        m_previewRect = QRect(QPoint((source.width() - size.width()) / 2,
                                     (source.height() - size.height()) / 2), size);
        m_contextRect = m_previewRect.adjusted(-kPreviewContext, -kPreviewContext,
                                               kPreviewContext, kPreviewContext)
                           .intersected(source.rect());
    }
    buildUi();
    m_debounce = new QTimer(this);
    m_debounce->setSingleShot(true);
    m_debounce->setInterval(180);
    connect(m_debounce, &QTimer::timeout, this, &UpscaleDialog::startPreview);
    m_progressTimer = new QTimer(this);
    m_progressTimer->setInterval(100);
    connect(m_progressTimer, &QTimer::timeout, this, &UpscaleDialog::updateProgress);
    m_watcher = new QFutureWatcher<WorkResult>(this);
    connect(m_watcher, &QFutureWatcher<WorkResult>::finished,
            this, &UpscaleDialog::finishJob);
    setProperty("busy", false);
    setProperty("previewReady", false);
    setProperty("commitRejected", false);
    setProperty("previewSourceSize", m_previewRect.size());
    refreshModel();
    refreshPlan();
    QTimer::singleShot(0, this, &UpscaleDialog::schedulePreview);
}

UpscaleDialog::~UpscaleDialog() {
    if (m_debounce) m_debounce->stop();
    if (m_progressTimer) m_progressTimer->stop();
    if (m_cancel) m_cancel->store(true, std::memory_order_release);
    if (m_watcher) disconnect(m_watcher, nullptr, this, nullptr);
    m_pool.clear();
    m_pool.waitForDone();
}

void UpscaleDialog::setCommitHandler(CommitHandler handler) {
    m_commit = std::move(handler);
}

void UpscaleDialog::buildUi() {
    setObjectName(QStringLiteral("upscaleDialog"));
    setWindowTitle(qtTrId("AI 超分辨率"));
    janus::ui::fitDialogToScreen(this, QSize(1280, 820), QSize(1000, 640));
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto* body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    root->addLayout(body, 1);

    m_canvas = new UpscaleCanvas(this);
    m_canvas->setSource(m_source, m_previewRect);
    m_canvas->setStageColor(janus::core::tokenColor(
        janus::plugin::ThemeToken::Stage,
        palette().color(QPalette::Window).lightness() < 128 ? janus::plugin::ThemeMode::Dark
                                                            : janus::plugin::ThemeMode::Light));
    m_canvas->setViewMode(1);
    body->addWidget(m_canvas, 1);
    m_views = new janus::ui::CompareSegment(
        {QStringLiteral("upscaleViewOriginal"), QStringLiteral("upscaleViewCompare"),
         QStringLiteral("upscaleViewResult")}, m_canvas);
    m_views->setCurrent(1);
    connect(m_views, &janus::ui::CompareSegment::currentChanged, m_canvas,
            [this](int mode) { m_canvas->setViewMode(mode); });
    m_banner = new janus::ui::StageBanner(m_canvas);
    connect(m_banner, &janus::ui::StageBanner::secondaryTriggered, this, [this] {
        if (m_running && m_job == Job::Apply && m_cancel) {
            m_cancel->store(true, std::memory_order_release);
            m_status->setText(qtTrId("正在停止…"));
        } else {
            m_banner->dismiss();
        }
    });

    m_controls = new janus::ui::EditPanel(this);
    m_controls->setFixedWidth(360);
    m_controls->setHeader(qtTrId("AI 超分辨率"), qtTrId("图片不会上传"));
    body->addWidget(m_controls);

    // ---- 模型(T6) ----
    auto* modelSec = new janus::ui::EditSection(qtTrId("模型"), m_controls);
    m_modelCard = new janus::ui::ModelPrepCard(modelSec);
    const auto& spec = janus::ai::modelSpec(janus::ai::ModelId::SuperResolution);
    m_modelCard->setModelName(spec.name);
    m_modelCard->setFacts({
        {qtTrId("体积"), qtTrId("约 %1 MB + 共享运行库 %2 MB")
                             .arg(megabytes(spec.asset.size), megabytes(janus::ai::runtimeSpec().archive.size))},
        {qtTrId("设备"), qtTrId("在本机 CPU 运行")},
    });
    if (QLabel* description = m_modelCard->factValue(0))
        description->setObjectName(QStringLiteral("upscaleModelDescription"));
    if (QLabel* message = m_modelCard->messageLabel())
        message->setObjectName(QStringLiteral("upscaleModelStatus"));
    m_install = m_modelCard->primaryButton();
    m_install->setObjectName(QStringLiteral("upscaleInstallModel"));
    connect(m_modelCard, &janus::ui::ModelPrepCard::installRequested, this, &UpscaleDialog::installModel);
    connect(m_modelCard, &janus::ui::ModelPrepCard::cancelRequested, this, [this] {
        if (m_cancel) m_cancel->store(true, std::memory_order_release);
    });
    modelSec->addWidget(m_modelCard);
    m_controls->addSection(modelSec);

    // ---- 倍率 ----
    auto* scaleSec = new janus::ui::EditSection(qtTrId("倍率"), m_controls);
    m_scale = new janus::ui::EditSegment({QStringLiteral("2×"), QStringLiteral("4×")},
                                         {QStringLiteral("upscaleScale2"), QStringLiteral("upscaleScale4")},
                                         scaleSec);
    m_scale->setObjectName(QStringLiteral("upscaleScale"));
    m_scale->setAccessibleName(qtTrId("放大倍率"));
    scaleSec->addWidget(m_scale);
    m_controls->addSection(scaleSec);
    connect(m_scale, &janus::ui::EditSegment::currentChanged, this, [this] {
        m_canvas->setScale(options().scale);
        refreshPlan();
        schedulePreview();
    });

    // ---- 输出 ----
    auto* outSec = new janus::ui::EditSection(qtTrId("输出"), m_controls);
    m_dimensions = new QLabel(outSec);
    m_dimensions->setObjectName(QStringLiteral("upscaleDimensions"));
    m_dimensions->setWordWrap(true);
    outSec->addRow(qtTrId("尺寸"), m_dimensions);
    m_memory = new QLabel(outSec);
    m_memory->setObjectName(QStringLiteral("upscaleMemory"));
    m_memory->setWordWrap(true);
    outSec->addRow(qtTrId("内存"), m_memory);
    auto* caution = new janus::ui::EditNote(outSec);
    caution->setMessage(QString(), qtTrId("细节可能与原始场景不同，请先检查预览。"),
                        janus::ui::EditNote::Tone::Warn);
    outSec->addWidget(caution);
    m_controls->addSection(outSec);

    // ---- 统一底栏 ----
    m_footer = new janus::ui::EditFooter(this);
    m_footer->setHistoryVisible(false);
    m_footer->resetButton()->hide();
    root->addWidget(m_footer);
    m_status = m_footer->statusLabel();
    m_status->setObjectName(QStringLiteral("upscaleStatus"));
    m_status->setText(qtTrId("准备中…"));
    m_status->show();
    m_cancelButton = m_footer->cancelButton();
    m_cancelButton->setObjectName(QStringLiteral("upscaleCancel"));
    m_apply = m_footer->applyButton();
    m_apply->setObjectName(QStringLiteral("upscaleApply"));
    m_apply->setEnabled(false);
    m_saveAs = m_footer->applySaveAsButton();
    m_saveAs->setObjectName(QStringLiteral("upscaleApplySaveAs"));
    m_saveAs->setEnabled(false);
    connect(m_cancelButton, &QPushButton::clicked, this, &UpscaleDialog::reject);
    connect(m_apply, &QPushButton::clicked, this, [this] {
        m_saveAsRequested = false;
        apply();
    });
    connect(m_saveAs, &QPushButton::clicked, this, [this] {
        m_saveAsRequested = true;   // 插件在提交成功(accepted)后发 save-as.requested
        apply();
    });
}

Options UpscaleDialog::options() const {
    Options value;
    value.scale = m_scale && m_scale->current() == 1 ? 4 : 2;
    return value;
}

void UpscaleDialog::refreshModel() {
    const auto state = upscale::status();
    m_available = state.available;
    m_modelMessage = state.message;
    setProperty("modelAvailable", m_available);
    m_modelCard->setInstallBytes(janus::ai::pendingDownloadBytes(janus::ai::ModelId::SuperResolution));
    m_modelCard->setState(m_available ? janus::ui::ModelPrepCard::State::Ready
                                      : janus::ui::ModelPrepCard::State::Missing,
                          state.message);
    m_views->setNote(m_available ? QString() : qtTrId("模型未安装 · 只能看原图"));
}

void UpscaleDialog::refreshPlan() {
    const auto value = upscale::plan(m_source, options());
    m_planAllowed = value.allowed();
    m_planError = value.error;
    setProperty("scaleFactor", options().scale);
    setProperty("outputSize", value.outputSize);
    setProperty("planAllowed", m_planAllowed);
    const qint64 outW = qint64(m_source.width()) * options().scale;
    const qint64 outH = qint64(m_source.height()) * options().scale;
    m_dimensions->setText(qtTrId("%1 × %2 → %3 × %4 · %5 Mi 像素")
        .arg(m_source.width()).arg(m_source.height()).arg(outW).arg(outH)
        .arg(QLocale().toString(double(outW * outH) / (1024.0 * 1024.0), 'f', 1)));
    m_memory->setText(m_planAllowed
        ? qtTrId("约 %1 MB 主程序工作内存")
            .arg((value.estimatedHostBytes + 999999) / 1000000)
        : m_planError);
    m_memory->setProperty("janusRole", m_planAllowed ? QString() : QStringLiteral("warning"));
}

void UpscaleDialog::schedulePreview() {
    if (m_closing || m_exclusive || m_documentChanged) return;
    ++m_generation;
    m_previewReady = false;
    setProperty("previewReady", false);
    m_apply->setEnabled(false);
    m_saveAs->setEnabled(false);
    m_canvas->setImages({}, {});
    m_debounce->stop();
    if (m_running) {
        m_pendingPreview = true;
        if (m_cancel) m_cancel->store(true, std::memory_order_release);
        return;
    }
    if (!m_planAllowed) {
        setBusy(false);
        m_status->setText(m_planError);
        return;
    }
    setBusy(true);
    m_status->setText(m_available ? qtTrId("正在生成局部超分预览…") : m_modelMessage);
    m_debounce->start();
}

void UpscaleDialog::startPreview() {
    if (m_closing || m_exclusive || m_documentChanged || !m_planAllowed) return;
    if (m_running) { m_pendingPreview = true; return; }
    startJob(Job::Preview);
}

void UpscaleDialog::startJob(Job kind) {
    if (m_closing || m_running) return;
    m_running = true;
    m_job = kind;
    m_cancel = std::make_shared<std::atomic_bool>(false);
    m_progress = std::make_shared<Progress>();
    m_installProgress = kind == Job::Install ? std::make_shared<janus::ai::InstallProgress>() : nullptr;
    const auto cancel = m_cancel;
    const auto progress = m_progress;
    const auto installProgress = m_installProgress;
    const auto renderOptions = options();
    const auto generation = m_generation;
    const auto source = m_source;
    const auto previewRect = m_previewRect;
    const auto contextRect = m_contextRect;
    const bool available = m_available;
    const QString unavailableMessage = m_modelMessage;
    setBusy(true, kind != Job::Preview);
    if (kind == Job::Install) {
        m_status->setText(qtTrId("正在下载并校验模型，首次安装可能需要几分钟…"));
        m_modelCard->setState(janus::ui::ModelPrepCard::State::Verifying);
    } else if (kind == Job::Apply) {
        m_status->setText(qtTrId("正在处理整张图片…"));
        // B7-05:整图处理在画布底部显示分块进度;停止后保留原图。
        m_banner->present(janus::ui::StageBanner::Tone::Busy, qtTrId("正在本机放大…"),
                          qtTrId("停止后保留原图，不会只套用一半。"), qtTrId("停止"));
        m_banner->setProgress(0, 0);
    }
    m_progressTimer->start();
    m_watcher->setFuture(QtConcurrent::run(&m_pool,
        [source, renderOptions, generation, kind, cancel, progress, installProgress, previewRect,
         contextRect, available, unavailableMessage] {
            WorkResult result;
            result.generation = generation;
            result.kind = kind;
            try {
                if (cancel->load(std::memory_order_acquire)) {
                    result.cancelled = true;
                    return result;
                }
                if (kind == Job::Install) {
                    const auto installed = upscale::install(cancel.get(), installProgress.get());
                    result.error = installed.error;
                    result.cancelled = installed.cancelled;
                    result.failure = int(installed.failure);
                } else {
                    janus::base::HeavyWorkPermit permit;
                    QImage input = source;
                    if (kind == Job::Preview) {
                        result.originalPreview = source.copy(previewRect).scaled(
                            multiplied(previewRect.size(), renderOptions.scale),
                            Qt::IgnoreAspectRatio, Qt::FastTransformation);
                        input = source.copy(contextRect);
                    }
                    if (!available) {
                        result.error = unavailableMessage;
                    } else {
                        const auto rendered = upscale::apply(input, renderOptions,
                                                               cancel.get(), progress.get());
                        result.image = rendered.image;
                        result.error = rendered.error;
                        result.cancelled = rendered.cancelled;
                        if (kind == Job::Preview && !result.image.isNull()) {
                            if (result.image.size() != multiplied(contextRect.size(), renderOptions.scale)) {
                                result.image = {};
                                result.error = qtTrId("超分预览尺寸与请求不符。");
                            } else {
                                const QPoint offset = (previewRect.topLeft() - contextRect.topLeft())
                                    * renderOptions.scale;
                                result.image = result.image.copy(QRect(offset,
                                    multiplied(previewRect.size(), renderOptions.scale)));
                            }
                        }
                    }
                }
                result.cancelled = result.cancelled || cancel->load(std::memory_order_acquire);
            } catch (...) {
                result.cancelled = cancel->load(std::memory_order_acquire);
                result.image = {};
                if (!result.cancelled) result.error = qtTrId("超分处理失败，请检查可用内存或重新安装模型。");
            }
            return result;
        }));
}

void UpscaleDialog::finishJob() {
    const WorkResult result = m_watcher->result();
    m_running = false;
    m_progressTimer->stop();
    m_cancel.reset();
    m_progress.reset();
    m_installProgress.reset();
    if (m_closing) {
        setProperty("busy", false);
        QTimer::singleShot(0, this, [this] { QDialog::reject(); });
        return;
    }
    if (result.kind == Job::Apply) m_banner->dismiss();
    if (result.kind == Job::Preview
        && (m_pendingPreview || result.generation != m_generation)) {
        m_pendingPreview = false;
        setBusy(false);
        schedulePreview();
        return;
    }
    setBusy(false);
    if (result.kind == Job::Install) {
        refreshModel();
        using CardState = janus::ui::ModelPrepCard::State;
        if (result.cancelled) {
            m_status->setText(qtTrId("模型安装已取消。"));
        } else if (!result.error.isEmpty()) {
            m_status->setText(result.error);
            const auto failure = janus::ai::Failure(result.failure);
            m_modelCard->setState(failure == janus::ai::Failure::Offline ? CardState::Offline
                                  : failure == janus::ai::Failure::NoSpace ? CardState::NoSpace
                                                                           : CardState::Failed,
                                  result.error);
        } else if (!m_available) {
            m_status->setText(m_modelMessage);
        } else {
            schedulePreview();
        }
        return;
    }
    if (result.cancelled || result.generation != m_generation) {
        m_status->setText(qtTrId("超分处理已取消。"));
        if (result.kind == Job::Apply && result.cancelled)
            m_banner->present(janus::ui::StageBanner::Tone::Info, qtTrId("已停止，图片没有变化"),
                              QString(), qtTrId("关闭"));
        return;
    }
    if (result.kind == Job::Preview)
        m_canvas->setImages(result.originalPreview, result.image);
    if (!result.error.isEmpty() || result.image.isNull()) {
        m_status->setText(result.error.isEmpty() ? qtTrId("无法生成超分结果。") : result.error);
        return;
    }
    if (result.kind == Job::Apply) {
        if (m_commit && !m_commit(result.image)) {
            m_documentChanged = true;
            m_result = {};
            setProperty("commitRejected", true);
            setBusy(false);
            m_status->setText(qtTrId("图片已变化，超分结果未应用。请关闭窗口后重新打开超分。"));
            // B7-05:处理期间图片变了,结果不自动套用。
            m_banner->present(janus::ui::StageBanner::Tone::Warning,
                              qtTrId("图片已变化，这份结果没有应用"),
                              qtTrId("处理期间主窗口里的图片变了。为避免错位，结果不会自动套用。"),
                              qtTrId("关闭"));
            return;
        }
        m_result = result.image;
        QDialog::accept();
        return;
    }
    m_previewReady = true;
    setProperty("previewReady", true);
    setProperty("previewResultSize", result.image.size());
    setBusy(false);
    m_status->setText(qtTrId("局部预览已更新。应用后将处理整张图片。"));
}

void UpscaleDialog::updateProgress() {
    if (!m_running) return;
    if (m_job == Job::Install && m_installProgress) {
        const int phase = m_installProgress->phase.load(std::memory_order_relaxed);
        if (phase == int(janus::ai::InstallPhase::Downloading)) {
            if (m_modelCard->state() != janus::ui::ModelPrepCard::State::Downloading)
                m_modelCard->setState(janus::ui::ModelPrepCard::State::Downloading);
            m_modelCard->setProgress(m_installProgress->done.load(std::memory_order_relaxed),
                                     m_installProgress->total.load(std::memory_order_relaxed));
        } else if (m_modelCard->state() != janus::ui::ModelPrepCard::State::Verifying) {
            m_modelCard->setState(janus::ui::ModelPrepCard::State::Verifying);
        }
        return;
    }
    if (!m_progress || m_job != Job::Apply) return;
    const int total = m_progress->totalTiles.load(std::memory_order_acquire);
    const int completed = std::clamp(m_progress->completedTiles.load(std::memory_order_acquire), 0,
                                     std::max(total, 0));
    m_banner->setProgress(completed, total);
    if (total > 0)
        m_status->setText(qtTrId("已完成 %1 / %2 块").arg(completed).arg(total));
}

void UpscaleDialog::apply() {
    if (m_closing || m_running || !m_previewReady || !m_available
        || !m_planAllowed || m_documentChanged) return;
    m_debounce->stop();
    m_pendingPreview = false;
    ++m_generation;
    m_result = {};
    startJob(Job::Apply);
}

void UpscaleDialog::installModel() {
    if (m_closing || m_running || m_exclusive || m_documentChanged) return;
    m_debounce->stop();
    m_pendingPreview = false;
    m_previewReady = false;
    setProperty("previewReady", false);
    ++m_generation;
    startJob(Job::Install);
}

void UpscaleDialog::setBusy(bool busy, bool exclusive) {
    m_exclusive = busy && exclusive;
    setProperty("busy", busy);
    // 安装、整图处理期间锁住倍率;模型准备块在安装时保持可用(要能取消下载)。
    m_scale->setEnabled(!m_exclusive && !m_documentChanged);
    m_modelCard->setEnabled((!m_exclusive || m_job == Job::Install) && !m_documentChanged);
    m_views->setEnabled(!(m_exclusive && m_job == Job::Apply));
    m_install->setEnabled(!busy);
    const bool canApply = !busy && m_previewReady && m_available && m_planAllowed
                          && !m_documentChanged;
    m_apply->setEnabled(canApply);
    m_saveAs->setEnabled(canApply);
    m_apply->setText(m_exclusive && m_job == Job::Apply ? qtTrId("处理中…") : qtTrId("应用"));
}

void UpscaleDialog::beginClose() {
    if (m_closing) return;
    m_closing = true;
    ++m_generation;
    m_debounce->stop();
    m_progressTimer->stop();
    m_pendingPreview = false;
    m_previewReady = false;
    setProperty("previewReady", false);
    setProperty("busy", m_running);
    if (m_cancel) m_cancel->store(true, std::memory_order_release);
    if (m_running) m_status->setText(qtTrId("正在停止…"));
}

void UpscaleDialog::reject() {
    beginClose();
    if (m_running) hide();
    else QDialog::reject();
}

void UpscaleDialog::closeEvent(QCloseEvent* event) {
    beginClose();
    if (m_running) { hide(); event->ignore(); }
    else QDialog::closeEvent(event);
}

} // namespace upscale
